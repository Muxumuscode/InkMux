#pragma once

#include "DailySchedule.h"

namespace DarkModeSchedule {
constexpr uint8_t kSlotCount = 48;
constexpr uint8_t kDefaultOn = 44;   // 22:00
constexpr uint8_t kDefaultOff = 14;  // 07:00

using DailySchedule::Boundary;

// Uses the same fixed, quarter-hour UTC offset as CrossInk's displayed clock.
Boundary latestBoundary(int64_t utcSeconds, uint8_t utcOffsetQ, uint8_t onSlot, uint8_t offSlot);
}  // namespace DarkModeSchedule
