#include "AskMiniActivity.h"

#include <ArduinoJson.h>
#include <GfxRenderer.h>
#include <I18n.h>
#include <KOReaderSyncClient.h>
#include <Logging.h>
#include <Memory.h>
#include <MiniMux.h>
#include <SecureHttpClient.h>
#include <TrustedTime.h>
#include <WiFi.h>

#include <algorithm>
#include <cstdio>
#include <cstring>
#ifndef SIMULATOR
#include <esp_attr.h>
#endif

#include "CrossPointState.h"
#include "MappedInputManager.h"
#include "SdCardFontSystem.h"
#include "SilentRestart.h"
#include "WifiCredentialStore.h"
#include "activities/ActivityManager.h"
#include "activities/network/VoiceQuestionActivity.h"
#include "activities/network/WifiSelectionActivity.h"
#include "activities/util/KeyboardEntryActivity.h"
#include "components/MiniMuxFace.h"
#include "components/TouchHeaderBackButton.h"
#include "components/UITheme.h"
#include "fontIds.h"
#include "minimux/AskMini.h"
#include "minimux/Direct.h"
#include "minimux/LibrarySync.h"
#include "minimux/SleepSync.h"
#include "minimux/StoryMemory.h"
#include "network/WifiUtils.h"

namespace {
// The brain answers in a few seconds; a cold Worker plus the model can take much longer.
constexpr uint32_t REQUEST_TIMEOUT_MS = 60000;
// A catch-up: the brain reads every chapter sent in one model call (a long book: up to about a minute).
constexpr uint32_t CATCH_UP_TIMEOUT_MS = 150000;
constexpr int UI_BODY_FONT = UI_12_FONT_ID;
constexpr double SPEECH_USD_PER_BYTE = 0.99e-6;  // Kokoro on OpenRouter: $0.99 per million characters
constexpr size_t FOLLOW_UP_MAX = 300;
// A direct join to the last network: association plus DHCP usually take 3-5 s; give a slow router time before
// falling back to the Wi-Fi screen (scan and pick).
constexpr unsigned long QUICK_JOIN_TIMEOUT_MS = 12000;

// The access point and channel of the last good join. Ask MiniMux reaches the network boot by a software restart,
// which keeps RTC memory, so the next join can skip the channel scan. Any other reset leaves junk: the magic and
// the SSID hash reject it.
struct FastJoin {
  uint32_t magic;
  uint32_t ssidHash;
  uint8_t bssid[6];
  uint8_t channel;
};
constexpr uint32_t FAST_JOIN_MAGIC = 0x4D4A4F49;  // "MJOI"
#ifndef SIMULATOR
RTC_NOINIT_ATTR FastJoin fastJoin;
#else
FastJoin fastJoin;
#endif

uint32_t ssidHash(const std::string& ssid) {
  uint32_t h = 2166136261u;  // FNV-1a
  for (const char c : ssid) h = (h ^ static_cast<uint8_t>(c)) * 16777619u;
  return h;
}

void rememberAccessPoint(const std::string& ssid) {
  const uint8_t* bssid = WiFi.BSSID();
  const int32_t channel = WiFi.channel();
  if (!bssid || channel < 1 || channel > 14) return;
  fastJoin.ssidHash = ssidHash(ssid);
  memcpy(fastJoin.bssid, bssid, sizeof(fastJoin.bssid));
  fastJoin.channel = static_cast<uint8_t>(channel);
  fastJoin.magic = FAST_JOIN_MAGIC;
}

void wifiOff() {
  WiFi.disconnect(false);
  delay(100);
  WiFi.mode(WIFI_OFF);
  delay(100);
}
}  // namespace

AskMiniActivity::AskMiniActivity(GfxRenderer& renderer, MappedInputManager& mappedInput, const Mode mode,
                                 const uint32_t origin)
    : Activity("AskMini", renderer, mappedInput), mode(mode), origin(origin) {}

AskMiniActivity::AskMiniActivity(GfxRenderer& renderer, MappedInputManager& mappedInput, std::string title,
                                 std::string text, std::string footer, std::string onlineLabel)
    : Activity("AskMini", renderer, mappedInput), mode(Mode::Story), origin(AskMini::FROM_READER) {
  label = std::move(title);
  answer = std::move(text);
  costLine = std::move(footer);
  storyOnline = std::move(onlineLabel);
}

void AskMiniActivity::storyButton() {
  if (!storyOnline.empty()) setResult(MenuResult{});
  finish();
}

void AskMiniActivity::onEnter() {
  Activity::onEnter();

  if (mode == Mode::Handoff) {
    // The caller saved the request; the reader's onExit() has run by now.
    restartArmed = silentRestartToNetwork(NetworkBootTarget::ASK_MINI, origin);
    if (!restartArmed) fail(tr(STR_ASK_MINI_SAVE_FAILED));
    return;
  }

  if (mode == Mode::Story) {
    state = State::Answer;
    layout();
    requestUpdate();
    return;
  }

  if (mode == Mode::LastAnswer) {
    if (!AskMini::loadAnswer(label, answer)) {
      fail(tr(STR_ASK_MINI_NO_ANSWER));
      return;
    }
    state = State::Answer;
    layout();
    requestUpdate();
    return;
  }

  LOG_INF("ASK", "network entry free=%u maxAlloc=%u", ESP.getFreeHeap(), ESP.getMaxAllocHeap());
  AskMini::Config config;
  if (!AskMini::loadConfig(config)) {
    fail(tr(STR_ASK_MINI_NOT_SET_UP));
    return;
  }
  if (!AskMini::loadRequest(request, label)) {
    fail(tr(STR_ASK_MINI_SAVE_FAILED));
    return;
  }
  syncRun = AskMini::isSyncRequest(request, syncBook);
  checkRun = AskMini::isCheckRequest(request);
  if (checkRun) syncRun = true;
  direct = config.direct;
  if (direct) libraryDone = true;  // the library sync is the brain's
  sdFontSystem.releaseForNetwork(renderer);
  connect();
}

