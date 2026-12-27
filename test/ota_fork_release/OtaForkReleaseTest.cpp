#include <gtest/gtest.h>

#include "OtaForkRelease.h"

namespace {
constexpr char kMetalio[] = "metalio_eink4_plus";
}

TEST(OtaForkRelease, NewerBuildOfTheSameBaseVersionIsNewer) {
  EXPECT_GT(
      ota_fork::compareBuildCounters("2.0.0-xray.1-eink4plus.15", "2.0.0-xray.1-eink4plus.14-metalio_eink4_plus"), 0);
  // Counters are numbers: 9 is older than 14, though "9" sorts after "14".
  EXPECT_GT(
      ota_fork::compareBuildCounters("2.0.0-xray.1-eink4plus.14", "2.0.0-xray.1-eink4plus.9-metalio_eink4_plus"), 0);
  EXPECT_GT(
      ota_fork::compareBuildCounters("2.0.0-xray.1-eink4plus.100", "2.0.0-xray.1-eink4plus.99-metalio_eink4_plus"),
      0);
}

TEST(OtaForkRelease, SameOrOlderBuildIsNotNewer) {
  EXPECT_EQ(
      ota_fork::compareBuildCounters("2.0.0-xray.1-eink4plus.14", "2.0.0-xray.1-eink4plus.14-metalio_eink4_plus"), 0);
  EXPECT_LT(
      ota_fork::compareBuildCounters("2.0.0-xray.1-eink4plus.14", "2.0.0-xray.1-eink4plus.15-metalio_eink4_plus"), 0);
  // A test build of the release that is out: nothing to offer.
  EXPECT_EQ(ota_fork::compareBuildCounters("2.0.0-xray.1-eink4plus.15",
                                           "2.0.0-xray.1-eink4plus.15-test1-metalio_eink4_plus"),
            0);
}

TEST(OtaForkRelease, EarlierCounterDecidesFirst) {
  EXPECT_GT(ota_fork::compareBuildCounters("2.0.0-xray.2-eink4plus.1", "2.0.0-xray.1-eink4plus.14-metalio_eink4_plus"),
            0);
  EXPECT_LT(ota_fork::compareBuildCounters("2.0.0-xray.1-eink4plus.20", "2.0.0-xray.2-eink4plus.1-metalio_eink4_plus"),
            0);
}

TEST(OtaForkRelease, BuildWithoutTheCounterIsOlder) {
  // The fork's first Metalio build reported no eink4plus counter.
  EXPECT_GT(ota_fork::compareBuildCounters("2.0.0-xray.1-eink4plus.14", "2.0.0-xray.1-metalio_eink4_plus"), 0);
}

TEST(OtaForkRelease, CrossInkVersionsAreLeftToTheBaseVersion) {
  // The device suffix and "x4-pro" hold digits and dashes but no counter.
  EXPECT_EQ(ota_fork::compareBuildCounters("v2.0.0", "2.0.0-x4-pro"), 0);
  EXPECT_EQ(ota_fork::compareBuildCounters("v2.0.1-rc.1", "2.0.1-x4-pro"), 0);
  EXPECT_EQ(ota_fork::compareBuildCounters("v2.0.0", "2.0.0-xray.2-x4-pro"), 0);
  EXPECT_EQ(ota_fork::compareBuildCounters("v2.0.0", "2.0.0-dev+feat/metalio-eink4plus"), 0);
  EXPECT_EQ(ota_fork::compareBuildCounters(nullptr, "2.0.0"), 0);
  EXPECT_EQ(ota_fork::compareBuildCounters("2.0.0", nullptr), 0);
}

TEST(OtaForkRelease, FirmwareFileOfTheDeviceMatches) {
  EXPECT_TRUE(ota_fork::isFirmwareAssetName("crossink-2.0.0-xray.1-eink4plus.14-metalio_eink4_plus-firmware.bin",
                                            kMetalio));
  EXPECT_TRUE(ota_fork::isFirmwareAssetName("x-metalio_eink4_plus-firmware.bin", kMetalio));
}

TEST(OtaForkRelease, OtherFilesDoNotMatch) {
  // The esptool image starts with the bootloader; the updater cannot write it.
  EXPECT_FALSE(ota_fork::isFirmwareAssetName(
      "crossink-2.0.0-xray.1-eink4plus.14-metalio_eink4_plus-esptool-full.bin", kMetalio));
  // The names used up to eink4plus.13.
  EXPECT_FALSE(
      ota_fork::isFirmwareAssetName("crossink-2.0.0-xray.1-eink4plus.13-metalio_eink4_plus-app.bin", kMetalio));
  EXPECT_FALSE(ota_fork::isFirmwareAssetName("crossink-2.0.0-xray.2-x4-pro-firmware.bin", kMetalio));
  EXPECT_FALSE(ota_fork::isFirmwareAssetName("crossink-2.0.0-xray.2-x4-pro-firmware.bin", "pro-x4"));
  // The device type must be a whole part of the name.
  EXPECT_FALSE(ota_fork::isFirmwareAssetName("crossink-notmetalio_eink4_plus-firmware.bin", kMetalio));
  EXPECT_FALSE(ota_fork::isFirmwareAssetName("metalio_eink4_plus-firmware.bin", kMetalio));
  EXPECT_FALSE(ota_fork::isFirmwareAssetName("-firmware.bin", kMetalio));
  EXPECT_FALSE(ota_fork::isFirmwareAssetName("", kMetalio));
  EXPECT_FALSE(ota_fork::isFirmwareAssetName(nullptr, kMetalio));
  EXPECT_FALSE(ota_fork::isFirmwareAssetName("crossink-x-firmware.bin", ""));
  EXPECT_FALSE(ota_fork::isFirmwareAssetName("crossink-x-firmware.bin", nullptr));
}
