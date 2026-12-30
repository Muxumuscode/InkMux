#pragma once

#include <cstdint>

namespace DailySchedule {
struct Boundary {
  uint64_t key = 0;
  bool on = false;

  bool isNew(uint64_t applied) const { return key != 0 && key != applied; }

  bool shouldApply(uint64_t applied, bool waking, bool current) const {
    return isNew(applied) || (key != 0 && waking && current != on);
  }
};

// A key identifies the latest transition and schedule configuration. Using
// the original slot count keeps persisted dark mode keys compatible.
constexpr Boundary latestBoundary(int64_t utcSeconds, uint8_t utcOffsetQ, uint16_t start, uint16_t end,
                                  uint16_t slots) {
  if (utcSeconds < 1735689600LL || utcSeconds >= 4102444800LL || utcOffsetQ > 104 || start >= slots || end >= slots ||
      start == end) {
    return {};
  }
  constexpr int day = 1440;
  const int step = day / slots;
  const int64_t utcMinutes = utcSeconds / 60;
  const int local = static_cast<int>((utcMinutes + (static_cast<int>(utcOffsetQ) - 48) * 15) % day);
  const int sinceOn = (local - start * step + day) % day;
  const int sinceOff = (local - end * step + day) % day;
  const bool on = sinceOn < sinceOff;
  const auto transition = static_cast<uint64_t>(utcMinutes - (on ? sinceOn : sinceOff));
  const uint32_t config = (static_cast<uint32_t>(utcOffsetQ) * slots + start) * slots + end;
  return {transition * (105U * slots * slots) + config, on};
}
}  // namespace DailySchedule