void AskMiniActivity::connect() {
  wifiActivated = true;
  if (hasActiveStationWifiConnection()) {
    ask();
    return;
  }
  if (startQuickJoin()) return;
  openWifiScreen();
}

// Join the last network straight away, with the remembered access point when there is one, instead of the Wi-Fi
// screen's scan-then-join (about 2 s of screen setup and a 3 s scan, and a 7 s cut-off that a slow DHCP misses).
// The Wi-Fi screen stays the fallback.
bool AskMiniActivity::startQuickJoin() {
  const std::string ssid = WIFI_STORE.getLastConnectedSsid();
  if (ssid.empty()) return false;
  const auto cred = WIFI_STORE.findCredential(ssid);
  if (!cred) return false;
  WiFi.persistent(false);
  if (!WiFi.mode(WIFI_STA)) return false;
  joinUsedBssid = fastJoin.magic == FAST_JOIN_MAGIC && fastJoin.ssidHash == ssidHash(ssid) && fastJoin.channel >= 1 &&
                  fastJoin.channel <= 14;
  const char* password = cred->password.empty() ? nullptr : cred->password.c_str();
  if (joinUsedBssid) {
    WiFi.begin(ssid.c_str(), password, fastJoin.channel, fastJoin.bssid);
  } else {
    WiFi.begin(ssid.c_str(), password);
  }
  LOG_INF("ASK", "Quick join to the last network (remembered access point: %d)", joinUsedBssid);
  joinStarted = millis();
  {
    RenderLock lock(*this);
    state = State::Joining;
  }
  requestUpdate();
  return true;
}

void AskMiniActivity::pollQuickJoin() {
  const wl_status_t status = WiFi.status();
  const unsigned long elapsed = millis() - joinStarted;
  if (status == WL_CONNECTED) {
    LOG_INF("ASK", "Quick join: connected in %lu ms", elapsed);
    rememberAccessPoint(WIFI_STORE.getLastConnectedSsid());
    ask();
    return;
  }
  const bool failed = status == WL_CONNECT_FAILED || status == WL_NO_SSID_AVAIL;
  if (!failed && elapsed < QUICK_JOIN_TIMEOUT_MS) return;
  LOG_INF("ASK", "Quick join gave up after %lu ms (status %d); opening the Wi-Fi screen", elapsed,
          static_cast<int>(status));
  fastJoin.magic = 0;  // the access point may have moved; the Wi-Fi screen scans
  WiFi.disconnect();
  openWifiScreen();
}

void AskMiniActivity::openWifiScreen() {
  {
    RenderLock lock(*this);
    state = State::Connecting;
  }
  requestUpdate();
  auto wifi = makeUniqueNoThrow<WifiSelectionActivity>(renderer, mappedInput, true, true);
  if (!wifi) {
    fail(tr(STR_MEMORY_ERROR));
    return;
  }
  startActivityForResult(std::move(wifi), [this](const ActivityResult& result) {
    if (result.isCancelled || !hasActiveStationWifiConnection()) {
      leave();
      return;
    }
    rememberAccessPoint(WIFI_STORE.getLastConnectedSsid());
    ask();
  });
}

void AskMiniActivity::loadBookLook() {
  if (lookLoaded) return;
  lookLoaded = true;
  AskMini::Look look = AskMini::currentLook();
  // the book's look when asked from a book; the global reader look otherwise. Story opens over the book, whose
  // look is already the active one.
  if (mode != Mode::Story) AskMini::loadLook(look);
  float lineScale = 1.0f;
  {
    const AskMini::ScopedLook scoped(look);
    // A missing font makes ensureLoaded() repair and save the settings; never save the borrowed book look.
    sdFontSystem.setSettingsPersistenceCallback([](void*) {}, nullptr);
    sdFontSystem.ensureLoaded(renderer);
    sdFontSystem.setSettingsPersistenceCallback(nullptr, nullptr);
    bodyFont = SETTINGS.getReaderFontId();
    lineScale = SETTINGS.getReaderLineCompression();
    sideMargin = SETTINGS.screenMarginHorizontal;
    alignment = SETTINGS.paragraphAlignment;
  }
  if (bodyFont == 0) bodyFont = UI_BODY_FONT;
  bodyLineHeight =
      std::max(1, static_cast<int>(static_cast<float>(renderer.getLineHeight(bodyFont)) * lineScale + 0.5f));
  LOG_INF("ASK", "Answer look: font %d, line %d px, margin %d", bodyFont, bodyLineHeight, sideMargin);
}

void AskMiniActivity::releaseBookLook() {
  if (!lookLoaded) return;
  lookLoaded = false;
  bodyFont = 0;
  if (mode == Mode::Network) {
    sdFontSystem.releaseForNetwork(renderer);
  } else {
    sdFontSystem.ensureLoaded(renderer);  // back to the global reader font for Home
  }
}

