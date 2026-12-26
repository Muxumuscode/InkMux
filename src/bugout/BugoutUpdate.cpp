#include "BugoutUpdate.h"

#include "InkMuxBuild.h"
#if INKMUX_BUGOUT

#include <ArduinoJson.h>
#include <HalStorage.h>
#include <Logging.h>
#include <Memory.h>
#include <mbedtls/sha256.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace bugout {
namespace {

constexpr uint32_t kFileCaps[kPackFiles] = {kCardsCap, kCardsCap, kNumbersCap};

std::string in(const char* dir, const char* name) { return std::string(dir) + "/" + name; }

bool ours(const char* name) {
  if (strcasecmp(name, kManifestName) == 0) return true;
  for (const char* own : kPackNames)
    if (strcasecmp(name, own) == 0) return true;
  return false;
}

bool fileSha256(const std::string& path, const uint32_t bytes, std::string& hex) {
  // 4 KB on the heap: too big for the task stack, and freed on every return.
  auto buffer = makeUniqueNoThrow<uint8_t[]>(4096);
  HalFile file;
  if (!buffer || !Storage.openFileForRead("BUG", path, file)) return false;
  if (file.isDirectory() || file.fileSize() != bytes) {
    file.close();
    return false;
  }
  mbedtls_sha256_context hash;
  mbedtls_sha256_init(&hash);
  bool ok = mbedtls_sha256_starts(&hash, 0) == 0;
  uint32_t done = 0;
  while (ok && done < bytes) {
    const int n = file.read(buffer.get(), 4096);
    ok = n > 0 && mbedtls_sha256_update(&hash, buffer.get(), n) == 0;
    if (ok) done += n;
  }
  uint8_t digest[32];
  ok = ok && done == bytes && mbedtls_sha256_finish(&hash, digest) == 0;
  mbedtls_sha256_free(&hash);
  file.close();
  if (!ok) return false;
  char text[65];
  for (int i = 0; i < 32; ++i) snprintf(text + i * 2, 3, "%02x", digest[i]);
  hex = text;
  return true;
}

// Removes Bugout's own files and the folder. Anything else found inside is somebody's file: it moves to /bugout.
bool dropDir(const char* dir) {
  if (!Storage.exists(dir)) return true;
  std::vector<std::string> others;
  {
    HalFile folder = Storage.open(dir);
    if (!folder || !folder.isDirectory()) return false;
    char name[128];
    for (HalFile entry = folder.openNextFile(); entry; entry = folder.openNextFile()) {
      entry.getName(name, sizeof(name));
      if (!ours(name)) others.emplace_back(name);
      entry.close();
    }
    folder.close();
  }
  for (const auto& name : others) {
    const std::string to = in(kDir, name.c_str());
    if (Storage.exists(to.c_str()) || !Storage.rename(in(dir, name.c_str()).c_str(), to.c_str()))
      LOG_ERR("BUG", "Left %s in %s", name.c_str(), dir);
  }
  // pack.json first: without it a half-removed waiting set is never taken for a complete one.
  Storage.remove(in(dir, kManifestName).c_str());
  for (const char* own : kPackNames) Storage.remove(in(dir, own).c_str());
  return Storage.rmdir(dir);
}

// The old folder is only a leftover once /bugout is there; without /bugout it is the reader's set.
void recover() {
  if (!Storage.exists(kOldDir)) return;
  if (!Storage.exists(kDir)) {
    LOG_INF("BUG", "Putting back the cards an interrupted update moved");
    if (!Storage.rename(kOldDir, kDir)) LOG_ERR("BUG", "Could not put %s back", kOldDir);
    return;
  }
  if (!dropDir(kOldDir)) LOG_ERR("BUG", "Could not remove %s", kOldDir);
}

bool wholeSet(const Pack& pack) {
  return pack.cards(Lang::En).state == FileState::Ok && pack.cards(Lang::Es).state == FileState::Ok &&
         pack.numbers().state == FileState::Ok;
}

Install reject(const char* why) {
  LOG_ERR("BUG", "New cards refused: %s", why);
  dropDir(kNewDir);
  return Install::Rejected;
}

}  // namespace

