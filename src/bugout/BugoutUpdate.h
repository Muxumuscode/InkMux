#pragma once

#include <cstdint>
#include <string>

#include "BugoutPack.h"

// Keeping the Bugout cards current. A new set arrives in a waiting folder, /bugout-new, with pack.json written last:
// from the reader itself (activities/bugout/BugoutUpdateActivity) or from Bugout Kit's "Update my reader" over USB or
// on the SD card. Either way installWaiting() decides: every file must match pack.json (size and SHA-256) and the
// whole set must read as cards and numbers. Then the folders are swapped, so files of two versions never mix.
// Whatever goes wrong, the reader keeps the set it has.
namespace bugout {

constexpr const char* kNewDir = "/bugout-new";
constexpr const char* kOldDir = "/bugout-old";
constexpr const char* kManifestName = "pack.json";
constexpr size_t kManifestCap = 4096;
constexpr int kPackFiles = 3;
constexpr const char* kPackNames[kPackFiles] = {"cards.json", "cards-es.json", "emergency.json"};

struct Manifest {
  std::string version;  // "2026-12-26g": later text is a later version
  uint32_t bytes[kPackFiles] = {};
  std::string sha256[kPackFiles];
};

// A version as Bugout Kit writes it: a date with an optional letter.
bool validVersion(const std::string& version);
// Reads pack.json. False unless it is format 1 and names exactly the three files, each with a sane size and checksum.
bool parseManifest(const std::string& raw, Manifest& out);
// The files in `dir` are exactly those of the manifest.
bool filesMatch(const char* dir, const Manifest& manifest);

enum class Install : uint8_t {
  None,      // nothing complete is waiting
  Done,      // the waiting set is now the reader's set
  NotNewer,  // the reader already has this set, or a later one; the waiting one was removed
  Rejected,  // the waiting set is damaged; it was removed
  Failed,    // the SD card would not change the folders; the reader still has its set
};
// Finishes a swap that a power cut interrupted, then takes a complete waiting set. Cheap when nothing is waiting.
Install installWaiting();

// Days since the cards' date ("2026-12-26"), or -1 when the date or the reader's clock is not known.
int daysOld(const std::string& date, int64_t now);
constexpr int kOldDays = 180;

}  // namespace bugout