void AskMiniActivity::ask() {
  {
    RenderLock lock(*this);
    releaseBookLook();
    state = State::Asking;
  }
  requestUpdateAndWait();
  WiFi.setSleep(false);

  AskMini::Config config;
  if (!AskMini::loadConfig(config)) {
    fail(tr(STR_ASK_MINI_NOT_SET_UP));
    return;
  }
  if (ESP.getFreeHeap() < KOReaderSyncClient::MIN_FREE_HEAP_FOR_TLS ||
      ESP.getMaxAllocHeap() < KOReaderSyncClient::MIN_MAX_ALLOC_HEAP_FOR_TLS) {
    LOG_ERR("ASK", "Not enough heap for TLS (free=%u maxAlloc=%u)", ESP.getFreeHeap(), ESP.getMaxAllocHeap());
    fail(tr(STR_MEMORY_ERROR));
    return;
  }

  // The Wi-Fi screen starts a background clock sync on connect. Its DNS query is usually still pending here, and
  // the TLS client's hostname lookup would run that query's callback on this task and assert inside lwIP
  // (sys_untimeout, 2026-12-23). Pause the clock sync for the request and restart it after.
  trustedtime::stopSync();
  if (syncRun) {
    if (checkRun) {
      runCheck();
    } else {
      runSync();
    }
    return;
  }
  // "What should I read next?" needs the library as it is now: sync it before asking.
  if (!libraryDone && label == tr(STR_ASK_MINI_READ_NEXT)) syncLibraryNow();
  const unsigned long started = millis();
  int status = -1;
  std::string body;
  std::string audio;
  spoken = AskMini::isSpoken(request);
  if (spoken && !AskMini::loadVoiceBase64(audio)) {
    fail(tr(STR_ASK_VOICE_NOT_HEARD));
    return;
  }
  {
    // One client for the whole network boot: a follow-up reuses the open connection (keep-alive) and skips the
    // TLS handshake. SecureHttpClient reconnects by itself when the server closed it.
    if (!http) http = makeUniqueNoThrow<freeink::SecureHttpClient>();
    if (!http) {
      fail(tr(STR_MEMORY_ERROR));
      return;
    }
    // The wolfSSL transport has no CA bundle yet (see SecureHttpClient.h), like every other HTTPS client here.
    http->setInsecure();
    http->setTimeout(REQUEST_TIMEOUT_MS);
    if (config.direct) {
      // OpenRouter on the device's key
      status = minimux::Direct::ask(*http, request, config.spanish, body, spoken ? &audio : nullptr);
    } else if (http->begin(config.url)) {
      http->addHeader("Content-Type", "application/json");
      http->addHeader("Accept", "application/json");
      http->addHeader(config.header, config.token);
      http->addHeader("x-pod-device", "crossmux-t5");  // the brain's cost log groups questions by device
      if (spoken) {
        std::string whole = AskMini::withAudio(request, audio);
        audio.clear();
        audio.shrink_to_fit();
        status = http->POST(whole);
      } else {
        status = http->POST(request);
      }
      body = http->getString();
    } else {
      LOG_ERR("ASK", "Bad brain URL in %s", AskMini::CONFIG_PATH);
    }
    if (status <= 0) http.reset();  // never reuse a connection that failed
  }
  if (libraryDone) trustedtime::startSync();  // else the library sync still uses the connection; it restarts it
  LOG_INF("ASK", "POST %u bytes -> HTTP %d, %u bytes in %lu ms (free=%u)", static_cast<unsigned>(request.size()),
          status, static_cast<unsigned>(body.size()), millis() - started, ESP.getFreeHeap());

  if (status <= 0) {
    fail(tr(STR_ASK_MINI_NETWORK_ERROR));
    return;
  }
  const minimux::Answer reply = minimux::parseAnswer(body, status);
  if (!reply.ok) {
    LOG_ERR("ASK", "Brain error %d: %s", status, reply.text.c_str());
    fail(reply.text);
    return;
  }
  answer = reply.text;
  // the screen's marks are for text built on the device only
  answer.erase(std::remove_if(answer.begin(), answer.end(),
                              [](const char c) {
                                return c == AskMini::MARK_HEADING || c == AskMini::MARK_NAME || c == AskMini::MARK_LIST;
                              }),
               answer.end());
  // What to say aloud. The brain decides: its "speech" is the answer written for the ear, or only a short line when the
  // answer used private notes. Without one (OpenRouter on the device's key) the answer itself is spoken.
  std::string speech;
  costLine.clear();
  {
    // What this answer cost and today's running total (answers plus the memory step), so a costly setting shows.
    JsonDocument filter;
    filter["cost"] = true;
    filter["totals"]["day"]["usd"] = true;
    filter["heard"] = true;
    filter["lang"] = true;
    filter["speech"] = true;
    JsonDocument doc;
    const bool parsed = !deserializeJson(doc, body, DeserializationOption::Filter(filter));
    const char* heard = doc["heard"] | "";
    if (parsed) {
      speech = doc["speech"] | "";
      const std::string lang = doc["lang"] | "";
      if (!lang.empty()) config.spanish = lang == "es";  // the voice that says it
    }
    if (parsed && spoken && heard[0]) label = heard;  // the words as they were understood
    if (parsed && !doc["cost"].isNull()) {
      const double cost = doc["cost"] | 0.0;
      const double today = doc["totals"]["day"]["usd"] | -1.0;
      char line[48];
      if (today >= 0) {
        snprintf(line, sizeof(line), "$%.4f (today $%.2f)", cost, today);
      } else {
        snprintf(line, sizeof(line), "$%.4f", cost);
      }
      if (SETTINGS.minimuxShowCost) costLine = line;  // Settings > MiniMux > Show Cost
    }
  }
  if (!AskMini::saveAnswer(label, answer)) LOG_ERR("ASK", "Could not keep the answer on SD");
  if (config.direct) speech = answer;
  speakAnswer(config, speech);
  {
    RenderLock lock(*this);
    state = State::Answer;
    page = 0;
    wasSpeaking = speaker.busy();
    layout();
  }
  requestUpdate(true);
}

void AskMiniActivity::speakAnswer(const AskMini::Config& config, const std::string& speech) {
  if (!minimux::Voice::kAvailable || !http || speech.empty() ||
      SETTINGS.minimuxSpeak == CrossPointSettings::MINIMUX_SPEAK_OFF)
    return;
  if (!spoken && SETTINGS.minimuxSpeak != CrossPointSettings::MINIMUX_SPEAK_ALWAYS) return;
  minimux::Voice::SpeechSource source;
  if (!minimux::Voice::speechSource(source, config.spanish)) return;
  const bool direct = config.direct;
  if (!speaker.start(*http, std::move(source), speech, SETTINGS.speechVolume)) {
    LOG_ERR("ASK", "Cannot speak the answer");
  } else if (direct) {
    // OpenRouter does not say what speech cost, so the spend log gets its list price.
    minimux::Direct::addSpend(static_cast<double>(speech.size()) * SPEECH_USD_PER_BYTE);
  }
}

void AskMiniActivity::fail(std::string message) {
  {
    RenderLock lock(*this);
    state = State::Failed;
    answer = std::move(message);
    page = 0;
    layout();
  }
  requestUpdate(true);
}

