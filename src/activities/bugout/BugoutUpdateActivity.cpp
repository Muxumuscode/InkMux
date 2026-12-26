#include "BugoutUpdateActivity.h"

#include "InkMuxBuild.h"
#if INKMUX_BUGOUT

#include <HalStorage.h>
#include <Logging.h>
#include <Memory.h>
#include <ReleaseJsonParser.h>
#include <WiFi.h>

#include <cstdio>
#include <cstring>

#include "SilentRestart.h"
#include "activities/network/WifiSelectionActivity.h"
#include "components/TouchHeaderBackButton.h"
#include "network/HttpDownloader.h"

namespace {
constexpr const char* kLatestRelease = "https://api.github.com/repos/Muxumuscode/Bugout-Kit/releases/latest";
constexpr const char* kFilesAtTag = "https://raw.githubusercontent.com/Muxumuscode/Bugout-Kit/";
constexpr size_t kReleaseCap = 512 * 1024;  // the release answer, with its notes; streamed, never kept

// "v2026.12.29": it goes into a web address, so nothing else is accepted.
bool plainTag(const char* tag) {
  const size_t n = strlen(tag);
  return n >= 2 && n <= 24 && tag[0] == 'v' && strspn(tag + 1, "0123456789.") == n - 1;
}

std::string readerVersion() {
  bugout::Pack pack;
  pack.load();
  return pack.version();
}
}  // namespace

void BugoutUpdateActivity::onEnter() {
  Activity::onEnter();
  mappedInput.setReaderTouchscreenOverride(true);
  auto wifi = makeUniqueNoThrow<WifiSelectionActivity>(renderer, mappedInput);
  if (!wifi) {
    LOG_ERR("BUG", "OOM: Wi-Fi selection");
    showResult(StrId::STR_MEMORY_ERROR, "", false);
    return;
  }
  WiFi.mode(WIFI_STA);
  startActivityForResult(std::move(wifi), [this](const ActivityResult& result) {
    pending = result.isCancelled ? Pending::Exit : Pending::Run;
  });
}

void BugoutUpdateActivity::onExit() {
  popup.clear();
  WiFi.disconnect(false);
  WiFi.mode(WIFI_OFF);
  mappedInput.setReaderTouchscreenOverride(false);
  Activity::onExit();
#ifndef SIMULATOR
  silentRestart();  // leave the minimal network boot, whatever happened
#endif
}

bool BugoutUpdateActivity::pollCancel() {
  if (cancelled) return true;
  mappedInput.update();
  if (mappedInput.isPressed(MappedInputManager::Button::Back) ||
      mappedInput.wasReleased(MappedInputManager::Button::Back)) {
    mappedInput.suppressNextBackRelease();
    cancelled = true;
  }
  if (mappedInput.wasHomeGesture() || TouchHeaderBackButton::wasTapped(mappedInput, renderer)) cancelled = true;
  RenderLock lock(*this);
  popup.handleInput(mappedInput, [this] { requestUpdate(); });
  return cancelled;
}

void BugoutUpdateActivity::showBusy(const StrId phase) {
  {
    RenderLock lock(*this);
    busy = true;
    progressText[0] = '\0';
    lastProgressAt = 0;
    const StrId options[] = {StrId::STR_CANCEL};
    popup.show(
        StrId::STR_BUGOUT_UPDATE, options, 1, 0, [this](int) { cancelled = true; },
        OptionPopup::Note(I18N.get(phase), progressText));
    popup.setCancelCallback([this] { cancelled = true; });
  }
  requestUpdateAndWait();
}

void BugoutUpdateActivity::showResult(const StrId title, std::string body, const bool retry) {
  RenderLock lock(*this);
  busy = false;
  noteTitle = I18N.get(title);
  noteBody = std::move(body);
  const StrId options[] = {StrId::STR_OK, StrId::STR_RETRY};
  popup.show(
      StrId::STR_BUGOUT_UPDATE, options, retry ? 2 : 1, 0,
      [this](int index) { pending = index == 1 ? Pending::Run : Pending::Exit; },
      OptionPopup::Note(noteTitle.c_str(), noteBody.c_str()));
  popup.setCancelCallback([this] { pending = Pending::Exit; });
  requestUpdate();
}

void BugoutUpdateActivity::progress(const size_t received) {
  const uint32_t now = millis();
  if (allBytes == 0 || (lastProgressAt && now - lastProgressAt < 750)) return;
  lastProgressAt = now;
  {
    RenderLock lock(*this);
    snprintf(progressText, sizeof(progressText), "%u%%",
             static_cast<unsigned>((uint64_t(doneBytes) + received) * 100 / allBytes));
  }
  requestUpdate(true);
}

