#include "AskMini.h"

#include <ArduinoJson.h>
#include <Epub/Page.h>
#include <Epub/Section.h>
#include <HalStorage.h>
#include <I18n.h>
#include <Logging.h>

#include <algorithm>
#include <cstring>
#include <vector>

#include "CrossPointSettings.h"
#include "InkMuxBuild.h"
#include "minimux/Direct.h"

namespace AskMini {
namespace {
constexpr size_t CONFIG_CAP = 2048;
constexpr size_t REQUEST_CAP = 32 * 1024;  // a clipped passage plus the question stays well under this
constexpr size_t LABEL_CAP = 512;
constexpr size_t VOICE_CAP = 600 * 1024;  // 15 s of 16 kHz 16-bit sound is 480 KB
constexpr char VOICE_MARK[] = "\"voice\":true";
constexpr size_t ANSWER_CAP = 8 * 1024;
// A page of body text is 1-3 KB on the T5, so this reaches the passage size with room for sparse pages.
constexpr int MAX_PAGES_BACK = 24;

bool writeText(const char* path, const std::string& text) {
  if (!Storage.exists(DIR_PATH) && !Storage.mkdir(DIR_PATH, true)) {  // creates /.crossmux too
    LOG_ERR("ASK", "Cannot create %s", DIR_PATH);
    return false;
  }
  HalFile file;
  if (!Storage.openFileForWrite("ASK", path, file)) return false;
  const size_t written = text.empty() ? 0 : file.write(text.data(), text.size());
  const bool closed = file.close();
  if (written != text.size() || !closed) {
    LOG_ERR("ASK", "Short write to %s (%u of %u)", path, static_cast<unsigned>(written),
            static_cast<unsigned>(text.size()));
    return false;
  }
  return true;
}

// Appends one page's words. `joinNext` carries "no space before the next word" across lines and pages: set after a
// drop cap or a word that the layout split with an inserted hyphen.
void appendPageText(const Page& page, std::string& out, bool& joinNext) {
  for (const auto& element : page.elements) {
    if (element->getTag() == TAG_PageDropCap) {
      if (!out.empty() && !joinNext) out += ' ';
      out += static_cast<const PageDropCap&>(*element).getText();
      joinNext = true;
      continue;
    }
    if (element->getTag() != TAG_PageLine) continue;
    const auto& block = static_cast<const PageLine&>(*element).getBlock();
    if (!block) continue;
    const uint16_t words = block->wordCount();
    for (uint16_t i = 0; i < words; ++i) {
      if (block->wordHidden(i)) continue;
      const char* text = block->visibleWordText(i);
      size_t len = block->visibleWordTextLen(i);
      if (len == 0) continue;
      const bool hyphenated = block->wordEndsWithInsertedHyphen(i);
      if (hyphenated && text[len - 1] == '-') --len;
      const bool space = i == 0 ? !joinNext : block->wordHasSpaceBefore(i);
      if (!out.empty() && space) out += ' ';
      out.append(text, len);
      joinNext = hyphenated;
    }
  }
}
}  // namespace

namespace {
// No brain: an OpenRouter key typed on the web settings page (minimux/Direct.h).
bool loadDirect(Config& out) {
  out = Config{};
  if (!minimux::Direct::hasKey()) return false;
  out.direct = true;
  out.sleepSync = false;  // the library sync is the brain's
  out.model = minimux::Direct::model();
  // Settings > MiniMux > Answer Language; Auto follows the device's language.
  if (SETTINGS.minimuxLanguage == CrossPointSettings::MINIMUX_LANG_EN) {
    out.spanish = false;
  } else if (SETTINGS.minimuxLanguage == CrossPointSettings::MINIMUX_LANG_ES) {
    out.spanish = true;
  } else {
    out.spanish = strncmp(I18N.getCode(), "es", 2) == 0;
  }
  return true;
}
}  // namespace

bool loadConfig(Config& out) {
  std::string raw;
  // The brain is InkMux Prime's; any build with a key and no brain file calls OpenRouter itself.
  if (!inkmux::kPrime || !Storage.exists(CONFIG_PATH) ||
      !Storage.readFileToString("ASK", CONFIG_PATH, CONFIG_CAP, raw)) {
    return loadDirect(out);
  }
  JsonDocument doc;
  if (deserializeJson(doc, raw) != DeserializationError::Ok) {
    LOG_ERR("ASK", "%s is not valid JSON", CONFIG_PATH);
    return false;
  }
  out.url = doc["url"] | "";
  out.token = doc["token"] | "";
  const char* header = doc["header"] | "";
  if (header[0]) out.header = header;
  const std::string lang = doc["lang"] | "en";
  // Settings > MiniMux > Answer Language; Auto keeps the setup file's "lang".
  if (SETTINGS.minimuxLanguage == CrossPointSettings::MINIMUX_LANG_EN) {
    out.spanish = false;
  } else if (SETTINGS.minimuxLanguage == CrossPointSettings::MINIMUX_LANG_ES) {
    out.spanish = true;
  } else {
    out.spanish = lang.rfind("es", 0) == 0;
  }
  out.sleepSync = doc["sleep_sync"] | true;
  if (!out.url.empty() && out.url.find("/ask") == std::string::npos) {
    if (out.url.back() == '/') out.url.pop_back();
    out.url += "/ask";
  }
  if (!out.valid()) LOG_ERR("ASK", "%s needs \"url\" and \"token\"", CONFIG_PATH);
  return out.valid();
}

bool isConfigured() {
  Config config;
  return loadConfig(config);
}

std::string collectPassage(Section& section, const int page, const int pagesBack) {
  if (page < 0 || page >= section.pageCount) return {};
  // Pages are collected newest first and joined in reading order at the end. Each Page is a fallible heap object
  // loaded and released one at a time, the way dictionary lookup reloads neighbouring pages.
  std::vector<std::string> pages;
  pages.reserve(8);
  size_t total = 0;
  const int savedPage = section.currentPage;
  const int back = pagesBack > 0 ? std::min(pagesBack, MAX_PAGES_BACK) : MAX_PAGES_BACK;
  for (int p = page; p >= 0 && p > page - back && total < minimux::kPassageBytes; --p) {
    section.currentPage = p;
    auto loaded = section.loadPageFromSectionFile();
    if (!loaded) {
      LOG_ERR("ASK", "Cannot load page %d for the passage", p);
      break;
    }
    std::string text;
    bool joinNext = false;
    appendPageText(*loaded, text, joinNext);
    total += text.size() + 1;
    pages.push_back(std::move(text));
  }
  section.currentPage = savedPage;

  std::string out;
  out.reserve(total);
  for (auto it = pages.rbegin(); it != pages.rend(); ++it) {
    if (it->empty()) continue;
    if (!out.empty()) out += ' ';
    out += *it;
  }
  LOG_INF("ASK", "Passage: %u bytes from %u pages", static_cast<unsigned>(out.size()),
          static_cast<unsigned>(pages.size()));
  return minimux::clipPassage(out);
}

bool saveRequest(const minimux::Question& question, const minimux::ReadingContext* reading, const std::string& label,
                 const bool spoken) {
  std::string body = minimux::buildAskJson(question, reading);
  if (spoken) body = std::string("{") + VOICE_MARK + (body == "{}" ? "" : ",") + body.substr(1);
  return writeText(REQUEST_PATH, body) && writeText(LABEL_PATH, label);
}

bool saveRequestBody(const std::string& body, const std::string& label) {
  return writeText(REQUEST_PATH, body) && writeText(LABEL_PATH, label);
}

bool saveSyncRequest(const std::string& bookPath, const std::string& label) {
  JsonDocument doc;
  doc["sync"]["book"] = bookPath;
  std::string body;
  serializeJson(doc, body);
  return saveRequestBody(body, label);
}

bool isSyncRequest(const std::string& body, std::string& bookPath) {
  if (body.rfind("{\"sync\"", 0) != 0) return false;
  JsonDocument doc;
  if (deserializeJson(doc, body) != DeserializationError::Ok || doc["sync"].isNull()) return false;
  bookPath = doc["sync"]["book"] | "";
  return true;
}

bool saveCheckRequest(const std::string& label) { return saveRequestBody("{\"check\":true}", label); }

bool isCheckRequest(const std::string& body) { return body.rfind("{\"check\"", 0) == 0; }

bool loadRequest(std::string& body, std::string& label) {
  body.clear();
  label.clear();
  if (!Storage.exists(REQUEST_PATH) || !Storage.readFileToString("ASK", REQUEST_PATH, REQUEST_CAP, body)) return false;
  if (Storage.exists(LABEL_PATH)) Storage.readFileToString("ASK", LABEL_PATH, LABEL_CAP, label);
  return !body.empty();
}

bool saveVoice(const std::vector<uint8_t>& wav) {
  return !wav.empty() && writeText(VOICE_PATH, std::string(reinterpret_cast<const char*>(wav.data()), wav.size()));
}

// The mark is only ever the first member, so a book page that contains the same words is not mistaken for it.
bool isSpoken(const std::string& body) {
  return body.size() > sizeof(VOICE_MARK) && body.compare(1, sizeof(VOICE_MARK) - 1, VOICE_MARK) == 0;
}

bool loadVoiceBase64(std::string& audio) {
  std::string wav;
  audio.clear();
  if (!Storage.exists(VOICE_PATH) || !Storage.readFileToString("ASK", VOICE_PATH, VOICE_CAP, wav)) return false;
  audio.reserve(wav.size() / 3 * 4 + 4);
  minimux::base64Encode(reinterpret_cast<const uint8_t*>(wav.data()), wav.size(), audio);
  return !audio.empty();
}

std::string withAudio(const std::string& body, const std::string& audio) {
  std::string out;
  out.reserve(body.size() + audio.size() + 16);
  out += "{\"audio\":\"";
  out += audio;
  out += '"';
  out.append(body, sizeof(VOICE_MARK), std::string::npos);  // the rest, from the comma or the closing brace
  return out;
}

bool makeSpokenFollowUp(std::string& body) {
  if (!makeFollowUp(body, "")) return false;
  body = std::string("{") + VOICE_MARK + (body == "{}" ? "" : ",") + body.substr(1);
  return true;
}

bool makeFollowUp(std::string& body, const std::string& typed) {
  JsonDocument doc;
  if (deserializeJson(doc, body) != DeserializationError::Ok || !doc.is<JsonObject>()) {
    LOG_ERR("ASK", "Saved request is not valid JSON");
    return false;
  }
  if (typed.empty()) {
    doc.remove("text");
  } else {
    doc["text"] = typed;
  }
  doc.remove("audio");
  doc.remove("voice");
  if (doc["reading"].is<JsonObject>()) doc["reading"].remove("preset");
  std::string out;
  serializeJson(doc, out);
  body = std::move(out);
  return !body.empty();
}

Look currentLook() {
  Look look;
  look.fontFamily = SETTINGS.fontFamily;
  look.sdFont = SETTINGS.sdFontFamilyName;
  look.pointSize = SETTINGS.readerFontPointSize;
  look.lineHeightPercent = SETTINGS.lineHeightPercent;
  look.marginHorizontal = SETTINGS.screenMarginHorizontal;
  look.paragraphAlignment = SETTINGS.paragraphAlignment;
  return look;
}

bool saveLook(const Look& look) {
  JsonDocument doc;
  doc["fontFamily"] = look.fontFamily;
  doc["sdFont"] = look.sdFont;
  doc["pointSize"] = look.pointSize;
  doc["lineHeightPercent"] = look.lineHeightPercent;
  doc["marginHorizontal"] = look.marginHorizontal;
  doc["paragraphAlignment"] = look.paragraphAlignment;
  std::string out;
  serializeJson(doc, out);
  return writeText(LOOK_PATH, out);
}

bool loadLook(Look& look) {
  std::string raw;
  if (!Storage.exists(LOOK_PATH) || !Storage.readFileToString("ASK", LOOK_PATH, CONFIG_CAP, raw)) return false;
  JsonDocument doc;
  if (deserializeJson(doc, raw) != DeserializationError::Ok) return false;
  const uint8_t pointSize = doc["pointSize"] | 0;
  if (pointSize == 0) return false;
  look.fontFamily = doc["fontFamily"] | look.fontFamily;
  look.sdFont = doc["sdFont"] | "";
  look.pointSize = pointSize;
  look.lineHeightPercent = doc["lineHeightPercent"] | look.lineHeightPercent;
  look.marginHorizontal = doc["marginHorizontal"] | look.marginHorizontal;
  look.paragraphAlignment = doc["paragraphAlignment"] | look.paragraphAlignment;
  return true;
}

void clearLook() {
  if (Storage.exists(LOOK_PATH)) Storage.remove(LOOK_PATH);
}

namespace {
void applyLook(const Look& look) {
  SETTINGS.fontFamily = look.fontFamily;
  strncpy(SETTINGS.sdFontFamilyName, look.sdFont.c_str(), sizeof(SETTINGS.sdFontFamilyName) - 1);
  SETTINGS.sdFontFamilyName[sizeof(SETTINGS.sdFontFamilyName) - 1] = '\0';
  SETTINGS.readerFontPointSize = look.pointSize;
  SETTINGS.lineHeightPercent = look.lineHeightPercent;
  SETTINGS.screenMarginHorizontal = look.marginHorizontal;
  SETTINGS.paragraphAlignment = look.paragraphAlignment;
}
}  // namespace

ScopedLook::ScopedLook(const Look& look) : saved_(currentLook()) { applyLook(look); }
ScopedLook::~ScopedLook() { applyLook(saved_); }

bool saveAnswer(const std::string& label, const std::string& text) {
  // The label goes first, on its own line, so one file keeps both for "Last answer".
  return writeText(ANSWER_PATH, label + "\n" + text);
}

bool loadAnswer(std::string& label, std::string& text) {
  std::string raw;
  if (!Storage.exists(ANSWER_PATH) || !Storage.readFileToString("ASK", ANSWER_PATH, ANSWER_CAP, raw)) return false;
  const size_t newline = raw.find('\n');
  label = newline == std::string::npos ? std::string() : raw.substr(0, newline);
  text = newline == std::string::npos ? raw : raw.substr(newline + 1);
  return !text.empty();
}

}  // namespace AskMini