void AskMiniActivity::layout() {
  layoutWidth = renderer.getScreenWidth();
  layoutHeight = renderer.getScreenHeight();
  const auto& metrics = UITheme::getInstance().getMetrics();
  const Rect safe = UITheme::getInstance().getScreenSafeArea(renderer, !mappedInput.hasTouch(), false);
  if (mode != Mode::Handoff) loadBookLook();
  const int font = bodyFont ? bodyFont : UI_BODY_FONT;
  const int margin = std::max<int>(metrics.contentSidePadding, sideMargin);
  const int width = std::max(1, safe.width - 2 * margin);
  const auto measure = [this, font](const std::string& s) { return renderer.getTextWidth(font, s.c_str()); };
  const auto measureBold = [this, font](const std::string& s) {
    return renderer.getTextWidth(font, s.c_str(), EpdFontFamily::BOLD);
  };

  lines.clear();
  lineEnds.clear();
  lineStyle.clear();
  labelLineCount = 0;
  const auto addGap = [&] {
    if (lines.empty() || (lineStyle.back() & LINE_GAP)) return;
    lines.emplace_back();
    lineEnds.push_back(1);
    lineStyle.push_back(LINE_GAP);
  };
  // Wrap paragraph by paragraph and remember where each ends: a justified line is stretched to both margins,
  // except the last line of a paragraph. A blank line is half a line of space; AskMini's marks set the style.
  const auto addText = [&](const std::string& text, const uint8_t base) {
    size_t start = 0;
    while (start <= text.size()) {
      size_t end = text.find('\n', start);
      if (end == std::string::npos) end = text.size();
      std::string_view paragraph = std::string_view(text).substr(start, end - start);
      start = end + 1;
      if (paragraph.empty()) {
        addGap();
        continue;
      }
      uint8_t style = base;
      if (paragraph.front() == AskMini::MARK_HEADING || paragraph.front() == AskMini::MARK_NAME) {
        style |= LINE_BOLD | LINE_PLAIN;
        paragraph.remove_prefix(1);
      } else if (paragraph.front() == AskMini::MARK_LIST) {
        style |= LINE_PLAIN;
        paragraph.remove_prefix(1);
      }
      auto wrapped = (style & LINE_BOLD) ? minimux::wrapLines(paragraph, width, measureBold)
                                         : minimux::wrapLines(paragraph, width, measure);
      for (size_t k = 0; k < wrapped.size(); ++k) {
        lines.push_back(std::move(wrapped[k]));
        lineEnds.push_back(k + 1 == wrapped.size() ? 1 : 0);
        lineStyle.push_back(style);
      }
    }
    while (!lines.empty() && lines.back().empty()) {
      lines.pop_back();
      lineEnds.pop_back();
      lineStyle.pop_back();
    }
  };
  if (state == State::Answer && !label.empty()) {
    addText(label, LINE_BOLD | LINE_PLAIN);
    labelLineCount = lines.size();
    addGap();
  }
  addText(answer, 0);

  const Rect header = mappedInput.hasTouch() ? TouchHeaderBackButton::headerRect(renderer, mappedInput)
                                             : UITheme::getHeaderRect(renderer, metrics.headerHeight, safe);
  const int top = header.y + header.height + metrics.verticalSpacing;
  const int lineHeight = bodyLineHeight > 0 && bodyFont ? bodyLineHeight : renderer.getLineHeight(UI_BODY_FONT);
  // Pages by height: a gap is half a line, and a page never starts with one.
  const int room = std::max(lineHeight, textBottom() - top);
  pageStarts.assign(1, 0);
  int used = 0;
  for (size_t i = 0; i < lines.size(); ++i) {
    const bool gap = (lineStyle[i] & LINE_GAP) != 0;
    if (gap && used == 0) continue;
    const int h = gap ? lineHeight / 2 : lineHeight;
    if (used > 0 && used + h > room) {
      if (gap) {
        pageStarts.push_back(i + 1);
        used = 0;
        continue;
      }
      pageStarts.push_back(i);
      used = 0;
    }
    used += h;
  }
  while (pageStarts.size() > 1 && pageStarts.back() >= lines.size()) pageStarts.pop_back();
  page = std::min(page, pageCount() - 1);
}

int AskMiniActivity::textBottom() const {
  const auto& metrics = UITheme::getInstance().getMetrics();
  int bottom = askMoreRect().y - metrics.verticalSpacing;
  if (!costLine.empty()) bottom -= renderer.getLineHeight(UI_10_FONT_ID) + metrics.verticalSpacing;
  return bottom;
}

Rect AskMiniActivity::askMoreRect() const {
  const auto& metrics = UITheme::getInstance().getMetrics();
  const Rect safe = UITheme::getInstance().getScreenSafeArea(renderer, !mappedInput.hasTouch(), false);
  const int height = renderer.getLineHeight(UI_12_FONT_ID) + 2 * metrics.verticalSpacing;
  const int width =
      renderer.getTextWidth(UI_12_FONT_ID, buttonLabel(), EpdFontFamily::BOLD) + 4 * metrics.contentSidePadding;
  return Rect{safe.x + metrics.contentSidePadding, safe.y + safe.height - metrics.verticalSpacing - height, width,
              height};
}

void AskMiniActivity::askMore() {
  if (speaker.busy()) {
    speaker.stop();  // the button said "Stop talking"; loop() puts "Ask more" back
    return;
  }
  // A spoken conversation goes on by voice.
  if (minimux::Voice::kAvailable && spoken) {
    askMoreByVoice();
  } else {
    askMoreByKeyboard();
  }
}

void AskMiniActivity::askMoreByVoice() {
  auto listen = makeUniqueNoThrow<VoiceQuestionActivity>(renderer, mappedInput);
  if (!listen) {
    askMoreByKeyboard();
    return;
  }
  startActivityForResult(std::move(listen), [this](const ActivityResult& result) {
    if (result.isCancelled || !std::holds_alternative<MenuResult>(result.data)) {
      requestUpdate(true);
      return;
    }
    sendFollowUp(std::string());
  });
}