BugoutUpdateActivity::Got BugoutUpdateActivity::fetchManifest(std::string& base, std::string& raw,
                                                              bugout::Manifest& manifest) {
  // Both requests check the server's certificate (ESP_HTTP).
  HttpDownloader::DownloadOptions options;
  options.shouldCancel = [this] { return pollCancel(); };
  options.maxBytes = kReleaseCap;
  options.maxRedirects = 2;
  HttpRequestDiagnostics diagnostics;
  {
    auto parser = makeUniqueNoThrow<ReleaseJsonParser>();
    if (!parser) {
      LOG_ERR("BUG", "OOM: release parser");
      return Got::Failed;
    }
    const auto result = HttpDownloader::streamUrl(
        kLatestRelease,
        [&parser](const uint8_t* data, const size_t size) {
          parser->feed(reinterpret_cast<const char*>(data), size);
          return true;
        },
        nullptr, "", "", options, &diagnostics);
    if (result != HttpDownloader::OK || !parser->foundTag() || !plainTag(parser->getTagName())) {
      LOG_ERR("BUG", "Newest release not found (%d, status %d)", static_cast<int>(result), diagnostics.status);
      return Got::Failed;
    }
    base = std::string(kFilesAtTag) + parser->getTagName() + "/mux/web/";
  }
  options.maxBytes = bugout::kManifestCap;
  options.maxRedirects = 0;
  raw.clear();
  const auto result = HttpDownloader::streamUrl(
      base + bugout::kManifestName,
      [&raw](const uint8_t* data, const size_t size) {
        raw.append(reinterpret_cast<const char*>(data), size);
        return true;
      },
      nullptr, "", "", options, &diagnostics);
  if (result != HttpDownloader::OK) {
    LOG_ERR("BUG", "%spack.json: %d, status %d", base.c_str(), static_cast<int>(result), diagnostics.status);
    return diagnostics.status == 404 ? Got::NoPack : Got::Failed;
  }
  if (!bugout::parseManifest(raw, manifest)) {
    LOG_ERR("BUG", "%spack.json does not read", base.c_str());
    return Got::Failed;
  }
  return Got::Ok;
}

bool BugoutUpdateActivity::download(const std::string& base, const std::string& raw, const bugout::Manifest& manifest) {
  const std::string dir = std::string(bugout::kNewDir) + "/";
  const std::string manifestPath = dir + bugout::kManifestName;
  if (!Storage.ensureDirectoryExists(bugout::kNewDir)) return false;
  if (Storage.exists(manifestPath.c_str()) && !Storage.remove(manifestPath.c_str())) return false;
  doneBytes = allBytes = 0;
  for (const uint32_t bytes : manifest.bytes) allBytes += bytes;
  for (int i = 0; i < bugout::kPackFiles; ++i) {
    HttpDownloader::DownloadOptions options;
    options.shouldCancel = [this] { return pollCancel(); };
    options.expectedBytes = options.maxBytes = manifest.bytes[i];
    options.maxRedirects = 0;
    const auto result = HttpDownloader::downloadToFile(
        base + bugout::kPackNames[i], dir + bugout::kPackNames[i],
        [this](const size_t received, size_t) { progress(received); }, nullptr, "", "", options);
    if (result != HttpDownloader::OK) {
      LOG_ERR("BUG", "%s: %d", bugout::kPackNames[i], static_cast<int>(result));
      return false;
    }
    doneBytes += manifest.bytes[i];
  }
  // Last: with pack.json there, the set counts as complete.
  HalFile file;
  if (!Storage.openFileForWrite("BUG", manifestPath, file)) return false;
  const bool written = file.write(raw.data(), raw.size()) == raw.size();
  return file.close() && written;
}

void BugoutUpdateActivity::run() {
  cancelled = false;
  showBusy(StrId::STR_BUGOUT_CHECKING);
  std::string base, raw;
  bugout::Manifest manifest;
  const Got got = fetchManifest(base, raw, manifest);
  if (cancelled) {
    pending = Pending::Exit;
    return;
  }
  if (got != Got::Ok) {
    showResult(got == Got::NoPack ? StrId::STR_BUGOUT_NO_PACK : StrId::STR_DOWNLOAD_FAILED, tr(STR_BUGOUT_UPDATE_KEPT),
               got == Got::Failed);
    return;
  }
  bugout::installWaiting();  // a set from Bugout Kit may be waiting, or an update may have been interrupted
  const std::string before = readerVersion();
  if (before == manifest.version && bugout::filesMatch(bugout::kDir, manifest)) {
    showResult(StrId::STR_BUGOUT_UP_TO_DATE, before, false);
    return;
  }
  showBusy(StrId::STR_DOWNLOADING);
  const bool fetched = download(base, raw, manifest);
  if (cancelled) {
    pending = Pending::Exit;
    return;
  }
  bugout::Install result = bugout::Install::None;
  if (fetched) {
    showBusy(StrId::STR_ASSET_VERIFYING);
    result = bugout::installWaiting();
  }
  const std::string now = readerVersion();
  LOG_INF("BUG", "Update: %s -> %s (offered %s, result %d)", before.c_str(), now.c_str(), manifest.version.c_str(),
          static_cast<int>(result));
  if (result == bugout::Install::Done) {
    showResult(StrId::STR_BUGOUT_UPDATED, before.empty() ? now : before + " > " + now, false);
  } else if (result == bugout::Install::NotNewer) {
    showResult(StrId::STR_BUGOUT_UP_TO_DATE, now, false);
  } else {
    showResult(StrId::STR_DOWNLOAD_FAILED, tr(STR_BUGOUT_UPDATE_KEPT), true);
  }
}

void BugoutUpdateActivity::loop() {
  const Pending next = pending;
  pending = Pending::None;
  if (next == Pending::Run) {
    run();
    return;
  }
  if (next == Pending::Exit) {
    onGoHome();
    return;
  }
  RenderLock lock(*this);
  popup.handleInput(mappedInput, [this] { requestUpdate(); });
}

void BugoutUpdateActivity::render(RenderLock&&) {
  renderer.clearScreen();
  TouchHeaderBackButton::drawCompact(renderer, tr(STR_BUGOUT_UPDATE));
  if (popup.isActive()) popup.processRender(renderer, mappedInput);
}

#endif  // INKMUX_BUGOUT
