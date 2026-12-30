#include "DarkModeSchedule.h"

namespace DarkModeSchedule {
Boundary latestBoundary(const int64_t utcSeconds, const uint8_t utcOffsetQ, const uint8_t onSlot,
                        const uint8_t offSlot) {
  return DailySchedule::latestBoundary(utcSeconds, utcOffsetQ, onSlot, offSlot, kSlotCount);
}
}  // namespace DarkModeSchedule