void AskMiniActivity::askMoreByKeyboard() {
  auto keyboard =
      makeUniqueNoThrow<KeyboardEntryActivity>(renderer, mappedInput, tr(STR_ASK_MINI_FOLLOW_UP), "", FOLLOW_UP_MAX);
  if (!keyboard) {
    LOG_ERR("ASK", "Cannot allocate the keyboard");
    return;
  }
  startActivityForResult(std::move(keyboard), [this](const ActivityResult& result) {
    const auto* typed = result.isCancelled ? nullptr : std::get_if<KeyboardResult>(&result.data);
    if (!typed || typed->text.empty()) {
      requestUpdate(true);
      return;
    }
    sendFollowUp(typed->text);
  });
}

void AskMiniActivity::sendFollowUp(const std::string& typed) {
  // The request of the question just answered: in memory on the network boot, on SD for "Last answer".
  std::string body = request;
  if (body.empty()) {
    std::string savedLabel;
    if (!AskMini::loadRequest(body, savedLabel)) body = "{}";
  }
  const auto change = [&typed](std::string& b) {
    return typed.empty() ? AskMini::makeSpokenFollowUp(b) : AskMini::makeFollowUp(b, typed);
  };
  if (!change(body)) {
    body = "{}";
    if (!change(body)) {
      fail(tr(STR_ASK_MINI_SAVE_FAILED));
      return;
    }
  }
  const std::string newLabel = typed.empty() ? std::string(tr(STR_ASK_VOICE_LABEL)) : typed;
  if (!AskMini::saveRequestBody(body, newLabel)) LOG_ERR("ASK", "Could not keep the follow-up on SD");

  if (mode == Mode::Network) {
    request = std::move(body);
    label = newLabel;
    if (hasActiveStationWifiConnection()) {
      ask();
    } else {
      connect();
    }
    return;
  }
  // "Last answer" has no network: the network boot sends the saved follow-up.
  restartArmed = silentRestartToNetwork(NetworkBootTarget::ASK_MINI, origin);
  if (!restartArmed) fail(tr(STR_ASK_MINI_SAVE_FAILED));
}

void AskMiniActivity::drawLine(const int font, const int x, const int width, const int y, const std::string& text,
                               const EpdFontFamily::Style style, const bool endsParagraph) const {
  const bool justify = alignment == CrossPointSettings::JUSTIFIED || alignment == CrossPointSettings::BOOK_STYLE;
  if (justify && !endsParagraph) {
    std::vector<std::string> words;
    size_t start = 0;
    while (start < text.size()) {
      size_t end = text.find(' ', start);
      if (end == std::string::npos) end = text.size();
      if (end > start) words.emplace_back(text, start, end - start);
      start = end + 1;
    }
    if (words.size() >= 2) {
      int wordsWidth = 0;
      for (const auto& word : words) wordsWidth += renderer.getTextWidth(font, word.c_str(), style);
      const int gaps = static_cast<int>(words.size()) - 1;
      const int spare = width - wordsWidth;
      // A line with one long word and a short one would gape: keep those ragged, as the reader does.
      if (spare > 0 && spare / gaps <= width / 6) {
        const int gap = spare / gaps;
        int extra = spare % gaps;
        int wordX = x;
        for (const auto& word : words) {
          renderer.drawText(font, wordX, y, word.c_str(), true, style);
          wordX += renderer.getTextWidth(font, word.c_str(), style) + gap + (extra > 0 ? 1 : 0);
          if (extra > 0) --extra;
        }
        return;
      }
    }
  }
  int lineX = x;
  if (alignment == CrossPointSettings::CENTER_ALIGN || alignment == CrossPointSettings::RIGHT_ALIGN) {
    const int lineWidth = renderer.getTextWidth(font, text.c_str(), style);
    lineX += alignment == CrossPointSettings::CENTER_ALIGN ? (width - lineWidth) / 2 : width - lineWidth;
  }
  renderer.drawText(font, lineX, y, text.c_str(), true, style);
}

void AskMiniActivity::nextPage() {
  if (page + 1 >= pageCount()) return;
  ++page;
  requestUpdate();
}

void AskMiniActivity::previousPage() {
  if (page <= 0) return;
  --page;
  requestUpdate();
}

void AskMiniActivity::leave() {
  if (mode == Mode::Handoff) {
    activityManager.goHome();
    return;
  }
  finish();
}

AskMiniActivity::~AskMiniActivity() = default;

void AskMiniActivity::onExit() {
  Activity::onExit();
  speaker.stop();  // before the connection it uses goes
  if (library) {
    library->finish();  // a sync cut short by Back keeps what was sent; the rest goes next time
    library.reset();
  }
  if (http) {
    http->end();
    http.reset();
  }
  if (mode == Mode::LastAnswer) releaseBookLook();
  if (mode != Mode::Network || restartArmed) return;
  if (wifiActivated) wifiOff();
  // Network boot carries only this screen; go back to where the question was asked.
  if (origin == AskMini::FROM_READER && !APP_STATE.openEpubPath.empty()) {
    silentRestartToReader(true);
  } else {
    silentRestart();
  }
}

// One POST on the open connection. The brain URL in minimux.json ends in /ask; /library and /story sit beside it.
int AskMiniActivity::postRoute(const char* route, const std::string& body, const uint32_t timeoutMs,
                               std::string* reply) {
  AskMini::Config config;
  if (!AskMini::loadConfig(config)) return -1;
  std::string url = config.url;
  const size_t at = url.rfind("/ask");
  if (at == std::string::npos || at + 4 != url.size()) {
    LOG_ERR("ASK", "Brain URL does not end in /ask; %s not sent", route);
    return -1;
  }
  url.replace(at, 4, route);
  if (!http) http = makeUniqueNoThrow<freeink::SecureHttpClient>();
  if (!http) return -1;
  http->setInsecure();
  http->setTimeout(timeoutMs);
  if (!http->begin(url)) return -1;
  http->addHeader("Content-Type", "application/json");
  http->addHeader(config.header, config.token);
  http->addHeader("x-pod-device", "crossmux-t5");
  trustedtime::stopSync();  // see ask(): no background SNTP lookup while this task resolves hosts
  const int status = http->POST(body);
  std::string text = http->getString();
  LOG_INF("ASK", "POST %s %u bytes -> HTTP %d (%u bytes back)", route, static_cast<unsigned>(body.size()), status,
          static_cast<unsigned>(text.size()));
  if (status <= 0) http.reset();
  if (reply) *reply = std::move(text);
  return status;
}

