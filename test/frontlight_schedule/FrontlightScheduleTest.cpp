#include <gtest/gtest.h>

#include "FrontlightSchedule.h"

namespace {
constexpr uint16_t timeOfDay(const uint8_t hour, const uint8_t minute = 0) {
  return static_cast<uint16_t>(hour * 60 + minute);
}
}  // namespace

TEST(FrontlightSchedule, DisabledOrIncompleteWindowIsInactive) {
  EXPECT_FALSE(FrontlightSchedule::hasCompleteWindow(false, timeOfDay(18), timeOfDay(7)));
  EXPECT_FALSE(FrontlightSchedule::hasCompleteWindow(true, FrontlightSchedule::kUnsetTimeOfDay, timeOfDay(7)));
  EXPECT_FALSE(FrontlightSchedule::hasCompleteWindow(true, timeOfDay(18), FrontlightSchedule::kUnsetTimeOfDay));
}

TEST(FrontlightSchedule, ScheduleWinsOverRestoreAndFollowsMinuteTransitions) {
  using namespace FrontlightSchedule;
  constexpr int64_t midnight = 1764547200 + 4 * 3600;  // Local midnight in UTC-4.
  const auto at = [](int minute) {
    return latestBoundary(midnight + minute * 60, 32, true, timeOfDay(21, 13), timeOfDay(7, 5));
  };
  const auto morning = at(timeOfDay(7, 5));
  EXPECT_TRUE(at(timeOfDay(7, 4)).on);
  EXPECT_FALSE(lightOnAtBoot(false, true, true, morning));
  EXPECT_TRUE(lightOnAtBoot(false, false, false, at(timeOfDay(21, 13))));
  EXPECT_FALSE(at(timeOfDay(21, 12)).isNew(morning.key));
  EXPECT_TRUE(at(timeOfDay(21, 13)).isNew(morning.key));
  EXPECT_EQ(at(0).key, at(-1).key);
  EXPECT_TRUE(lightOnAtBoot(false, true, true, {}));
  EXPECT_FALSE(lightOnAtBoot(false, false, true, {}));
  EXPECT_FALSE(latestBoundary(0, 32, true, 1, 2).isNew(0));
}

TEST(FrontlightSchedule, SilentRestartPreservesLightStateWithoutWakePolicy) {
  EXPECT_TRUE(FrontlightSchedule::shouldPreserveLightAcrossRestart(/*isSilentReboot=*/true));
  EXPECT_FALSE(FrontlightSchedule::shouldPreserveLightAcrossRestart(/*isSilentReboot=*/false));
  EXPECT_TRUE(FrontlightSchedule::shouldRestoreLightOnStart(
      /*preserveLightAcrossRestart=*/true, /*restoreOnWake=*/false, /*wasLightOnBeforeSleep=*/true));
  EXPECT_FALSE(FrontlightSchedule::shouldRestoreLightOnStart(
      /*preserveLightAcrossRestart=*/true, /*restoreOnWake=*/true, /*wasLightOnBeforeSleep=*/false));
  EXPECT_TRUE(FrontlightSchedule::lightOnAtBoot(true, false, true, {1, false}));
  EXPECT_FALSE(FrontlightSchedule::lightOnAtBoot(true, true, false, {1, true}));
}

TEST(FrontlightSchedule, SameEndpointIsAnEmptyWindow) {
  EXPECT_FALSE(FrontlightSchedule::hasCompleteWindow(true, timeOfDay(18), timeOfDay(18)));
  EXPECT_FALSE(FrontlightSchedule::containsTimeOfDay(timeOfDay(18), timeOfDay(18), timeOfDay(18)));
}

TEST(FrontlightSchedule, NormalWindowIncludesStartAndExcludesEnd) {
  EXPECT_TRUE(FrontlightSchedule::containsTimeOfDay(timeOfDay(7), timeOfDay(22), timeOfDay(7)));
  EXPECT_TRUE(FrontlightSchedule::containsTimeOfDay(timeOfDay(7), timeOfDay(22), timeOfDay(21, 59)));
  EXPECT_FALSE(FrontlightSchedule::containsTimeOfDay(timeOfDay(7), timeOfDay(22), timeOfDay(22)));
}

TEST(FrontlightSchedule, OvernightWindowWrapsMidnight) {
  EXPECT_TRUE(FrontlightSchedule::containsTimeOfDay(timeOfDay(21), timeOfDay(7), timeOfDay(23)));
  EXPECT_TRUE(FrontlightSchedule::containsTimeOfDay(timeOfDay(21), timeOfDay(7), timeOfDay(6, 59)));
  EXPECT_FALSE(FrontlightSchedule::containsTimeOfDay(timeOfDay(21), timeOfDay(7), timeOfDay(12)));
}

TEST(FrontlightSchedule, LocalTimeOfDayAppliesQuarterHourOffset) {
  EXPECT_EQ(FrontlightSchedule::localTimeOfDay(23, 45, 52), timeOfDay(0, 45));  // UTC+1
  EXPECT_EQ(FrontlightSchedule::localTimeOfDay(0, 15, 44), timeOfDay(23, 15));  // UTC-1
}

TEST(FrontlightSchedule, UnsetTimeStartsAtNoonAndRoundTripsTwelveHourValues) {
  const auto unset = FrontlightSchedule::timeOfDayFromMinutes(FrontlightSchedule::kUnsetTimeOfDay);
  EXPECT_EQ(unset.hour12, 12);
  EXPECT_EQ(unset.minute, 0);
  EXPECT_TRUE(unset.isPm);

  const auto midnight = FrontlightSchedule::timeOfDayFromMinutes(0);
  EXPECT_EQ(midnight.hour12, 12);
  EXPECT_FALSE(midnight.isPm);
  EXPECT_EQ(FrontlightSchedule::minutesFromTimeOfDay(midnight.hour12, midnight.minute, midnight.isPm), 0);

  const auto afternoon = FrontlightSchedule::timeOfDayFromMinutes(timeOfDay(16, 43));
  EXPECT_EQ(afternoon.hour12, 4);
  EXPECT_EQ(afternoon.minute, 43);
  EXPECT_TRUE(afternoon.isPm);
  EXPECT_EQ(FrontlightSchedule::minutesFromTimeOfDay(afternoon.hour12, afternoon.minute, afternoon.isPm),
            timeOfDay(16, 43));
}
