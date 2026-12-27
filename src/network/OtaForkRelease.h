#pragma once

// How this fork's releases differ from CrossInk's, for the update check.
//
// CrossInk tags a release "v2.0.0" and names its files "firmware-<device>.bin".
// This fork keeps CrossInk's base version and counts its own builds after it:
// the tag is "2.0.0-xray.1-eink4plus.14", the firmware reports
// "2.0.0-xray.1-eink4plus.14-metalio_eink4_plus", and the file for the update
// is "crossink-<tag>-<device>-firmware.bin".
//
// Plain C string code with no platform headers, so the host suite can test it
// (test/ota_fork_release).

#include <cstddef>
#include <cstring>

namespace ota_fork {

namespace detail {

inline bool isDigit(const char c) { return c >= '0' && c <= '9'; }

inline bool isLabelChar(const char c) {
  return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || isDigit(c) || c == '_';
}

// A build counter is "-<label>.<number>" with the number ending the version or
// followed by '-' or '+': "-xray.1", "-eink4plus.14". The device suffix
// ("-metalio_eink4_plus") and markers such as "-test1" have no ".<number>" and
// are not counters. Reads the one that starts at `dash`; false if there is none.
inline bool readCounter(const char* dash, const char*& label, size_t& labelLength, long& number, const char*& end) {
  if (dash == nullptr || *dash != '-') return false;
  const char* p = dash + 1;
  const char* const labelStart = p;
  while (isLabelChar(*p)) ++p;
  if (p == labelStart || *p != '.' || !isDigit(p[1])) return false;
  const size_t length = static_cast<size_t>(p - labelStart);
  ++p;
  long value = 0;
  while (isDigit(*p)) {
    if (value < 100000000L) value = value * 10 + (*p - '0');
    ++p;
  }
  if (*p != '\0' && *p != '-' && *p != '+') return false;
  label = labelStart;
  labelLength = length;
  number = value;
  end = p;
  return true;
}

// The counter called `label` in `version`, or -1 when it has none.
inline long findCounter(const char* version, const char* label, const size_t labelLength) {
  for (const char* p = strchr(version, '-'); p != nullptr; p = strchr(p + 1, '-')) {
    const char* found = nullptr;
    size_t foundLength = 0;
    long number = 0;
    const char* end = nullptr;
    if (readCounter(p, found, foundLength, number, end) && foundLength == labelLength &&
        strncmp(found, label, labelLength) == 0) {
      return number;
    }
  }
  return -1;
}

inline bool hasCounter(const char* version) {
  for (const char* p = strchr(version, '-'); p != nullptr; p = strchr(p + 1, '-')) {
    const char* label = nullptr;
    size_t labelLength = 0;
    long number = 0;
    const char* end = nullptr;
    if (readCounter(p, label, labelLength, number, end)) return true;
  }
  return false;
}

}  // namespace detail

// Compares the build counters of two versions whose base version ("2.0.0") is
// the same. Positive when `latest` is the newer build, negative when it is the
// older one, 0 when the counters say nothing either way.
//
// The counters of `latest` are taken in the order they are written, and the
// first one that differs decides. A counter that `current` lacks counts as
// older: "2.0.0-xray.1-metalio_eink4_plus", the fork's first build, is older
// than every "2.0.0-xray.1-eink4plus.N".
//
// A running firmware without any counter is a CrossInk build ("2.0.0-x4-pro"):
// its versions are told apart by the base version alone, so the answer is 0.
inline int compareBuildCounters(const char* latest, const char* current) {
  if (latest == nullptr || current == nullptr || !detail::hasCounter(current)) return 0;
  for (const char* p = strchr(latest, '-'); p != nullptr; p = strchr(p + 1, '-')) {
    const char* label = nullptr;
    size_t labelLength = 0;
    long latestNumber = 0;
    const char* end = nullptr;
    if (!detail::readCounter(p, label, labelLength, latestNumber, end)) continue;
    const long currentNumber = detail::findCounter(current, label, labelLength);
    if (latestNumber != currentNumber) return latestNumber > currentNumber ? 1 : -1;
  }
  return 0;
}

// True for the firmware-alone file of this fork's releases for `deviceType`:
// a name ending in "-<deviceType>-firmware.bin". The full image for esptool
// ("...-<deviceType>-esptool-full.bin") does not match; it is not a file the
// updater can write.
inline bool isFirmwareAssetName(const char* assetName, const char* deviceType) {
  static constexpr char kSuffix[] = "-firmware.bin";
  if (assetName == nullptr || deviceType == nullptr || deviceType[0] == '\0') return false;
  const size_t nameLength = strlen(assetName);
  const size_t typeLength = strlen(deviceType);
  const size_t suffixLength = sizeof(kSuffix) - 1;
  // One more for the '-' in front of the device type.
  if (nameLength < typeLength + suffixLength + 1) return false;
  const char* const suffix = assetName + nameLength - suffixLength;
  if (strcmp(suffix, kSuffix) != 0) return false;
  const char* const type = suffix - typeLength;
  return type[-1] == '-' && strncmp(type, deviceType, typeLength) == 0;
}

}  // namespace ota_fork