bool AskMiniActivity::postLibrary(const std::string& body) {
  const bool ok = postRoute("/library", body, REQUEST_TIMEOUT_MS, nullptr) == 200;
  if (ok) librarySent = true;
  return ok;
}

void AskMiniActivity::showProgress(std::string text) {
  {
    RenderLock lock(*this);
    state = State::Syncing;
    progressText = std::move(text);
  }
  requestUpdateAndWait();
}

// Sync Now / "Catch up this book": the library, books forgotten in Settings, then the book's story caught up to
// where the owner is (minimux/StoryMemory.h CatchUp). Ends on the story so far, or a line saying what happened.
void AskMiniActivity::runSync() {
  if (direct) {
    runSyncDirect();
    return;
  }
  using namespace minimux::StoryMemory;
  AskMini::Config config;
  AskMini::loadConfig(config);
  char line[96];

  showProgress(tr(STR_SYNC_LIBRARY));
  while (!libraryDone) syncLibraryStep();  // pressed by hand: sent even with Sync at Sleep off, like after an Ask
  trustedtime::stopSync();                 // the library sync restarts it when it ends

  bool reached = librarySent;
  std::vector<std::string> sentForgets;
  for (const auto& id : pendingForgets()) {
    const std::string body = "{\"forget\":true,\"book\":{\"id\":\"" + id + "\"}}";
    if (postRoute("/story", body, REQUEST_TIMEOUT_MS, nullptr) == 200) sentForgets.push_back(id);
  }
  if (!sentForgets.empty()) {
    forgotten(sentForgets);
    reached = true;
  }

  CatchUp catchUp;
  const bool storyWanted = !syncBook.empty() && SETTINGS.minimuxStory;
  const bool storyReady = storyWanted && catchUp.begin(syncBook, config.spanish);
  bool storyOk = false;
  int read = -1;
  double cost = 0;
  if (storyReady) {
    std::string body;
    bool ok = true;
    while (ok && catchUp.nextBatch(body)) {
      snprintf(line, sizeof(line), tr(STR_SYNC_CHAPTERS), std::min(catchUp.sent() + 1, catchUp.total()),
               catchUp.total());
      showProgress(line);
      ok = postRoute("/story", body, REQUEST_TIMEOUT_MS, nullptr) == 200;
      if (ok) catchUp.batchSent();
    }
    if (ok) {
      if (catchUp.total() > 0) {
        snprintf(line, sizeof(line), tr(STR_SYNC_READING), catchUp.total());
      } else {
        snprintf(line, sizeof(line), "%s", tr(STR_SYNC_READING_CURRENT));
      }
      showProgress(line);
      catchUp.finishBody(body);
      std::string reply;
      const int status = postRoute("/story", body, CATCH_UP_TIMEOUT_MS, &reply);
      body.clear();
      body.shrink_to_fit();
      if (status == 200) {
        reached = true;
        storyOk = applyReply(catchUp.bookId(), reply);
        JsonDocument filter;
        filter["cost"] = true;
        filter["read"] = true;
        JsonDocument doc;
        if (!deserializeJson(doc, reply, DeserializationOption::Filter(filter))) {
          cost = doc["cost"] | 0.0;
          read = doc["read"] | -1;
        }
      }
    }
    LOG_INF("ASK", "Catch-up: %d/%d chapters sent, story kept=%d, read=%d, $%.4f", catchUp.sent(), catchUp.total(),
            storyOk, read, cost);
  }
  if (reached) minimux::SleepSync::noteSynced(trustedtime::trustedNow());
  trustedtime::startSync();

  std::string text;
  costLine.clear();
  if (storyReady) {
    Story story;
    load(catchUp.bookId(), story);
    const bool unread = catchUp.total() > 0 && read == 0;  // the brain could not read the chapters this time
    if (storyOk && !unread && (story.hasRecap() || story.hasCurrent())) {
      label = std::string(tr(STR_STORY_SO_FAR)) + ": " + catchUp.title();
      text = story.hasRecap() ? displayText(story) : previouslyText(story);
      costLine = throughLine(story);
      if (SETTINGS.minimuxShowCost && cost > 0) {
        snprintf(line, sizeof(line), "$%.4f", cost);
        costLine = line;
      }
    } else {
      label = tr(STR_MINIMUX_SYNC_NOW);
      text = reached ? tr(STR_SYNC_STORY_FAILED) : tr(STR_ASK_MINI_NETWORK_ERROR);
    }
  } else {
    label = tr(STR_MINIMUX_SYNC_NOW);
    if (!reached && libraryDone && !librarySent && storyWanted) {
      text = tr(STR_SYNC_BOOK_UNREADABLE);
    } else {
      text = tr(STR_SYNC_DONE);
    }
  }
  answer = std::move(text);
  {
    RenderLock lock(*this);
    progressText.clear();
    state = State::Answer;
    page = 0;
    layout();
  }
  requestUpdate(true);
}