bool validVersion(const std::string& v) {
  if (v.size() != 10 && v.size() != 11) return false;
  for (size_t i = 0; i < 10; ++i) {
    const bool dash = i == 4 || i == 7;
    if (dash ? v[i] != '-' : (v[i] < '0' || v[i] > '9')) return false;
  }
  return v.size() == 10 || (v[10] >= 'a' && v[10] <= 'z');
}

bool parseManifest(const std::string& raw, Manifest& out) {
  JsonDocument doc;
  if (raw.size() > kManifestCap || deserializeJson(doc, raw) || (doc["format"] | 0) != 1) return false;
  out.version = doc["version"] | "";
  JsonArrayConst files = doc["files"].as<JsonArrayConst>();
  if (!validVersion(out.version) || files.isNull() || files.size() != kPackFiles) return false;
  for (int i = 0; i < kPackFiles; ++i) {
    JsonVariantConst file = files[i];
    const char* sha = file["sha256"] | "";
    if (strcmp(file["name"] | "", kPackNames[i]) != 0 || strlen(sha) != 64 || strspn(sha, "0123456789abcdef") != 64)
      return false;
    out.bytes[i] = file["bytes"] | 0U;
    if (out.bytes[i] == 0 || out.bytes[i] > kFileCaps[i]) return false;
    out.sha256[i] = sha;
  }
  return true;
}

bool filesMatch(const char* dir, const Manifest& manifest) {
  for (int i = 0; i < kPackFiles; ++i) {
    std::string hex;
    if (!fileSha256(in(dir, kPackNames[i]), manifest.bytes[i], hex) || hex != manifest.sha256[i]) {
      LOG_INF("BUG", "%s/%s is not the file of %s", dir, kPackNames[i], manifest.version.c_str());
      return false;
    }
  }
  return true;
}

Install installWaiting() {
  recover();
  const std::string manifestPath = in(kNewDir, kManifestName);
  if (!Storage.exists(manifestPath.c_str())) return Install::None;  // nothing, or a copy that has not finished

  std::string raw;
  Manifest manifest;
  if (!Storage.readFileToString("BUG", manifestPath, kManifestCap, raw) || !parseManifest(raw, manifest))
    return reject("pack.json does not read");
  if (!filesMatch(kNewDir, manifest)) return reject("a file does not match pack.json");
  {
    Pack pack;
    pack.load(kNewDir);
    if (!wholeSet(pack) || pack.version() != manifest.version) return reject("the set does not read whole");
  }
  if (Storage.exists(kDir)) {
    // Keep a whole set that is later, or this same one. A damaged or mixed set is replaced whatever its version says.
    Pack pack;
    pack.load();
    if (wholeSet(pack) &&
        (pack.version() > manifest.version || (pack.version() == manifest.version && filesMatch(kDir, manifest)))) {
      LOG_INF("BUG", "Cards %s stay (offered %s)", pack.version().c_str(), manifest.version.c_str());
      dropDir(kNewDir);
      return Install::NotNewer;
    }
    if (Storage.exists(kOldDir) || !Storage.rename(kDir, kOldDir)) {
      LOG_ERR("BUG", "Could not move the old cards aside");
      return Install::Failed;
    }
  }
  if (!Storage.rename(kNewDir, kDir)) {
    LOG_ERR("BUG", "Could not put the new cards in place");
    recover();
    return Install::Failed;
  }
  recover();
  LOG_INF("BUG", "Cards are now %s", manifest.version.c_str());
  return Install::Done;
}

int daysOld(const std::string& date, const int64_t now) {
  if (date.size() < 10 || !validVersion(date.substr(0, 10)) || now < 1767225600)
    return -1;  // clock before 2026: not set
  int y = atoi(date.c_str());
  const int m = atoi(date.c_str() + 5), d = atoi(date.c_str() + 8);
  // Days since 1970-01-01 (Howard Hinnant's days_from_civil).
  y -= m <= 2;
  const int era = y / 400, yoe = y - era * 400;
  const int doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
  const int64_t day = int64_t(era) * 146097 + yoe * 365 + yoe / 4 - yoe / 100 + doy - 719468;
  const int64_t age = now / 86400 - day;
  return age < 0 ? 0 : static_cast<int>(age);
}

}  // namespace bugout

#endif  // INKMUX_BUGOUT