// Sync Now / "Catch up this book" on an OpenRouter key: the device reads the finished chapters into the memory
// itself, one call each, then this chapter so far (StoryMemory::directCatchUp). No library: that is the brain's.
void AskMiniActivity::runSyncDirect() {
  using namespace minimux::StoryMemory;
  AskMini::Config config;
  AskMini::loadConfig(config);
  forgotten(pendingForgets());  // a forgotten book's memory is gone from the SD card already; nothing else holds it
  char line[96];
  if (!http) http = makeUniqueNoThrow<freeink::SecureHttpClient>();
  if (!http) {
    fail(tr(STR_MEMORY_ERROR));
    return;
  }
  double spent = 0;
  const auto call = minimux::Direct::storyModel(*http, &spent);
  const bool storyWanted = !syncBook.empty() && SETTINGS.minimuxStory;
  DirectResult result;
  if (storyWanted) {
    result = directCatchUp(syncBook, config.spanish, minimux::Direct::chapterBytes(), call,
                           [this, &line](const int done, const int total) {
                             if (done > total) {
                               snprintf(line, sizeof(line), "%s", tr(STR_SYNC_READING_CURRENT));
                             } else {
                               snprintf(line, sizeof(line), tr(STR_SYNC_DIGEST), done, total);
                             }
                             showProgress(line);
                           });
    LOG_INF("ASK", "Catch-up here: %d/%d chapters, current %d, failed %d, $%.4f", result.read, result.total,
            result.current ? 1 : 0, result.failed ? 1 : 0, spent);
  }
  if (result.read > 0 || result.current) minimux::SleepSync::noteSynced(trustedtime::trustedNow());
  trustedtime::startSync();

  std::string text;
  costLine.clear();
  if (result.opened) {
    Story story;
    load(result.bookId, story);
    if (story.hasRecap() || story.hasCurrent()) {
      label = std::string(tr(STR_STORY_SO_FAR)) + ": " + result.title;
      text = story.hasRecap() ? displayText(story) : previouslyText(story);
      if (result.failed) text += "\n\n" + result.error;  // stopped part way: what is there, and why it stopped
      costLine = throughLine(story);
      if (SETTINGS.minimuxShowCost && spent > 0) {
        snprintf(line, sizeof(line), "$%.4f", spent);
        costLine = line;
      }
    } else {
      label = tr(STR_MINIMUX_SYNC_NOW);
      text = result.failed ? result.error : tr(STR_SYNC_STORY_FAILED);
    }
  } else {
    label = tr(STR_MINIMUX_SYNC_NOW);
    text = storyWanted ? tr(STR_SYNC_BOOK_UNREADABLE) : tr(STR_SYNC_DONE);
  }
  answer = std::move(text);
  {
    RenderLock lock(*this);
    progressText.clear();
    state = State::Answer;
    page = 0;
    layout();
  }
  requestUpdate(true);
}

// Settings > MiniMux > Check Key.
void AskMiniActivity::runCheck() {
  if (!http) http = makeUniqueNoThrow<freeink::SecureHttpClient>();
  std::string text = http ? minimux::Direct::checkKey(*http) : std::string(tr(STR_MEMORY_ERROR));
  trustedtime::startSync();
  label = tr(STR_MINIMUX_CHECK_KEY);
  costLine.clear();
  answer = std::move(text);
  {
    RenderLock lock(*this);
    state = State::Answer;
    page = 0;
    layout();
  }
  requestUpdate(true);
}

void AskMiniActivity::endLibrarySync() {
  if (library) library->finish();
  library.reset();
  libraryDone = true;
  trustedtime::startSync();
}

// The whole sync in one go, with its own status screen (before "What should I read next?").
void AskMiniActivity::syncLibraryNow() {
  {
    RenderLock lock(*this);
    state = State::Syncing;
  }
  requestUpdateAndWait();
  while (!libraryDone) syncLibraryStep();
  {
    RenderLock lock(*this);
    state = State::Asking;
  }
  requestUpdate();
}

// A few books per call, so the answer screen stays responsive while the sync runs after it.
void AskMiniActivity::syncLibraryStep() {
  if (libraryDone || !hasActiveStationWifiConnection()) {
    if (!libraryDone) endLibrarySync();
    return;
  }
  if (!library) {
    library = makeUniqueNoThrow<minimux::LibrarySync>();
    if (!library || !library->begin()) {
      library.reset();
      libraryDone = true;
      trustedtime::startSync();
      return;
    }
  }
  library->walk(8);
  if (library->hasBatch()) {
    if (!postLibrary(library->takeBatch())) {
      endLibrarySync();  // what was not sent goes next time
      return;
    }
    library->sent();
  }
  if (!library->walking() && !library->hasBatch()) endLibrarySync();
}

void AskMiniActivity::loop() {
  if (wasSpeaking != speaker.busy()) {
    {
      RenderLock lock(*this);
      wasSpeaking = speaker.busy();
      layout();
    }
    requestUpdate();
  }
  if (state == State::Answer && mode == Mode::Network && !libraryDone && !wasSpeaking) syncLibraryStep();
  if (state == State::Joining) {
    if (mappedInput.wasPressed(MappedInputManager::Button::Back)) {
      leave();
      return;
    }
    pollQuickJoin();
    return;
  }
  if (state == State::Starting || state == State::Connecting || state == State::Syncing || state == State::Asking)
    return;

  if (renderer.getScreenWidth() != layoutWidth || renderer.getScreenHeight() != layoutHeight) {
    {
      RenderLock lock(*this);
      layout();
    }
    requestUpdate();
  }

  if (mappedInput.hasTouch() && TouchHeaderBackButton::wasTapped(mappedInput, renderer)) {
    leave();
    return;
  }
  int x = 0;
  int y = 0;
  if (mappedInput.hasTouch() && mappedInput.wasScreenTapped(x, y)) {
    const Rect more = askMoreRect();
    if (x >= more.x && x < more.x + more.width && y >= more.y && y < more.y + more.height) {
      if (mode == Mode::Story) {
        storyButton();
      } else if (syncRun) {
        leave();
      } else {
        askMore();
      }
      return;
    }
    if (x < renderer.getScreenWidth() / 3) {
      previousPage();
    } else {
      nextPage();
    }
  }
  const auto swipe = mappedInput.wasSwipe();
  if (swipe == MappedInputManager::SwipeDir::Up || swipe == MappedInputManager::SwipeDir::Left) {
    nextPage();
  } else if (swipe == MappedInputManager::SwipeDir::Down || swipe == MappedInputManager::SwipeDir::Right) {
    previousPage();
  }
  buttonNavigator.onNextRelease([this] { nextPage(); });
  buttonNavigator.onPreviousRelease([this] { previousPage(); });
  if (mappedInput.wasReleased(MappedInputManager::Button::Confirm)) {
    if (mode == Mode::Story) {
      storyButton();
    } else if (syncRun) {
      leave();
    } else {
      askMore();
    }
    return;
  }
  if (mappedInput.wasReleased(MappedInputManager::Button::Back)) leave();
}

void AskMiniActivity::render(RenderLock&&) {
  if (mode == Mode::Handoff && state != State::Failed) return;  // the restart popup is already up
  renderer.clearScreen();

  const auto& metrics = UITheme::getInstance().getMetrics();
  const Rect safe = UITheme::getInstance().getScreenSafeArea(renderer, !mappedInput.hasTouch(), false);
  const Rect header = mappedInput.hasTouch() ? TouchHeaderBackButton::headerRect(renderer, mappedInput)
                                             : UITheme::getHeaderRect(renderer, metrics.headerHeight, safe);
  const char* heading = mode == Mode::Story || syncRun ? tr(STR_CAT_MINIMUX) : tr(STR_ASK_MINI);
  if (mappedInput.hasTouch()) {
    TouchHeaderBackButton::draw(renderer, header, heading, false);
  } else {
    GUI.drawHeader(renderer, header, heading);
  }

  if (state == State::Starting || state == State::Joining || state == State::Connecting || state == State::Syncing ||
      state == State::Asking) {
    const char* text = state == State::Asking ? tr(STR_ASK_MINI_ASKING)
                       : state == State::Syncing
                           ? (progressText.empty() ? tr(STR_ASK_MINI_SYNCING) : progressText.c_str())
                           : tr(STR_CONNECTING);
    const int faceSize = std::min(safe.width, safe.height) / 3;
    const int faceY = safe.y + safe.height / 2 - faceSize - metrics.verticalSpacing;
    drawMiniMuxFace(renderer, safe.x + (safe.width - faceSize) / 2, faceY, faceSize, MiniMuxMood::Thinking);
    renderer.drawCenteredText(UI_12_FONT_ID, safe.y + safe.height / 2 + metrics.verticalSpacing, text, true,
                              EpdFontFamily::BOLD);
    renderer.displayBuffer();
    return;
  }

  const int font = bodyFont ? bodyFont : UI_BODY_FONT;
  const int lineHeight = bodyLineHeight > 0 && bodyFont ? bodyLineHeight : renderer.getLineHeight(UI_BODY_FONT);
  const int textX = safe.x + std::max<int>(metrics.contentSidePadding, sideMargin);
  const int textWidth = std::max(1, safe.width - 2 * std::max<int>(metrics.contentSidePadding, sideMargin));
  // the page, top right in the header
  if (pageCount() > 1) {
    char indicator[16];
    snprintf(indicator, sizeof(indicator), "%d/%d", page + 1, pageCount());
    const int indicatorWidth = renderer.getTextWidth(UI_10_FONT_ID, indicator);
    renderer.drawText(UI_10_FONT_ID, header.x + header.width - indicatorWidth - metrics.contentSidePadding,
                      header.y + (header.height - renderer.getLineHeight(UI_10_FONT_ID)) / 2, indicator);
  }

  const int top = header.y + header.height + metrics.verticalSpacing;
  int y = top;
  const size_t first = pageStarts.empty() ? 0 : pageStarts[page];
  const size_t last = page + 1 < pageCount() ? pageStarts[page + 1] : lines.size();
  for (size_t i = first; i < last; ++i) {
    const uint8_t style = lineStyle[i];
    if (style & LINE_GAP) {
      if (y > top) y += lineHeight / 2;
      continue;
    }
    drawLine(font, textX, textWidth, y, lines[i], (style & LINE_BOLD) ? EpdFontFamily::BOLD : EpdFontFamily::REGULAR,
             (style & LINE_PLAIN) || lineEnds[i] != 0);
    y += lineHeight;
  }

  const Rect more = askMoreRect();
  // the cost, or what the story is as of, on its own line above the button
  if (state == State::Answer && !costLine.empty()) {
    const int infoY = more.y - metrics.verticalSpacing - renderer.getLineHeight(UI_10_FONT_ID);
    const std::string info = renderer.truncatedText(UI_10_FONT_ID, costLine.c_str(), textWidth);
    renderer.drawText(UI_10_FONT_ID, textX, infoY, info.c_str());
  }
  {
    // the face at the right end of the row, clear of the button however long its label is (Update now, Continue
    // Reading at a large UI scale); left out when there is no room beside it
    const int faceSize = more.height;
    const int faceX = safe.x + safe.width - metrics.contentSidePadding - faceSize;
    if (faceX >= more.x + more.width + metrics.contentSidePadding) {
      drawMiniMuxFace(renderer, faceX, more.y, faceSize,
                      state == State::Failed ? MiniMuxMood::Error : MiniMuxMood::Answer);
    }
  }
  if (mappedInput.hasTouch()) {
    renderer.drawRect(more.x, more.y, more.width, more.height, true);
    const int labelWidth = renderer.getTextWidth(UI_12_FONT_ID, buttonLabel(), EpdFontFamily::BOLD);
    renderer.drawText(UI_12_FONT_ID, more.x + (more.width - labelWidth) / 2, more.y + metrics.verticalSpacing,
                      buttonLabel(), true, EpdFontFamily::BOLD);
  }
  if (!mappedInput.hasTouch()) {
    const auto hints =
        mappedInput.mapLabels(mappedInput.withBackArrow(tr(STR_BACK)), buttonLabel(), tr(STR_DIR_UP), tr(STR_DIR_DOWN));
    GUI.drawButtonHints(renderer, hints.btn1, hints.btn2, hints.btn3, hints.btn4);
  }
  renderer.displayBuffer();
}
