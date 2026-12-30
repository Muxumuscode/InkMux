#include <Arduino.h>
#include <BoardConfig.h>
#if FREEINK_DEVICE_LILYGO
#include <BatteryMonitor.h>
#include <BoardT5S3.h>
#include <PowerManager.h>
// Set just before an auto-sleep whose setting is Power Off; the sleep park hook
// (setup()) then cuts the battery instead of deep sleeping.
bool t5PowerOffOnSleep = false;
// Safe mode: woken with BOOT while IO48 is held. This boot opens Home instead
// of the last book, keeps plugins off for the session and offers a settings
// reset (SafeModeActivity).
bool t5SafeModeBoot = false;
#define T5_SAFE_MODE_BOOT t5SafeModeBoot
#else
#define T5_SAFE_MODE_BOOT false
#endif
#include <CrossInkHalFrontlight.h>
#include <FilePublication.h>
#include <FontCacheManager.h>
#include <FontDecompressor.h>
#include <FreeInkUIGfxRenderer.h>
#include <FreeInkUIIcon.h>
#include <FsHelpers.h>
#include <GfxRenderer.h>
#include <HalClock.h>
#include <HalDisplay.h>
#include <HalGPIO.h>
#include <HalPowerManager.h>
#include <HalScreenCalibration.h>
#include <HalStorage.h>
#include <HalSystem.h>
#include <HalTiltSensor.h>
#include <I18n.h>
#include <LibraryBuilder.h>
#include <LibraryScanSleepToken.h>
#include <Logging.h>
#include <Memory.h>
#include <SPI.h>
#include <TrustedTime.h>

#include <cstdlib>

#include "InkMuxBuild.h"
#include "sync/ProgressBookIterator.h"
#include "tts/ReadAloud.h"
#include "util/PluginEvents.h"
#if !defined(SIMULATOR) && !FREEINK_MCU_C3
#include <XteinkDetect.h>
#endif
#include <builtinFonts/all.h>
#include <uzlib.h>

#include "AppCapabilities.h"
#if FREEINK_DEVICE_PICCO
#include "util/SlideSwitchToggle.h"
#endif
#include "DeviceCapabilities.h"
#include "util/UsbSleepWakeToken.h"

#ifdef SIMULATOR
using esp_reset_reason_t = int;
using esp_sleep_wakeup_cause_t = int;
enum : int {
  ESP_RST_UNKNOWN = 0,
  ESP_RST_POWERON,
  ESP_RST_EXT,
  ESP_RST_SW,
  ESP_RST_PANIC,
  ESP_RST_INT_WDT,
  ESP_RST_TASK_WDT,
  ESP_RST_WDT,
  ESP_RST_DEEPSLEEP,
  ESP_RST_BROWNOUT,
  ESP_RST_SDIO,
  ESP_RST_USB,
  ESP_RST_JTAG,
  ESP_RST_EFUSE,
  ESP_RST_PWR_GLITCH,
  ESP_RST_CPU_LOCKUP
};
enum : int {
  ESP_SLEEP_WAKEUP_UNDEFINED = 0,
  ESP_SLEEP_WAKEUP_ALL,
  ESP_SLEEP_WAKEUP_EXT0,
  ESP_SLEEP_WAKEUP_EXT1,
  ESP_SLEEP_WAKEUP_TIMER,
  ESP_SLEEP_WAKEUP_TOUCHPAD,
  ESP_SLEEP_WAKEUP_ULP,
  ESP_SLEEP_WAKEUP_GPIO,
  ESP_SLEEP_WAKEUP_UART,
  ESP_SLEEP_WAKEUP_WIFI,
  ESP_SLEEP_WAKEUP_COCPU,
  ESP_SLEEP_WAKEUP_COCPU_TRAP_TRIG,
  ESP_SLEEP_WAKEUP_BT
};
inline esp_reset_reason_t esp_reset_reason() { return ESP_RST_UNKNOWN; }
inline esp_sleep_wakeup_cause_t esp_sleep_get_wakeup_cause() { return ESP_SLEEP_WAKEUP_UNDEFINED; }
#else
#include <esp_heap_caps.h>
#include <esp_sleep.h>
#include <esp_system.h>
#endif
#if FREEINK_DEVICE_METALIO_EINK4_PLUS
#include <HalPanelVcom.h>
#include <MetalioPlusPanelIdle.h>
#include <WiFi.h>
#include <esp_wifi.h>
#endif

#include <algorithm>
#include <array>
#include <cstring>
#include <string>

#ifndef SIMULATOR
#include <nvs.h>
#endif

#include "AppVersion.h"
#include "CrossPointSettings.h"
#include "CrossPointState.h"
#include "DeviceCapabilities.h"
#include "FilenameFontSystem.h"
#include "GlobalActions.h"
#include "HapticFeedback.h"
#include "HyphenationPackStore.h"
#include "KOReaderCredentialStore.h"
#include "MappedInputManager.h"
#include "OpdsServerStore.h"
#include "RecentBooksStore.h"
#include "SdCardFontSystem.h"
#include "SilentRestart.h"
#include "activities/Activity.h"
#include "activities/ActivityManager.h"
#include "activities/boot_sleep/ChargingBookPreparation.h"
#include "activities/boot_sleep/ImageFolderIndex.h"
#include "activities/bugout/BugoutActivity.h"
#include "activities/bugout/BugoutUpdateActivity.h"
#include "activities/home/BookActions.h"
#include "activities/network/AskMiniActivity.h"
#include "activities/reader/EpubReaderActivity.h"
#include "activities/reader/EpubReaderMenuModel.h"
#include "activities/reader/KOReaderSyncActivity.h"
#include "activities/reader/ReaderUtils.h"
#include "activities/reader/ReadingStatsUtils.h"
#include "activities/reader/StatsBackup.h"
#include "activities/settings/AssetDownloadActivity.h"
#include "activities/settings/FontDownloadActivity.h"
#include "activities/settings/KOReaderAuthActivity.h"
#include "activities/settings/KOReaderSettingsActivity.h"
#include "activities/settings/OtaUpdateActivity.h"
#include "activities/settings/SdFirmwareUpdateActivity.h"
#include "components/UITheme.h"
#include "components/icons/hiResIcons.h"
#include "components/icons/tablerFilledIcons.h"
#include "fontIds.h"
#include "minimux/AskMini.h"
#include "minimux/SleepSync.h"
#include "network/UsbSerialFileTransfer.h"
#include "util/ChargePreparationRestartToken.h"
#ifndef SIMULATOR
#include "WifiCredentialStore.h"
#include "network/SleepBookSync.h"
#include "network/WifiUtils.h"
#endif
#include "platform/PendingFirmwareBoot.h"
#include "platform/UsbSerialJtagHandoff.h"
#include "util/PluginBundle.h"
#ifdef SIMULATOR
#include <SimulatorLifecycle.h>

#include "simulator/SimulatorHomeKeyInput.h"
#include "simulator/SimulatorSmokeTest.h"
#endif
#include "util/BatteryDiagnosticLog.h"
#include "util/ButtonNavigator.h"
#include "util/ButtonShortcutController.h"
#include "util/Dictionary.h"
#include "util/DictionaryRegistry.h"
#include "util/FrontlightSchedule.h"
#include "util/ScreenshotUtil.h"
#include "util/SleepWakePolicy.h"

GfxRenderer renderer(display);
MappedInputManager mappedInputManager(gpio, renderer);
ActivityManager activityManager(renderer, mappedInputManager);
FontDecompressor fontDecompressor;
SdCardFontSystem sdFontSystem;
DictionaryRegistry dictionaryRegistry;
FontCacheManager fontCacheManager(renderer.getFontMap(), renderer.getSdCardFonts());
static unsigned long allowSleepAt = 0;
static ButtonShortcutController buttonShortcutController;
static unsigned long lastX4ProHomeKeyTapAt = 0;
static bool x4ProHomeKeyTapPending = false;
// A held power button can span deep-sleep wake and the first main-loop frame.
// Do not treat that wake gesture as an in-session shortcut until it has been released.
static bool powerButtonReleasedSinceWake = false;
// Wake can continue once its hold has been verified. Swallow the release that
// ends that wake gesture so it cannot become an in-session button action.
static bool wakePowerReleasePending = false;

namespace {
constexpr unsigned long X4PRO_HOME_KEY_DOUBLE_TAP_MS = 300;

struct QuickLockBadgeBackdrop {
  static constexpr int SIZE = 40;
#if FREEINK_DEVICE_METALIO_EINK4_PLUS
  // SIZE is in UI units: at the Plus's 1.5x UI scale the square is 60 panel
  // pixels (61 with rounding), which straddle at most nine bytes per row.
  static constexpr size_t MAX_BYTES = 10 * 64;
#else
  // A 40 px square can straddle at most six 1-bit framebuffer bytes per row.
  static constexpr size_t MAX_BYTES = 6 * SIZE;
#endif

  std::array<uint8_t, MAX_BYTES> pixels{};
  int x = 0;
  int y = 0;
  size_t size = 0;
  GfxRenderer::Orientation orientation = GfxRenderer::Portrait;
  bool valid = false;

  void save(GfxRenderer& renderer, const int savedX, const int savedY) {
    x = savedX;
    y = savedY;
    orientation = renderer.getOrientation();
    size = renderer.getRegionByteSize(x, y, SIZE, SIZE);
    valid = size > 0 && size <= pixels.size() && renderer.copyRegionToBuffer(x, y, SIZE, SIZE, pixels.data(), size);
  }

  bool restore(GfxRenderer& renderer) {
    if (!valid || renderer.getOrientation() != orientation) return false;
    valid = false;
    return renderer.copyBufferToRegion(x, y, SIZE, SIZE, pixels.data(), size);
  }
};

QuickLockBadgeBackdrop quickLockBadgeBackdrop;
}  // namespace

static void logBootHeap(const char* stage) {
  LOG_DBG("BOOTMEM", "%s: free=%u maxAlloc=%u", stage, ESP.getFreeHeap(), ESP.getMaxAllocHeap());
}

// Fonts
#if !CROSSINK_SCALABLE_FONTS
EpdFont lexenddeca10RegularFont(&lexenddeca_10_regular);
EpdFont lexenddeca10BoldFont(&lexenddeca_10_bold);
EpdFont lexenddeca10ItalicFont(&lexenddeca_10_italic);
EpdFont lexenddeca10BoldItalicFont(&lexenddeca_10_bolditalic);
EpdFontFamily lexenddeca10FontFamily(&lexenddeca10RegularFont, &lexenddeca10BoldFont, &lexenddeca10ItalicFont,
                                     &lexenddeca10BoldItalicFont);
EpdFont lexenddeca12RegularFont(&lexenddeca_12_regular);
EpdFont lexenddeca12BoldFont(&lexenddeca_12_bold);
EpdFont lexenddeca12ItalicFont(&lexenddeca_12_italic);
EpdFont lexenddeca12BoldItalicFont(&lexenddeca_12_bolditalic);
EpdFontFamily lexenddeca12FontFamily(&lexenddeca12RegularFont, &lexenddeca12BoldFont, &lexenddeca12ItalicFont,
                                     &lexenddeca12BoldItalicFont);
EpdFont lexenddeca14RegularFont(&lexenddeca_14_regular);
EpdFont lexenddeca14BoldFont(&lexenddeca_14_bold);
EpdFont lexenddeca14ItalicFont(&lexenddeca_14_italic);
EpdFont lexenddeca14BoldItalicFont(&lexenddeca_14_bolditalic);
EpdFontFamily lexenddeca14FontFamily(&lexenddeca14RegularFont, &lexenddeca14BoldFont, &lexenddeca14ItalicFont,
                                     &lexenddeca14BoldItalicFont);
EpdFont lexenddeca16RegularFont(&lexenddeca_16_regular);
EpdFont lexenddeca16BoldFont(&lexenddeca_16_bold);
EpdFont lexenddeca16ItalicFont(&lexenddeca_16_italic);
EpdFont lexenddeca16BoldItalicFont(&lexenddeca_16_bolditalic);
EpdFontFamily lexenddeca16FontFamily(&lexenddeca16RegularFont, &lexenddeca16BoldFont, &lexenddeca16ItalicFont,
                                     &lexenddeca16BoldItalicFont);
EpdFont bitter10RegularFont(&bitter_10_regular);
EpdFont bitter10BoldFont(&bitter_10_bold);
EpdFont bitter10ItalicFont(&bitter_10_italic);
EpdFont bitter10BoldItalicFont(&bitter_10_bolditalic);
EpdFontFamily bitter10FontFamily(&bitter10RegularFont, &bitter10BoldFont, &bitter10ItalicFont, &bitter10BoldItalicFont);
EpdFont bitter12RegularFont(&bitter_12_regular);
EpdFont bitter12BoldFont(&bitter_12_bold);
EpdFont bitter12ItalicFont(&bitter_12_italic);
EpdFont bitter12BoldItalicFont(&bitter_12_bolditalic);
EpdFontFamily bitter12FontFamily(&bitter12RegularFont, &bitter12BoldFont, &bitter12ItalicFont, &bitter12BoldItalicFont);
EpdFont bitter14RegularFont(&bitter_14_regular);
EpdFont bitter14BoldFont(&bitter_14_bold);
EpdFont bitter14ItalicFont(&bitter_14_italic);
EpdFont bitter14BoldItalicFont(&bitter_14_bolditalic);
EpdFontFamily bitter14FontFamily(&bitter14RegularFont, &bitter14BoldFont, &bitter14ItalicFont, &bitter14BoldItalicFont);
EpdFont bitter16RegularFont(&bitter_16_regular);
EpdFont bitter16BoldFont(&bitter_16_bold);
EpdFont bitter16ItalicFont(&bitter_16_italic);
EpdFont bitter16BoldItalicFont(&bitter_16_bolditalic);
EpdFontFamily bitter16FontFamily(&bitter16RegularFont, &bitter16BoldFont, &bitter16ItalicFont, &bitter16BoldItalicFont);

#endif
// Boards with a UI scale draw the UI faces from 2-bit data. A 1.5x board has
// the faces at their drawn sizes (12, 15 and 18 pt); another scale gets the
// 8, 10 and 12 pt faces scaled at runtime (GfxRenderer::insertUiFont).
// Unscaled boards keep CrossInk's 1-bit Inter faces; the faces a build does not
// pick are dropped by the linker. The scaled faces are CrossPoint's Ubuntu ones:
// CrossInk has no 2-bit Inter faces at the scaled sizes.
#include <builtinFonts/ubuntu_10_bold_2bit.h>
#include <builtinFonts/ubuntu_10_regular_2bit.h>
#include <builtinFonts/ubuntu_12_bold_2bit.h>
#include <builtinFonts/ubuntu_12_regular_2bit.h>
#include <builtinFonts/ubuntu_15_bold_2bit.h>
#include <builtinFonts/ubuntu_15_regular_2bit.h>
#include <builtinFonts/ubuntu_18_bold_2bit.h>
#include <builtinFonts/ubuntu_18_regular_2bit.h>
#include <builtinFonts/ubuntu_8_regular_2bit.h>
#ifdef SIMULATOR
// The simulator's board profiles carry no UI scale.
constexpr bool kScaledUi = false;
constexpr bool kNativeUiFaces = false;
#else
constexpr bool kScaledUi = BoardConfig::DEFAULT_DEVICE.uiScale != 1.0f;
constexpr bool kNativeUiFaces = BoardConfig::DEFAULT_DEVICE.uiScale == 1.5f;
#endif

EpdFont smallFont(kNativeUiFaces ? &ubuntu_12_regular_2bit : kScaledUi ? &ubuntu_8_regular_2bit : &inter_8_regular);
EpdFontFamily smallFontFamily(&smallFont);

const EpdFont uiSymbols10Font(&ui_symbols_10);

EpdFont ui10RegularFont(kNativeUiFaces ? &ubuntu_15_regular_2bit
                        : kScaledUi    ? &ubuntu_10_regular_2bit
                                       : &inter_10_regular);
EpdFont ui10BoldFont(kNativeUiFaces ? &ubuntu_15_bold_2bit : kScaledUi ? &ubuntu_10_bold_2bit : &inter_10_bold);
EpdFontFamily ui10FontFamily(&ui10RegularFont, &ui10BoldFont, nullptr, nullptr, &uiSymbols10Font);

EpdFont ui12RegularFont(kNativeUiFaces ? &ubuntu_18_regular_2bit
                        : kScaledUi    ? &ubuntu_12_regular_2bit
                                       : &inter_12_regular);
EpdFont ui12BoldFont(kNativeUiFaces ? &ubuntu_18_bold_2bit : kScaledUi ? &ubuntu_12_bold_2bit : &inter_12_bold);
EpdFontFamily ui12FontFamily(&ui12RegularFont, &ui12BoldFont, nullptr, nullptr, &uiSymbols10Font);

const char* resetReasonName(const esp_reset_reason_t reason) {
  switch (reason) {
    case ESP_RST_POWERON:
      return "POWERON";
    case ESP_RST_EXT:
      return "EXT";
    case ESP_RST_SW:
      return "SW";
    case ESP_RST_PANIC:
      return "PANIC";
    case ESP_RST_INT_WDT:
      return "INT_WDT";
    case ESP_RST_TASK_WDT:
      return "TASK_WDT";
    case ESP_RST_WDT:
      return "WDT";
    case ESP_RST_DEEPSLEEP:
      return "DEEPSLEEP";
    case ESP_RST_BROWNOUT:
      return "BROWNOUT";
    case ESP_RST_SDIO:
      return "SDIO";
    case ESP_RST_USB:
      return "USB";
    case ESP_RST_JTAG:
      return "JTAG";
    case ESP_RST_EFUSE:
      return "EFUSE";
    case ESP_RST_PWR_GLITCH:
      return "PWR_GLITCH";
    case ESP_RST_CPU_LOCKUP:
      return "CPU_LOCKUP";
    case ESP_RST_UNKNOWN:
    default:
      return "UNKNOWN";
  }
}

const char* wakeupCauseName(const esp_sleep_wakeup_cause_t cause) {
  switch (cause) {
    case ESP_SLEEP_WAKEUP_UNDEFINED:
      return "UNDEFINED";
    case ESP_SLEEP_WAKEUP_ALL:
      return "ALL";
    case ESP_SLEEP_WAKEUP_EXT0:
      return "EXT0";
    case ESP_SLEEP_WAKEUP_EXT1:
      return "EXT1";
    case ESP_SLEEP_WAKEUP_TIMER:
      return "TIMER";
    case ESP_SLEEP_WAKEUP_TOUCHPAD:
      return "TOUCHPAD";
    case ESP_SLEEP_WAKEUP_ULP:
      return "ULP";
    case ESP_SLEEP_WAKEUP_GPIO:
      return "GPIO";
    case ESP_SLEEP_WAKEUP_UART:
      return "UART";
    case ESP_SLEEP_WAKEUP_WIFI:
      return "WIFI";
    case ESP_SLEEP_WAKEUP_COCPU:
      return "COCPU";
    case ESP_SLEEP_WAKEUP_COCPU_TRAP_TRIG:
      return "COCPU_TRAP";
    case ESP_SLEEP_WAKEUP_BT:
      return "BT";
    default:
      return "UNKNOWN";
  }
}

const char* wakeupRouteName(const HalGPIO::WakeupReason reason) {
  switch (reason) {
    case HalGPIO::WakeupReason::PowerButton:
      return "PowerButton";
    case HalGPIO::WakeupReason::AfterFlash:
      return "AfterFlash";
    case HalGPIO::WakeupReason::AfterUSBPower:
      return "AfterUSBPower";
    case HalGPIO::WakeupReason::Other:
    default:
      return "Other";
  }
}

void logMemoryStats(const char* phase) {
#if defined(BOARD_HAS_PSRAM)
  LOG_INF("MEM", "%s: heap free=%u total=%u min=%u maxAlloc=%u psram free=%u total=%u min=%u maxAlloc=%u", phase,
          ESP.getFreeHeap(), ESP.getHeapSize(), ESP.getMinFreeHeap(), ESP.getMaxAllocHeap(), ESP.getFreePsram(),
          ESP.getPsramSize(), ESP.getMinFreePsram(), ESP.getMaxAllocPsram());
#else
  LOG_INF("MEM", "%s: heap free=%u total=%u min=%u maxAlloc=%u", phase, ESP.getFreeHeap(), ESP.getHeapSize(),
          ESP.getMinFreeHeap(), ESP.getMaxAllocHeap());
#endif
}

// Retain only a successfully reconciled Library across real deep-sleep wakes.
// Consume the pair on every boot, including resets that preserve RTC memory.
RTC_NOINIT_ATTR library::ScanSleepToken libraryScanSleepToken;

// Definitions for SilentRestart.h. RTC_NOINIT survives ESP.restart() but not power loss.
RTC_NOINIT_ATTR uint32_t silentRebootMagic;
RTC_NOINIT_ATTR uint32_t silentRebootTarget;
RTC_NOINIT_ATTR uint32_t silentRebootPayload;
RTC_NOINIT_ATTR uint32_t silentReaderPageBuildMagic;
RTC_NOINIT_ATTR uint32_t silentReaderPageBuildBookHash;
RTC_NOINIT_ATTR uint32_t silentReaderPageBuildPackedTarget;
RTC_NOINIT_ATTR uint32_t silentReaderPageBuildFlags;
RTC_NOINIT_ATTR UsbSleepWakeToken usbSleepWakeToken;
RTC_NOINIT_ATTR ChargePreparationRestartToken chargePreparationRestartToken;
#if FREEINK_DEVICE_PICCO
static SlideSwitchToggle piccoSlideSwitch;
#endif
constexpr uint32_t SILENT_REBOOT_MAGIC = 0xC1EAB007;
constexpr uint32_t SILENT_REBOOT_TARGET_HOME = 0;
constexpr uint32_t SILENT_REBOOT_TARGET_READER = 1;
// Common restart flags share the target word so destination payloads stay intact.
constexpr uint32_t SILENT_REBOOT_FRONTLIGHT_VALID = 1U << 31;
constexpr uint32_t SILENT_REBOOT_FRONTLIGHT_ON = 1U << 30;
constexpr uint32_t SILENT_REBOOT_READER_CLEAN_IMAGE_BASE = 1U << 0;
constexpr uint32_t SILENT_READER_PAGE_BUILD_MAGIC = 0xC1EAB017;
constexpr uint32_t SILENT_READER_PAGE_BUILD_AUTO_TURN = 1U << 0;
constexpr uint32_t NETWORK_RENDER_TASK_STACK_BYTES = 8192;
// The ESP32-S31 (Metalio E-Ink 4 Plus) builds scalable fonts too and has the
// same PSRAM-class memory as an S3, so it takes the S3's render stack sizes
// (see ActivityManager::ReaderRenderStackBytes).
#if FREEINK_DEVICE_METALIO_EINK4_PLUS
constexpr bool kLargeRenderStacks = true;
#else
constexpr bool kLargeRenderStacks = FREEINK_MCU_S3;
#endif

// How the device is coming back to life, resolved once at boot. Both resume
// flows suppress the splash and leave the panel holding its pre-boot frame; a
// plain boot shows the splash. See setup() for the resolution.
using BootResume = SleepWakePolicy::Resume;

// Latched true once enterDeepSleep() commits to sleeping, before it tears down
// the current activity. WiFi activities call silentRestart() in onExit() to
// clear heap fragmentation on the way out, but deep sleep is a full chip reset
// on wake and already clears the heap, so rebooting here would just power the
// device back up against the user's sleep gesture. Cleared only if a failed
// storage shutdown cancels sleep before peripheral power is cut.
static bool deepSleepInProgress = false;

static void clearSilentRestartReaderPageBuild();
static std::atomic<bool> storageTransitionAborted{false};

static void queueStorageSaveAlert() {
  LOG_ERR("MAIN", "SD save failed; automatic storage transition cancelled");
  snprintf(APP_STATE.pendingAlertTitle, sizeof(APP_STATE.pendingAlertTitle), "%s", tr(STR_SD_CARD));
  snprintf(APP_STATE.pendingAlertBody, sizeof(APP_STATE.pendingAlertBody), "%s\n%s", tr(STR_ERROR_GENERAL_FAILURE),
           tr(STR_CHECK_SERIAL_OUTPUT));
  APP_STATE.pendingAlertGoHomeOnBack.store(false, std::memory_order_relaxed);
  APP_STATE.hasPendingAlert.store(true, std::memory_order_release);
  storageTransitionAborted.store(true, std::memory_order_relaxed);
}

static bool syncStorageBeforeTransition() {
#ifdef SIMULATOR
  // The simulator uses its own POSIX HAL, without the SDK volume API. Keep a
  // fault-injection seam to exercise transition cancellation on the real UI.
  const char* failure = std::getenv("CROSSINK_FAIL_STORAGE_SYNC");
  return !failure || strcmp(failure, "1") != 0;
#else
  return !Storage.ready() || Storage.syncFilesystem();
#endif
}

static bool stopStorageForSleep() {
#ifdef SIMULATOR
  if (!syncStorageBeforeTransition()) return false;
  Storage.shutdown();
  return true;
#else
  return Storage.shutdown();
#endif
}

static bool restartWithSilentToken(const uint32_t target, const uint32_t payload, const bool restoreUsbSerial = false) {
  if (deepSleepInProgress) return false;
  std::optional<RenderLock> lock;
  if (!RenderLock::heldByCurrentTask()) lock.emplace();
  if (target == static_cast<uint32_t>(NetworkBootTarget::KOREADER_SYNC)) renderer.clearScreen();
  GUI.drawPopup(renderer, tr(STR_LOADING));
  delay(50);
  // The last popup can read SD fonts. Flush after it, while rendering is
  // quiescent; a successfully detached USB volume must never be reopened here.
  if (!syncStorageBeforeTransition()) {
    silentRebootMagic = 0;
    silentRebootTarget = 0;
    silentRebootPayload = 0;
    clearSilentRestartReaderPageBuild();
    queueStorageSaveAlert();
    return false;
  }
#ifdef SIMULATOR
  if (isNetworkBootTargetValue(target) && simulatorInterceptNetworkRestart(target, payload)) return true;
#endif
  silentRebootTarget = target | SILENT_REBOOT_FRONTLIGHT_VALID;
  if (Frontlight.isOn()) silentRebootTarget |= SILENT_REBOOT_FRONTLIGHT_ON;
  silentRebootPayload = payload;
  silentRebootMagic = SILENT_REBOOT_MAGIC;
#ifdef SIMULATOR
  SimulatorLifecycle::setSilentRebootToken(silentRebootMagic, silentRebootTarget, silentRebootPayload);
#endif
  if (restoreUsbSerial) handoffUsbOtgToSerialJtag();
  ESP.restart();
  return true;
}

static uint32_t silentRestartBookHash(const std::string& bookPath) {
  return uzlib_crc32(bookPath.data(), static_cast<unsigned int>(bookPath.size()), 0);
}

static void clearSilentRestartReaderPageBuild() {
  silentReaderPageBuildMagic = 0;
  silentReaderPageBuildBookHash = 0;
  silentReaderPageBuildPackedTarget = 0;
  silentReaderPageBuildFlags = 0;
}

static bool silentRestartToHome(const uint32_t payload, const char* const description,
                                const bool restoreUsbSerial = false) {
  if (deepSleepInProgress) return false;
  clearSilentRestartReaderPageBuild();
  LOG_DBG("MAIN", "Silent restart (%s)", description);
  return restartWithSilentToken(SILENT_REBOOT_TARGET_HOME, payload, restoreUsbSerial);
}

bool silentRestart() { return silentRestartToHome(0, "target=home"); }

bool restartToHomeAfterStorageHandoff() { return silentRestartToHome(0, "target=home after storage handoff", true); }

void armSilentRestartReaderPageBuild(const std::string& bookPath, const uint16_t spineIndex, const uint16_t targetPage,
                                     const bool autoPageTurnActive) {
  silentReaderPageBuildBookHash = silentRestartBookHash(bookPath);
  silentReaderPageBuildPackedTarget = (static_cast<uint32_t>(spineIndex) << 16) | targetPage;
  silentReaderPageBuildFlags = autoPageTurnActive ? SILENT_READER_PAGE_BUILD_AUTO_TURN : 0;
  silentReaderPageBuildMagic = SILENT_READER_PAGE_BUILD_MAGIC;
}

bool consumeSilentRestartReaderPageBuild(const std::string& bookPath, uint16_t& spineIndex, uint16_t& targetPage,
                                         bool& autoPageTurnActive) {
  const bool matches = silentReaderPageBuildMagic == SILENT_READER_PAGE_BUILD_MAGIC &&
                       silentReaderPageBuildBookHash == silentRestartBookHash(bookPath);
  const uint32_t packedTarget = silentReaderPageBuildPackedTarget;
  const uint32_t flags = silentReaderPageBuildFlags;
  clearSilentRestartReaderPageBuild();
  if (!matches) {
    autoPageTurnActive = false;
    return false;
  }

  spineIndex = static_cast<uint16_t>(packedTarget >> 16);
  targetPage = static_cast<uint16_t>(packedTarget & 0xFFFFU);
  autoPageTurnActive = (flags & SILENT_READER_PAGE_BUILD_AUTO_TURN) != 0;
  return true;
}

bool silentRestartToReader(const bool cleanImageBaseOnEntry) {
  LOG_DBG("MAIN", "Silent restart (target=reader cleanImageBase=%d)", cleanImageBaseOnEntry ? 1 : 0);
  return restartWithSilentToken(SILENT_REBOOT_TARGET_READER,
                                cleanImageBaseOnEntry ? SILENT_REBOOT_READER_CLEAN_IMAGE_BASE : 0);
}

bool silentRestartToNetwork(const NetworkBootTarget target, const uint32_t payload) {
  if (deepSleepInProgress) return false;
  clearSilentRestartReaderPageBuild();
  LOG_DBG("MAIN", "Silent restart (target=network/%lu payload=%lu)", static_cast<unsigned long>(target),
          static_cast<unsigned long>(payload));
  return restartWithSilentToken(static_cast<uint32_t>(target), payload);
}

bool silentRestartToManageFonts() { return silentRestartToNetwork(NetworkBootTarget::MANAGE_FONTS); }

static uint32_t encodeKOReaderSyncOrientation(const uint8_t orientation) {
  return orientation < CrossPointSettings::ORIENTATION_COUNT ? static_cast<uint32_t>(orientation) + 1 : 0;
}

static uint8_t decodeKOReaderSyncOrientation(const uint32_t payload) {
  return payload > 0 && payload <= CrossPointSettings::ORIENTATION_COUNT ? static_cast<uint8_t>(payload - 1)
                                                                         : CrossPointSettings::ORIENTATION_COUNT;
}

bool isGlobalPowerButtonAction(const CrossPointSettings::SHORT_PWRBTN action) {
  return isPowerButtonActionAvailableOutsideReader(action);
}

bool startGlobalSyncProgress(const bool networkBootReady, const uint8_t readerOrientation) {
  if (activityManager.hasActivityNamed(KOReaderSyncActivity::NAME)) {
    LOG_DBG("MAIN", "Ignoring KOReader sync shortcut while sync is already active");
    return true;
  }

  if (!KOREADER_STORE.hasCredentials()) {
    if (networkBootReady) return false;
    activityManager.pushActivity(std::make_unique<KOReaderSettingsActivity>(renderer, mappedInputManager));
    return true;
  }

  std::string epubPath = APP_STATE.openEpubPath;
  if (epubPath.empty() || !FsHelpers::hasEpubExtension(epubPath) || !Storage.exists(epubPath.c_str())) {
    if (networkBootReady) return false;
    LOG_DBG("MAIN", "No syncable EPUB open, opening KOReader settings instead");
    activityManager.pushActivity(std::make_unique<KOReaderSettingsActivity>(renderer, mappedInputManager));
    return true;
  }

  if (!networkBootReady) {
    return silentRestartToNetwork(NetworkBootTarget::KOREADER_SYNC, encodeKOReaderSyncOrientation(readerOrientation));
  }

  const DocumentMatchMethod matchMethod = KOREADER_STORE.getMatchMethod();
  auto syncActivity = makeUniqueNoThrow<KOReaderSyncActivity>(renderer, mappedInputManager, std::move(epubPath),
                                                              matchMethod, readerOrientation);
  if (!syncActivity) {
    LOG_ERR("MAIN", "OOM: KOReader sync activity (free=%u maxAlloc=%u)", ESP.getFreeHeap(), ESP.getMaxAllocHeap());
    return false;
  }
  activityManager.replaceActivity(std::move(syncActivity));
  return true;
}

CrossPointSettings::SHORT_PWRBTN getPowerButtonAction() {
  static bool longPowerButtonHandled = false;

  if (mappedInputManager.wasReleased(MappedInputManager::Button::Power)) {
    if (longPowerButtonHandled) {
      longPowerButtonHandled = false;
      return CrossPointSettings::SHORT_PWRBTN::IGNORE;
    }

    return mappedInputManager.getHeldTime() < SETTINGS.getPowerButtonLongPressDuration()
               ? static_cast<CrossPointSettings::SHORT_PWRBTN>(SETTINGS.shortPwrBtn)
               : static_cast<CrossPointSettings::SHORT_PWRBTN>(SETTINGS.longPwrBtn);
  }

  if (longPowerButtonHandled || !mappedInputManager.isPressed(MappedInputManager::Button::Power) ||
      mappedInputManager.getHeldTime() < SETTINGS.getPowerButtonLongPressDuration()) {
    return CrossPointSettings::SHORT_PWRBTN::IGNORE;
  }

  const auto action = static_cast<CrossPointSettings::SHORT_PWRBTN>(SETTINGS.longPwrBtn);
  if (!isGlobalPowerButtonAction(action)) {
    return CrossPointSettings::SHORT_PWRBTN::IGNORE;
  }

  longPowerButtonHandled = true;
  return action;
}

void notifyQuickLockChanged() {
  const bool locked = buttonShortcutController.isQuickLocked();
  x4ProHomeKeyTapPending = false;
  mappedInputManager.clearInjectedReleases();
  LOG_DBG("MAIN", "Quick Lock %s", locked ? "enabled" : "disabled");
  if (locked) {
    APP_STATE.quickLockRestoreFrontlight = Frontlight.isOn();
    Frontlight.setOn(false);
    activityManager.notifyInputLockChanged(true);
    int top = 0;
    int right = 0;
    int bottom = 0;
    int left = 0;
    renderer.getOrientedViewableTRBL(&top, &right, &bottom, &left);
    const int x = std::max(left, renderer.getScreenWidth() - right - QuickLockBadgeBackdrop::SIZE);
    const int y = std::max(top, renderer.getScreenHeight() - bottom - QuickLockBadgeBackdrop::SIZE);
    // ActivityManager applies Night Mode at the display boundary, so direct
    // framebuffer writes retain the normal palette.
    constexpr bool background = false;
    constexpr bool foreground = true;
    RenderLock lock;
    quickLockBadgeBackdrop.save(renderer, x, y);
    renderer.fillRect(x, y, QuickLockBadgeBackdrop::SIZE, QuickLockBadgeBackdrop::SIZE, background);
    freeink::ui::GfxRendererTarget target(renderer);
    target.bitmap(freeink::ui::Rect{x + (QuickLockBadgeBackdrop::SIZE - icon_tabler_lock_28.w) / 2,
                                    y + (QuickLockBadgeBackdrop::SIZE - icon_tabler_lock_28.h) / 2,
                                    icon_tabler_lock_28.w, icon_tabler_lock_28.h},
                  freeink::ui::bitmapFromIcon(icon_tabler_lock_28), freeink::ui::BitmapMode::Center,
                  freeink::ui::Paint::solid(foreground ? freeink::ui::Color::Black : freeink::ui::Color::White));
    renderer.displayBuffer(HalDisplay::FAST_REFRESH);
  } else {
    bool restoredBadgeBackdrop = false;
    {
      RenderLock lock;
      restoredBadgeBackdrop = quickLockBadgeBackdrop.restore(renderer);
      if (restoredBadgeBackdrop) renderer.displayBuffer(HalDisplay::FAST_REFRESH);
    }
    if (APP_STATE.quickLockRestoreFrontlight) {
      Frontlight.setOn(true);
      APP_STATE.quickLockRestoreFrontlight = false;
    }
    if (!restoredBadgeBackdrop) (void)activityManager.requestUpdateAndWait();
    activityManager.notifyInputLockChanged(false);
  }
}

bool handleGlobalPowerButtonAction(const CrossPointSettings::SHORT_PWRBTN action,
                                   const QuickLockTrigger quickLockTrigger) {
  switch (action) {
    case CrossPointSettings::SHORT_PWRBTN::SLEEP:
    case CrossPointSettings::SHORT_PWRBTN::SLEEP_ONLY:
      enterDeepSleep();
      return true;
    case CrossPointSettings::SHORT_PWRBTN::WAKE_ONLY:
      return true;
    case CrossPointSettings::SHORT_PWRBTN::QUICK_LOCK:
      if (quickLockTrigger == QuickLockTrigger::None) {
        LOG_ERR("MAIN", "Quick Lock requested without an input trigger");
        return false;
      }
      buttonShortcutController.toggleQuickLock(mappedInputManager.buttonSampleTime(), quickLockTrigger,
                                               quickLockTrigger == QuickLockTrigger::LongPower);
      notifyQuickLockChanged();
      return true;
    case CrossPointSettings::SHORT_PWRBTN::FORCE_REFRESH: {
      // Reader redraws must replace overlays before the panel refreshes.
      if (activityManager.requestManualReaderRefresh()) {
        return true;
      }
      RenderLock lock;
      renderer.displayBuffer(manualScreenRefreshMode());
      return true;
    }
    case CrossPointSettings::SHORT_PWRBTN::SCREENSHOT: {
      if (activityManager.canSnapshotForSleepOverlay()) {
        return false;
      }
      RenderLock lock;
      ScreenshotUtil::takeScreenshot(renderer);
      return true;
    }
    case CrossPointSettings::SHORT_PWRBTN::SYNC_PROGRESS:
      if (activityManager.canSnapshotForSleepOverlay()) {
        return false;
      }
      return startGlobalSyncProgress();
    case CrossPointSettings::SHORT_PWRBTN::FILE_TRANSFER:
      if (activityManager.canSnapshotForSleepOverlay()) {
        return false;
      }
      activityManager.goToFileTransfer();
      return true;
    case CrossPointSettings::SHORT_PWRBTN::CALIBRE_WIRELESS:
      if (activityManager.canSnapshotForSleepOverlay()) {
        return false;
      }
      activityManager.goToCalibreWireless();
      return true;
    case CrossPointSettings::SHORT_PWRBTN::JOIN_NETWORK:
      if (activityManager.canSnapshotForSleepOverlay()) {
        return false;
      }
      activityManager.goToJoinNetworkFileTransfer();
      return true;
    case CrossPointSettings::SHORT_PWRBTN::CREATE_HOTSPOT:
      if (activityManager.canSnapshotForSleepOverlay()) {
        return false;
      }
      activityManager.goToHotspotFileTransfer();
      return true;
    case CrossPointSettings::SHORT_PWRBTN::LIBRARY:
      activityManager.goToLibrary();
      return true;
#if INKMUX_DEVICE
    case CrossPointSettings::SHORT_PWRBTN::ASK_MINIMUX:
      // The reader opens its own picker (it needs the page). Home opens its menu; anywhere else goes Home first.
      if (activityManager.isReaderActivity()) return false;
      if (activityManager.handleShortcutAction(action)) return true;
      AskMini::openOnNextHome = true;
      activityManager.goHome();
      return true;
#endif
    case CrossPointSettings::SHORT_PWRBTN::TOGGLE_FRONTLIGHT: {
      if (!Frontlight.present()) return false;
      const bool lightOn = !Frontlight.isOn();
      Frontlight.setOn(lightOn);
      SETTINGS.frontlightOn = lightOn ? 1 : 0;
      activityManager.persistGlobalSettings();
      LOG_INF("LIGHT", "Frontlight toggled %s by shortcut", lightOn ? "on" : "off");
      return true;
    }
    case CrossPointSettings::SHORT_PWRBTN::TOGGLE_PAGE_TURN_GESTURES:
      if (!gpio.hasTouch()) return false;
      SETTINGS.disablePageTurnGestures = !SETTINGS.disablePageTurnGestures;
      activityManager.persistGlobalSettings();
      activityManager.requestUpdate();
      return true;
    case CrossPointSettings::SHORT_PWRBTN::TOGGLE_TOUCHSCREEN:
      if (!gpio.hasTouch()) return false;
      SETTINGS.disableReaderTouchscreen = SETTINGS.disableReaderTouchscreen ? 0 : 1;
      activityManager.persistGlobalSettings();
      LOG_INF("TOUCH", "Touchscreen %s by shortcut", SETTINGS.disableReaderTouchscreen ? "disabled" : "enabled");
      BookActions::showTouchscreenToast(renderer, activityManager.isReaderActivity(),
                                        BookActions::TouchscreenToggleSource::Button);
      activityManager.requestUpdate();
      return true;
    default:
      return false;
  }
  return false;
}

bool dispatchShortcutAction(const CrossPointSettings::SHORT_PWRBTN action) {
  if (action == CrossPointSettings::SHORT_PWRBTN::READING_STATS && !SETTINGS.shouldTrackReadingStats()) return false;
  // An EPUB reader may have a per-book orientation that is restored during
  // teardown. Let it hand off Sync Progress before the global restart drops
  // that transient setting.
  if (action == CrossPointSettings::SHORT_PWRBTN::SYNC_PROGRESS && activityManager.handleShortcutAction(action)) {
    return true;
  }
  return handleGlobalPowerButtonAction(action) || activityManager.handleShortcutAction(action);
}

ButtonShortcutController::ChordAction configuredChordAction() {
  const auto rawAction = SETTINGS.powerChordAction;
  if (rawAction >= CrossPointSettings::POWER_CHORD_ACTION_COUNT) {
    return ButtonShortcutController::ChordAction::Disabled;
  }
  return static_cast<ButtonShortcutController::ChordAction>(rawAction);
}

ButtonShortcutController::ChordAction configuredSideButtonChordAction() {
  const auto rawAction = SETTINGS.sideButtonChordAction;
  if (rawAction >= CrossPointSettings::POWER_CHORD_ACTION_COUNT) {
    return ButtonShortcutController::ChordAction::Disabled;
  }
  return static_cast<ButtonShortcutController::ChordAction>(rawAction);
}

CrossPointSettings::SHORT_PWRBTN chordPowerAction(const ButtonShortcutController::ChordAction action) {
  using Chord = ButtonShortcutController::ChordAction;
  using Power = CrossPointSettings::SHORT_PWRBTN;
  switch (action) {
    case Chord::Sleep:
      return Power::SLEEP;
    case Chord::PageTurn:
      return Power::PAGE_TURN;
    case Chord::PreviousPage:
      return Power::PREVIOUS_PAGE;
    case Chord::ToggleBookmark:
      return Power::TOGGLE_BOOKMARK;
    case Chord::ReadingStats:
      return Power::READING_STATS;
    case Chord::MarkFinished:
      return Power::MARK_FINISHED;
    case Chord::ForceRefresh:
      return Power::FORCE_REFRESH;
    case Chord::ToggleFont:
      return Power::TOGGLE_FONT;
    case Chord::ToggleGuideDots:
      return Power::TOGGLE_GUIDE_DOTS;
    case Chord::ToggleFocusReading:
      return Power::TOGGLE_FOCUS_READING;
    case Chord::CyclePageTurn:
      return Power::CYCLE_PAGE_TURN;
    case Chord::SyncProgress:
      return Power::SYNC_PROGRESS;
    case Chord::NearbyPositionSync:
      return Power::NEARBY_POSITION_SYNC;
    case Chord::Library:
      return Power::LIBRARY;
    case Chord::HomeReader:
      return Power::HOME_READER;
    case Chord::BackHome:
      return Power::BACK_HOME;
    case Chord::SelectChapter:
      return Power::SELECT_CHAPTER;
    case Chord::RotateFlip:
      return Power::ROTATE_FLIP;
    case Chord::FileTransfer:
      return Power::FILE_TRANSFER;
    case Chord::CalibreWireless:
      return Power::CALIBRE_WIRELESS;
    case Chord::JoinNetwork:
      return Power::JOIN_NETWORK;
    case Chord::CreateHotspot:
      return Power::CREATE_HOTSPOT;
    case Chord::ToggleDarkMode:
      return Power::TOGGLE_DARK_MODE;
    case Chord::Footnotes:
      return Power::FOOTNOTES;
    case Chord::FileBrowser:
      return Power::FILE_BROWSER;
    case Chord::CreateClipping:
      return Power::CREATE_CLIPPING;
    case Chord::LookupWord:
      return Power::LOOKUP_WORD;
    case Chord::ToggleHomeButton:
      return Power::TOGGLE_HOME_BUTTON_IN_READER;
    case Chord::QuickActions:
      return Power::QUICK_ACTIONS;
    case Chord::ToggleFrontlight:
      return Power::TOGGLE_FRONTLIGHT;
    case Chord::TogglePageTurnGestures:
      return Power::TOGGLE_PAGE_TURN_GESTURES;
    case Chord::AskMiniMux:
      return Power::ASK_MINIMUX;
    case Chord::ToggleTouchscreen:
      return Power::TOGGLE_TOUCHSCREEN;
    default:
      return Power::IGNORE;
  }
}

bool dispatchButtonShortcut(const ButtonShortcutController::Result& result) {
  switch (result.event) {
    case ButtonShortcutController::Event::None:
      return false;
    case ButtonShortcutController::Event::QuickLockChanged:
      notifyQuickLockChanged();
      return true;
    case ButtonShortcutController::Event::Screenshot: {
      RenderLock lock;
      ScreenshotUtil::takeScreenshot(renderer);
      return true;
    }
    case ButtonShortcutController::Event::PageTurn:
      mappedInputManager.injectRelease(MappedInputManager::Button::Right);
      break;
    case ButtonShortcutController::Event::ConfiguredAction:
      return dispatchShortcutAction(chordPowerAction(result.action));
    case ButtonShortcutController::Event::TouchscreenEscapeHatch:
      if (activityManager.openReaderSettingsForTouchscreenEscapeHatch()) return true;
      return deviceUsesGlobalTouchscreenLock() && SETTINGS.disableReaderTouchscreen &&
             dispatchShortcutAction(CrossPointSettings::SHORT_PWRBTN::TOGGLE_TOUCHSCREEN);
  }

  activityManager.loop();
  mappedInputManager.clearInjectedReleases();
  return true;
}

namespace {
constexpr uint8_t TILT_SLEEP_MAX_ATTEMPTS = 3;
constexpr uint16_t TILT_SLEEP_RETRY_DELAY_MS = 10;

void putTiltSensorToSleepForDeepSleep() {
  if (!halTiltSensor.isAvailable()) {
    return;
  }

  for (uint8_t attempt = 0; attempt < TILT_SLEEP_MAX_ATTEMPTS; ++attempt) {
    if (halTiltSensor.deepSleep()) {
      return;
    }
    delay(TILT_SLEEP_RETRY_DELAY_MS);
  }
  LOG_ERR("MAIN", "Tilt sensor did not confirm sleep before deep sleep");
}

bool executeX4ProHomeButtonAction(const uint8_t action,
                                  const QuickLockTrigger quickLockTrigger = QuickLockTrigger::None) {
  switch (action) {
    case CrossPointSettings::HOME_BUTTON_BACK_HOME:
      return activityManager.handleHomeButtonBackOrHome();
    case CrossPointSettings::HOME_BUTTON_TOGGLE_FRONTLIGHT: {
      const bool lightOn = !Frontlight.isOn();
      Frontlight.setOn(lightOn);
      SETTINGS.frontlightOn = lightOn ? 1 : 0;
      activityManager.persistGlobalSettings();
      LOG_INF("LIGHT", "Frontlight toggled %s by Home key", lightOn ? "on" : "off");
      return true;
    }
    case CrossPointSettings::HOME_BUTTON_READER_MENU:
      return activityManager.openReaderMenuFromShortcut();
    default:
      break;
  }

  if (action >= CrossPointSettings::SHORT_PWRBTN_COUNT) {
    return false;
  }

  const auto powerAction = static_cast<CrossPointSettings::SHORT_PWRBTN>(action);
  if (powerAction == CrossPointSettings::SHORT_PWRBTN::SYNC_PROGRESS) {
    dispatchShortcutAction(powerAction);
    return true;
  }
  if (handleGlobalPowerButtonAction(powerAction, quickLockTrigger)) {
    return true;
  }
  activityManager.handleShortcutAction(powerAction);
  return true;
}

#if FREEINK_DEVICE_LILYGO && !defined(SIMULATOR)
// The T5's capacitive Home key sits in the lower bezel where the reader is held.
// The GT911 reports it as a status bit and InputManager turns ANY press/release
// edge into a tap, so a thumb resting near the pad can flicker the bit into two
// "taps" inside the 300 ms double-tap window -- which by default toggles the
// frontlight (seen as the light switching itself). A fingertip tap holds the pad
// for well over this; shorter press/release pairs are treated as noise.
constexpr unsigned long T5_HOME_KEY_MIN_TAP_MS = 50;
// The pad shares the GT911 with the screen. A finger working near the bottom of
// the screen, or a palm on the bezel while touching it, can set the key bit too:
// a Home press that starts during, or just after, a screen contact is not a
// deliberate Home tap.
constexpr unsigned long T5_HOME_KEY_SCREEN_TOUCH_GUARD_MS = 300;
unsigned long t5HomeKeyPressedAt = 0;
unsigned long t5LastScreenContactAt = 0;
bool t5HomeKeyPressDuringScreenTouch = false;
bool t5HomeKeyTapIsBlip = false;

// Once per loop, after the input update and before any Home-key handler (those
// read the tap several times per loop).
void trackT5HomeKeyPress() {
  const unsigned long now = millis();
  float nx = 0.0f, ny = 0.0f;
  if (gpio.isTouchHeldAt(nx, ny) || gpio.wasTouchDown(nx, ny) || gpio.wasTouchReleased()) {
    t5LastScreenContactAt = now;
  }
  if (gpio.wasHomeKeyPressed()) {
    t5HomeKeyPressedAt = now;
    t5HomeKeyPressDuringScreenTouch =
        t5LastScreenContactAt != 0 && now - t5LastScreenContactAt <= T5_HOME_KEY_SCREEN_TOUCH_GUARD_MS;
  }
  if (!gpio.wasHomeKeyTapped()) {
    t5HomeKeyTapIsBlip = false;
    return;
  }
  const unsigned long heldMs = now - t5HomeKeyPressedAt;
  t5HomeKeyTapIsBlip = heldMs < T5_HOME_KEY_MIN_TAP_MS || t5HomeKeyPressDuringScreenTouch;
  if (heldMs < T5_HOME_KEY_MIN_TAP_MS) {
    LOG_DBG("HOME", "Ignored a %lu ms Home-key blip", heldMs);
  } else if (t5HomeKeyPressDuringScreenTouch) {
    LOG_INF("HOME", "Ignored a Home-key tap that started during a screen touch");
  }
}
#endif

// Developer aid behind CMD:OPEN:<screen>, for capturing every layout over USB.
// Allowlist only: each entry opens a view or picker and never changes or
// deletes anything (no DELETE_*, TOGGLE_*, SYNC, ROTATE, or network screens).
bool openScreenForDev(const char* name) {
  if (strcmp(name, "home") == 0) {
    activityManager.goHome();
    return true;
  }
  if (strcmp(name, "library") == 0) {
    activityManager.goToLibrary();
    return true;
  }
  if (strcmp(name, "files") == 0) {
    activityManager.goToFileBrowser();
    return true;
  }
  if (strcmp(name, "settings") == 0) {
    activityManager.goToSettings();
    return true;
  }
  if (strcmp(name, "plugins") == 0) return activityManager.goToPlugins();
#if INKMUX_BUGOUT
  // Bugout Ink: "bugout" (menu), "bugoutnumbers", "bugoutcheck" (lays out every card and logs "BUGOUT CHECK"),
  // "bugoutcard<n>" (the n-th card of the list, in the saved card language), "bugoutcard<n>en" / "...es",
  // and "@<s>" after any of those to open on the card's screen s (0 = the first step).
  if (strcmp(name, "bugout") == 0) {
    activityManager.goToBugout(static_cast<uint8_t>(BugoutActivity::Start::Menu));
    return true;
  }
  // "bugoutnumbers:<n>" shows the n-th country of emergency.json and "bugoutsearch:<words>" searches, for this
  // visit only.
  if (strcmp(name, "bugoutnumbers") == 0 || strncmp(name, "bugoutnumbers:", 14) == 0) {
    BugoutActivity::setTestText(name[13] == ':' ? name + 14 : "");
    activityManager.goToBugout(static_cast<uint8_t>(BugoutActivity::Start::Numbers));
    return true;
  }
  if (strncmp(name, "bugoutsearch:", 13) == 0) {
    BugoutActivity::setTestText(name + 13);
    activityManager.goToBugout(static_cast<uint8_t>(BugoutActivity::Start::Search));
    return true;
  }
  if (strcmp(name, "bugoutcheck") == 0) {
    activityManager.goToBugout(static_cast<uint8_t>(BugoutActivity::Start::SelfCheck));
    return true;
  }
  if (strncmp(name, "bugoutcard", 10) == 0 && name[10] >= '0' && name[10] <= '9') {
    char* end = nullptr;
    const long index = strtol(name + 10, &end, 10);
    auto start = BugoutActivity::Start::Card;
    if (strncmp(end, "en", 2) == 0)
      start = BugoutActivity::Start::CardEn, end += 2;
    else if (strncmp(end, "es", 2) == 0)
      start = BugoutActivity::Start::CardEs, end += 2;
    long screen = 0;
    if (*end == '@') screen = strtol(end + 1, &end, 10);
    if (*end != '\0') return false;
    activityManager.goToBugout(static_cast<uint8_t>(start), static_cast<int>(index), static_cast<int>(screen));
    return true;
  }
#endif
  if (strcmp(name, "controlcenter") == 0) {
    PendingOverlayResume resume;
    resume.origin = PendingOverlayOrigin::Home;
    resume.overlay = PendingOverlayType::FrontlightDrawer;
    APP_STATE.setPendingOverlayResume(std::move(resume));
    activityManager.goHome();
    return true;
  }

  const std::string book = APP_STATE.openEpubPath;
  if (book.empty()) return false;
  if (strcmp(name, "reader") == 0) {
    activityManager.goToReader(book);
    return true;
  }
  struct ReaderView {
    const char* name;
    EpubReaderMenuAction action;
  };
  static constexpr ReaderView kReaderViews[] = {
      {"contents", EpubReaderMenuAction::SELECT_CHAPTER},       {"percent", EpubReaderMenuAction::GO_TO_PERCENT},
      {"bookstats", EpubReaderMenuAction::READING_STATS},       {"readeroptions", EpubReaderMenuAction::READER_OPTIONS},
      {"controls", EpubReaderMenuAction::CONTROLS_OPTIONS},     {"bookmarks", EpubReaderMenuAction::VIEW_BOOKMARKS},
      {"clippings", EpubReaderMenuAction::VIEW_CLIPPINGS},      {"lookuphistory", EpubReaderMenuAction::LOOKUP_HISTORY},
      {"statusbar", EpubReaderMenuAction::STATUS_BAR_SETTINGS},
  };
  for (const auto& view : kReaderViews) {
    if (strcmp(name, view.name) == 0) {
      if (view.action != EpubReaderMenuAction::READING_STATS) EpubReaderActivity::allowNextDevViewAction();
      activityManager.goToReaderAndRunMenuAction(book, static_cast<uint8_t>(view.action));
      return true;
    }
  }
  // "drawer0".."drawer4": the reader menu on that tab (Font, Layout, More,
  // Location, Settings), reopened through the overlay-resume path.
  if (strncmp(name, "drawer", 6) == 0 && name[6] >= '0' && name[6] <= '4' && name[7] == '\0') {
    PendingOverlayResume resume;
    resume.origin = PendingOverlayOrigin::Reader;
    resume.overlay = PendingOverlayType::ReaderDrawer;
    resume.tab = static_cast<uint8_t>(name[6] - '0');
    resume.bookPath = book;
    APP_STATE.setPendingOverlayResume(std::move(resume));
    activityManager.goToReader(book);
    return true;
  }
  return false;
}

// Clock for the Home-key tap timers. The Metalio boards buffer touch and replay
// it with capture times after a UI stall, so their double-tap window runs on
// the touch frame clock; every other board keeps millis().
unsigned long homeKeyGestureTime() {
#if !defined(SIMULATOR) && (FREEINK_DEVICE_METALIO_EINK4 || FREEINK_DEVICE_METALIO_EINK4_PLUS)
  return gpio.touchFrameTime();
#else
  return millis();
#endif
}

bool wasX4ProHomeKeyTapped() {
#ifdef SIMULATOR
  return simulatorHomeKeyInput.wasTapped();
#elif FREEINK_DEVICE_LILYGO
  return gpio.wasHomeKeyTapped() && !t5HomeKeyTapIsBlip;
#else
  return gpio.wasHomeKeyTapped();
#endif
}

bool wasX4ProHomeKeyLongPressed() {
#ifdef SIMULATOR
  return simulatorHomeKeyInput.wasLongPressed();
#else
  return gpio.wasHomeKeyLongPressed();
#endif
}

bool unlockX4ProHomeQuickLock(const QuickLockTrigger trigger) {
  if (!buttonShortcutController.tryUnlockWithTrigger(mappedInputManager.buttonSampleTime(), trigger)) {
    return false;
  }
  notifyQuickLockChanged();
  return true;
}

bool handleX4ProHomeKeyQuickLockUnlock() {
  if (!mappedInputManager.hasHomeKey()) {
    return false;
  }
  // A screen change discarded the buffered touch a pending tap belonged to.
  if (mappedInputManager.consumeHomeGestureReset()) x4ProHomeKeyTapPending = false;

  const QuickLockTrigger trigger = buttonShortcutController.quickLockTrigger();
  if (trigger == QuickLockTrigger::HomeTap) {
    return wasX4ProHomeKeyTapped() && unlockX4ProHomeQuickLock(trigger);
  }
  if (trigger == QuickLockTrigger::HomeLongPress) {
    return wasX4ProHomeKeyLongPressed() && unlockX4ProHomeQuickLock(trigger);
  }
  if (trigger != QuickLockTrigger::HomeDoubleTap) {
    return false;
  }

  const unsigned long now = homeKeyGestureTime();
  if (x4ProHomeKeyTapPending && now - lastX4ProHomeKeyTapAt > X4PRO_HOME_KEY_DOUBLE_TAP_MS) {
    x4ProHomeKeyTapPending = false;
  }
  if (!wasX4ProHomeKeyTapped()) {
    return false;
  }
  if (!x4ProHomeKeyTapPending) {
    lastX4ProHomeKeyTapAt = now;
    x4ProHomeKeyTapPending = true;
    return true;
  }

  x4ProHomeKeyTapPending = false;
  return unlockX4ProHomeQuickLock(trigger);
}

bool handleX4ProHomeKeyShortcuts() {
  if (!mappedInputManager.hasHomeKey()) {
    return false;
  }
  // A screen change discarded the buffered touch a pending tap belonged to.
  if (mappedInputManager.consumeHomeGestureReset()) x4ProHomeKeyTapPending = false;

  // A modal owns Home too. Clear a pending single tap so a gesture started
  // while Quick Actions is open cannot fire after the popup closes.
  if (activityManager.blocksGlobalInput()) {
    const bool hadPendingTap = x4ProHomeKeyTapPending;
    x4ProHomeKeyTapPending = false;
    mappedInputManager.clearDeferredHomeGesture();
    return hadPendingTap || wasX4ProHomeKeyTapped() || wasX4ProHomeKeyLongPressed();
  }

  // Reader menus set the touchscreen override while they are active, which
  // intentionally lets Home work there. On a page, consume every Home edge
  // and discard a deferred single tap so nothing fires after it is re-enabled.
  if (mappedInputManager.isHomeButtonLockedInReader()) {
    const bool hadPendingTap = x4ProHomeKeyTapPending;
    x4ProHomeKeyTapPending = false;
    mappedInputManager.clearDeferredHomeGesture();
    return hadPendingTap || wasX4ProHomeKeyTapped() || wasX4ProHomeKeyLongPressed();
  }

  // A lower-bezel swipe can report a capacitive Home tap as well. Let the
  // screen gesture win and cancel any delayed single-tap interpretation so it
  // cannot navigate Home after the list has already handled the swipe.
  if (mappedInputManager.wasSwipe() != MappedInputManager::SwipeDir::None) {
    x4ProHomeKeyTapPending = false;
    mappedInputManager.clearDeferredHomeGesture();
    return false;
  }

  const auto dispatchSingleTap = [] {
    if (SETTINGS.homeButtonTapAction == CrossPointSettings::HOME_BUTTON_BACK_HOME) {
      // Keep reader menus and other overlays on their existing local Home route.
      mappedInputManager.queueDeferredHomeGesture();
      return false;
    }
    executeX4ProHomeButtonAction(SETTINGS.homeButtonTapAction, QuickLockTrigger::HomeTap);
    return true;
  };

#if FREEINK_DEVICE_EEGO_A4
  // Quick Lock's double-tap unlock is handled separately, before this function.
  const bool doubleTapDisabled = SETTINGS.homeButtonDoubleTapAction == CrossPointSettings::IGNORE;
  if (doubleTapDisabled) x4ProHomeKeyTapPending = false;
#endif

  const unsigned long now = homeKeyGestureTime();
  bool completedPendingTap = false;
  if (x4ProHomeKeyTapPending && now - lastX4ProHomeKeyTapAt > X4PRO_HOME_KEY_DOUBLE_TAP_MS) {
    // A single-tap action must wait briefly so the reader does not navigate
    // away before a second capacitive-key tap can be recognized.
    x4ProHomeKeyTapPending = false;
    completedPendingTap = dispatchSingleTap();
  }

  if (wasX4ProHomeKeyLongPressed()) {
    // A hold is a separate gesture, not the second half of a double tap.
    x4ProHomeKeyTapPending = false;
    if (SETTINGS.homeButtonLongPressAction == CrossPointSettings::HOME_BUTTON_READER_MENU) {
      return completedPendingTap;
    }
    executeX4ProHomeButtonAction(SETTINGS.homeButtonLongPressAction, QuickLockTrigger::HomeLongPress);
    return true;
  }

  if (!wasX4ProHomeKeyTapped()) return completedPendingTap;

#if FREEINK_DEVICE_EEGO_A4
  if (doubleTapDisabled) return dispatchSingleTap();
#endif

  if (!x4ProHomeKeyTapPending) {
    lastX4ProHomeKeyTapAt = now;
    x4ProHomeKeyTapPending = true;
    return true;
  }

  x4ProHomeKeyTapPending = false;
  executeX4ProHomeButtonAction(SETTINGS.homeButtonDoubleTapAction, QuickLockTrigger::HomeDoubleTap);
  return true;
}
}  // namespace
constexpr char SLEEP_FRAME_FILE[] = "/.crosspoint/sleep_frame.bin";

static void saveSleepFrameBuffer() {
  HalFile file;
  if (!Storage.openFileForWrite("SLP", SLEEP_FRAME_FILE, file)) return;
  file.write(renderer.getFrameBuffer(), renderer.getBufferSize());
  file.close();
}

static bool loadSleepFrameBuffer(bool consume = true) {
  HalFile file;
  if (!Storage.openFileForRead("SLP", SLEEP_FRAME_FILE, file)) return false;
  const size_t bufferSize = display.getBufferSize();
  const size_t bytesRead = file.read(display.getFrameBuffer(), bufferSize);
  file.close();
  if (bytesRead != bufferSize) {
    Storage.remove(SLEEP_FRAME_FILE);
    return false;
  }
  if (consume) Storage.remove(SLEEP_FRAME_FILE);
  return true;
}

static bool preflightSleepFrameBuffer() {
  if (!Storage.exists(SLEEP_FRAME_FILE)) return false;

  HalFile file;
  if (!Storage.openFileForRead("SLP", SLEEP_FRAME_FILE, file)) {
    LOG_ERR("SLP", "Failed to open Quick Resume frame for preflight");
    Storage.remove(SLEEP_FRAME_FILE);
    return false;
  }

#ifdef SIMULATOR
  // The simulator's legacy display stub has no X3 runtime geometry. This path
  // is unreachable there because it cannot identify a UC8279 X3 profile.
  const size_t expectedSize = HalDisplay::BUFFER_SIZE;
#else
  const size_t expectedSize = EInkDisplay::X3_BUFFER_SIZE;
#endif
  const size_t actualSize = file.fileSize();
  file.close();
  if (SleepWakePolicy::hasValidSavedFrame(true, actualSize, expectedSize)) return true;

  LOG_ERR("SLP", "Invalid Quick Resume frame: expected=%u actual=%u", static_cast<unsigned>(expectedSize),
          static_cast<unsigned>(actualSize));
  Storage.remove(SLEEP_FRAME_FILE);
  return false;
}

bool shouldClearX4WakeGhosting() {
#if FREEINK_DEVICE_X4
  return gpio.deviceIsX4();
#else
  return false;
#endif
}

// Wake validation runs before the SD card and its settings file are available.
// Mirror the one setting that changes its behavior while entering sleep, so a
// permitted short wake press can pass verification even after the button has
// been released during boot. The write is skipped when the value is unchanged.
constexpr char WAKE_NVS_NAMESPACE[] = "crosspoint";
constexpr char WAKE_SHORT_PRESS_KEY[] = "wakeShortPr";

bool readWakeShortPressFromNvs() {
#ifdef SIMULATOR
  return false;
#else
  nvs_handle_t handle;
  if (nvs_open(WAKE_NVS_NAMESPACE, NVS_READONLY, &handle) != ESP_OK) return false;
  uint8_t value = 0;
  const esp_err_t result = nvs_get_u8(handle, WAKE_SHORT_PRESS_KEY, &value);
  nvs_close(handle);
  return result == ESP_OK && value != 0;
#endif
}

void mirrorWakeShortPressToNvs() {
#ifndef SIMULATOR
  const uint8_t expected = SETTINGS.shortPowerPressWakes() ? 1 : 0;
  nvs_handle_t handle;
  if (nvs_open(WAKE_NVS_NAMESPACE, NVS_READWRITE, &handle) != ESP_OK) return;
  uint8_t current = 0;
  const bool hasCurrent = nvs_get_u8(handle, WAKE_SHORT_PRESS_KEY, &current) == ESP_OK;
  if (!hasCurrent || current != expected) {
    nvs_set_u8(handle, WAKE_SHORT_PRESS_KEY, expected);
    nvs_commit(handle);
  }
  nvs_close(handle);
#endif
}

// Enter deep sleep mode
#if FREEINK_DEVICE_PICCO
struct SleepChargeOverlay {
  HeapByteBuffer frame;
  Rect strip;
  bool monochrome = false;
  int paintedPercent = -1;

#if CROSSINK_BATTERY_DIAG_LOG
  static void pollChargeComplete(void* context, const HalPowerManager::ChargerStatus& status) {
    auto* overlay = static_cast<SleepChargeOverlay*>(context);
    const int percent = overlay ? overlay->paintedPercent : -1;
    BatteryDiagnosticLog::pollChargeComplete(BoardConfig::ACTIVE.name, &percent, &status);
  }
#endif

  static void draw(void* context, bool charging, uint16_t percent) {
    auto& overlay = *static_cast<SleepChargeOverlay*>(context);
    std::optional<RenderLock> lock;
    if (!RenderLock::heldByCurrentTask()) lock.emplace();
    memcpy(renderer.getFrameBuffer(), overlay.frame.get(), renderer.getBufferSize());
    const auto& metrics = UITheme::getInstance().getMetrics();
    renderer.fillRect(overlay.strip.x, overlay.strip.y, overlay.strip.width, overlay.strip.height, false);
    char text[24];
    snprintf(text, sizeof(text), "%u%%", static_cast<unsigned>(percent));
    const int x = overlay.strip.x + (overlay.strip.width - metrics.batteryWidth -
                                     renderer.getTextWidth(SMALL_FONT_ID, text) - BaseTheme::batteryPercentSpacing) /
                                        2;
    const int textY = overlay.strip.y + 6;
    const int iconY = textY + 5;
    // The shared status-bar icon uses USB presence. This strip must distinguish
    // a plugged-in battery from one that is actively charging.
    BaseTheme::drawBatteryOutline(renderer, x, iconY, metrics.batteryWidth, metrics.batteryHeight);
    if (charging) {
      BaseTheme::drawBatteryLightningBolt(renderer, x + 4, iconY + 2, true);
    } else {
      renderer.fillRect(x + 2, iconY + 2, (metrics.batteryWidth - 5) * percent / 100, metrics.batteryHeight - 4, true);
    }
    renderer.drawText(SMALL_FONT_ID, x + metrics.batteryWidth + BaseTheme::batteryPercentSpacing, textY, text);
    if (overlay.monochrome) {
      renderer.displayBuffer(HalDisplay::FAST_REFRESH);
      overlay.paintedPercent = percent;
    } else {
      // Do not flatten grayscale frames when the retained overlay is unavailable.
      if (renderer.displayRetainedGrayscaleOverlay(overlay.strip.x, overlay.strip.y, overlay.strip.width,
                                                   overlay.strip.height)) {
        overlay.paintedPercent = percent;
      }
    }
    memcpy(renderer.getFrameBuffer(), overlay.frame.get(), renderer.getBufferSize());
  }
};

static bool holdPiccoUsbSleep(SleepChargeOverlay* overlay = nullptr) {
  auto draw = overlay ? SleepChargeOverlay::draw : nullptr;
#if CROSSINK_BATTERY_DIAG_LOG
  return powerManager.holdWhileUsbPowered(
      gpio, draw, overlay,
      BatteryDiagnosticLog::enabled() && Storage.ready() ? SleepChargeOverlay::pollChargeComplete : nullptr);
#else
  return powerManager.holdWhileUsbPowered(gpio, draw, overlay);
#endif
}

static bool holdSleepWhileUsbPowered(bool monochrome = false) {
  if (!gpio.isUsbConnected()) return false;
  // One runtime-sized snapshot in PSRAM, only during USB sleep. It restores
  // the draw buffer after each strip; it is never needed on constrained C3s.
  int top, right, bottom, left;
  renderer.getOrientedViewableTRBL(&top, &right, &bottom, &left);
  const int height =
      std::max(renderer.getLineHeight(SMALL_FONT_ID), UITheme::getInstance().getMetrics().batteryHeight) + 16;
  SleepChargeOverlay overlay{
      makePsramByteBufferNoThrow(renderer.getBufferSize()),
      Rect{left, renderer.getScreenHeight() - bottom - height, renderer.getScreenWidth() - left - right, height},
      monochrome};
  if (!overlay.frame) {
    LOG_ERR("MAIN", "No PSRAM for sleep charge strip; retaining sleep image");
    return holdPiccoUsbSleep();
  }
  memcpy(overlay.frame.get(), renderer.getFrameBuffer(), renderer.getBufferSize());
  const bool buttonPressed = holdPiccoUsbSleep(&overlay);
  if (!buttonPressed && overlay.paintedPercent >= 0) {
    std::optional<RenderLock> lock;
    if (!RenderLock::heldByCurrentTask()) lock.emplace();
    if (overlay.monochrome) {
      renderer.displayBuffer(HalDisplay::FAST_REFRESH);
    } else if (!renderer.displayRetainedGrayscaleOverlay(overlay.strip.x, overlay.strip.y, overlay.strip.width,
                                                         overlay.strip.height, true)) {
      LOG_ERR("MAIN", "Could not restore retained sleep image after USB hold");
    }
  }
  return buttonPressed;
}
#endif

#ifndef SIMULATOR
namespace {
bool canJoinForSleepSync() {
  uint16_t battery = 0;
  if (powerManager.readBatteryPercentage(battery) && battery < 20) {
    LOG_INF("SLP", "Sleep sync Wi-Fi join skipped: battery %u%% is below 20%%", battery);
    return false;
  }
  if (WIFI_STORE.getCredentialCount() == 0) {
    LOG_INF("SLP", "Sleep sync Wi-Fi join skipped: no saved network");
    return false;
  }
  return true;
}

bool connectForSleepSync() {
  if (hasActiveStationWifiConnection()) return true;
  if (!canJoinForSleepSync()) return false;

  // Try one saved network, preferring the last-used credentials. No foreground
  // Wi-Fi screen, new credentials or SDK-managed network selection at bedtime.
  auto credential = WIFI_STORE.findCredential(WIFI_STORE.getLastConnectedSsid());
  if (!credential) credential = WIFI_STORE.getCredentialAt(0);
  if (!credential) {
    LOG_INF("SLP", "Sleep sync Wi-Fi join skipped: no saved network");
    return false;
  }

  WiFi.persistent(false);
  if (!WiFi.mode(WIFI_STA)) {
    LOG_ERR("SLP", "Could not enable Wi-Fi for sleep sync");
    return false;
  }
  WiFi.begin(credential->ssid.c_str(), credential->password.c_str());
  constexpr uint32_t JOIN_TIMEOUT_MS = 10000;
  const uint32_t started = millis();
  while (!hasActiveStationWifiConnection() && millis() - started < JOIN_TIMEOUT_MS) delay(50);
  if (!hasActiveStationWifiConnection()) {
    LOG_INF("SLP", "Sleep sync Wi-Fi join failed");
    return false;
  }
  return true;
}

void runSleepSync(const SleepSyncBook& book, [[maybe_unused]] bool preparingBooks = false) {
  if (book.path.empty()) return;
#if FREEINK_DEVICE_PICCO
  // Preserve the existing USB-powered sleep behavior: the retained frame is
  // used for charge-status repaints, and should not wait on a network join.
  if (!preparingBooks && gpio.isUsbConnected()) return;
#endif
  LOG_INF("SLP", "Starting Sync on Sleep");
  const bool wasConnected = hasActiveStationWifiConnection();
  // Reuse a successful plugin connection, but do not repeat a failed join or
  // map EPUB progress when we already know there's no eligible connection.
  if (!wasConnected && (book.pluginJoinAttempted || !canJoinForSleepSync())) return;
  SleepBookSync::run(book.path, book.progressSafe, wasConnected ? hasActiveStationWifiConnection : connectForSleepSync);
  if (!wasConnected && WiFi.getMode() == WIFI_STA) {
    // Do not hold a connection we brought up through SD shutdown, including
    // when storage shutdown fails and the application has to remain awake.
    WiFi.disconnect(true);
    WiFi.mode(WIFI_OFF);
  }
  LOG_INF("SLP", "Sync on Sleep ended: internal free=%u max=%u", ESP.getFreeHeap(), ESP.getMaxAllocHeap());
}
}  // namespace
#endif

static void sleepWithChargingPreparation(SleepRequest request) {
  // True for both starts made only to prepare books: nobody put the reader to
  // sleep in them, so nothing of a sleep's own bookkeeping is repeated.
  const bool cableBoot = request.startedOnlyToPrepare();
  HalPowerManager::Lock powerLock;  // Ensure we are at normal CPU frequency for sleep preparation
  HapticFeedback::stop();           // a pulse still playing must not outlast the power cut
#if INKMUX_VOICE
  tts::readAloud.shutdown(3000);
#endif
  if (!cableBoot) APP_STATE.lastSleepFromReader = activityManager.isReaderActivity();

  const bool isQuickResumeSleep = SETTINGS.usesQuickResumeSleep(request.allowsTimeoutQuickResume());
  // Every sleep mode leaves a complete retained frame on the e-ink panel. Keep
  // it visible until the first useful reader or Home paint replaces it.
  APP_STATE.showBootScreen = false;

  // Commit to sleeping before goToSleep() runs the outgoing activity's onExit():
  // a WiFi activity would otherwise silentRestart() here and reboot instead.
  deepSleepInProgress = true;
  // Plugin delivery and Sync on Sleep can take a while. Darken the screen now,
  // but let the outgoing activity save the user's chosen light state.
  Frontlight.setOutputSuspended(true);
  const bool prepare = deviceSupportsChargePreparation() && !APP_STATE.chargePreparationFolder.empty() &&
                       Storage.ready() && ChargingBookPreparation::hasExternalPower();
  SleepSyncBook* sleepSync = nullptr;
  void (*beforePreparation)(const SleepSyncBook&) = nullptr;
#ifndef SIMULATOR
  if (prepare && cableBoot) gpio.startButtonCapture();
  if (!prepare) gpio.stopButtonCapture();
  SleepSyncBook syncBook;
  if (!cableBoot && APP_STATE.lastSleepFromReader && KOREADER_STORE.getSyncOnSleep() &&
      KOREADER_STORE.hasCredentials()) {
    sleepSync = &syncBook;
    beforePreparation = [](const SleepSyncBook& book) { runSleepSync(book, true); };
  }
#endif
  ChargingBookPreparation preparation;
#if FREEINK_DEVICE_METALIO_EINK4_PLUS
  // Sync on Sleep leaves this board's internal heap too broken up for chapter
  // work: about 95 KB free in blocks of 30 KB at most, where preparing asks for
  // a block of 48 KB, as laying out a picture does. Only a restart puts the
  // heap back, so the scan is left to one (see the end of this function).
  if (!cableBoot) preparation.deferOnLowMemory();
#endif
  [[maybe_unused]] const bool monochromeSleepFrame =
      activityManager.goToSleep(request, prepare ? &preparation : nullptr, sleepSync, beforePreparation);
  trustedtime::note();
  // Reader exit may already have saved this state. Save after the sleep screen
  // appears, skipping an unchanged snapshot while still retrying failed saves.
  APP_STATE.saveToFile();

  // Refreshes are synchronous; display.deepSleep() also finishes pending
  // display work and power-off, so an extra settle delay serves no purpose.
  if (!cableBoot && isQuickResumeSleep) {
    saveSleepFrameBuffer();
  } else if (!cableBoot) {
    if (Storage.exists(SLEEP_FRAME_FILE)) {
      // A stale Quick Resume frame must not replace the selected sleep screen during wake.
      Storage.remove(SLEEP_FRAME_FILE);
    }
  }

  if (halClock.isAvailable() && SETTINGS.shouldTrackReadingStats() && SETTINGS.autoBackupStats != 0) {
    ReadingStatsDateTime now;
    if (getCurrentLocalReadingStatsDateTime(now) && !backupGlobalStats(false)) {
      LOG_ERR("MAIN", "Automatic reading-stats backup failed before deep sleep");
    }
  }

  bool usbWakeRequested = prepare && preparation.pollWake();
#ifndef SIMULATOR
  // Reader teardown and all sleep rendering are done. Sync does not touch the
  // framebuffer or hold RenderLock, and still has access to mounted storage.
  if (sleepSync && !usbWakeRequested) runSleepSync(*sleepSync);
  // The MiniMux sleep sync may have left its connection up for Sync on Sleep.
  if (minimux::SleepSync::takeKeptWifi()) {
    WiFi.disconnect(true);
    WiFi.mode(WIFI_OFF);
  }
#endif

  // Last chance to sample: startDeepSleep() cuts the SD rail on X3, so nothing
  // can be written again until the next wake.
  BatteryDiagnosticLog::record(BatteryDiagnosticLog::Event::Sleep, BoardConfig::ACTIVE.name);
  std::optional<RenderLock> storageSleepLock;
  if (!RenderLock::heldByCurrentTask()) storageSleepLock.emplace();
  libraryScanSleepToken.save(!library::libraryIndexNeedsRefresh());
  // Flush and stop SDMMC before cutting rails or isolating the bus pads.
#if FREEINK_DEVICE_PICCO && CROSSINK_BATTERY_DIAG_LOG
  // Preserve writes before a potentially hours-long USB hold, then leave the
  // card mounted for a charge-complete row until unplug or button wake.
  const bool logWhileUsb =
      BatteryDiagnosticLog::enabled() && gpio.isUsbConnected() && Storage.ready() && !usbWakeRequested;
  const bool storageSynced = !logWhileUsb || Storage.syncFilesystem();
  if (storageSynced && logWhileUsb) {
    usbWakeRequested = holdSleepWhileUsbPowered(monochromeSleepFrame);
  }
  const bool storageStopped = storageSynced && stopStorageForSleep();
#else
  const bool storageStopped = stopStorageForSleep();
#endif
  if (!storageStopped) {
    deepSleepInProgress = false;
    APP_STATE.quickLockResumePending = false;
    APP_STATE.quickLockRestoreFrontlight = false;
    if (buttonShortcutController.isQuickLocked()) {
      buttonShortcutController.toggleQuickLock(millis(), buttonShortcutController.quickLockTrigger());
    }
#ifndef SIMULATOR
    gpio.startButtonCapture();
#endif
    Frontlight.setOutputSuspended(false);
    queueStorageSaveAlert();
    activityManager.goHome();
    return;
  }

#if FREEINK_DEVICE_PICCO
#if CROSSINK_BATTERY_DIAG_LOG
  if (!logWhileUsb && !usbWakeRequested) usbWakeRequested = holdSleepWhileUsbPowered(monochromeSleepFrame);
#else
  if (!usbWakeRequested) usbWakeRequested = holdSleepWhileUsbPowered(monochromeSleepFrame);
#endif
#endif
  putTiltSensorToSleepForDeepSleep();
  display.deepSleep();
  mirrorWakeShortPressToNvs();
  if (prepare) {
    // Power can arrive after an unplug cancels indexing, while the final
    // screen or storage is still shutting down. Consume those queued edges
    // before the normal deep-sleep path waits for the button to be released.
    if (!usbWakeRequested) usbWakeRequested = preparation.finishWake();
#ifndef SIMULATOR
    gpio.stopButtonCapture();
#endif
  }
  LOG_DBG("MAIN", "Entering deep sleep");

  if (usbWakeRequested) {
    // A short press may already be released after display shutdown. Preserve
    // the accepted wake through reset instead of depending on its GPIO level.
    usbSleepWakeToken.arm();
    ESP.restart();
    return;
  }
#if FREEINK_DEVICE_METALIO_EINK4_PLUS && !defined(SIMULATOR)
  // Everything a sleep saves is saved and the sleep screen is up. Start again
  // with a clean heap, prepare the books, and sleep from there.
  if (prepare && preparation.deferred() && ChargingBookPreparation::hasExternalPower()) {
    LOG_INF("SLP", "Restarting to prepare books");
    chargePreparationRestartToken.arm(request.trigger == SleepTrigger::Timeout);
    ESP.restart();
    return;
  }
#endif
  powerManager.startDeepSleep(gpio);
}

void enterDeepSleep(bool fromTimeout) {
  sleepWithChargingPreparation({.trigger = fromTimeout ? SleepTrigger::Timeout : SleepTrigger::PowerButton});
}

void setupDisplayAndFonts(const bool seamless, const bool loadReaderResources, bool useReaderRenderStack,
                          const bool builtInUiOnly = false) {
#ifdef SIMULATOR
  (void)seamless;
  display.begin();
#else
  display.begin(seamless);
#endif
  renderer.begin();
  renderer.setViewableInsets(HalScreenCalibration::load());
  display.setInverted(SETTINGS.screenInverted != 0);
  // FreeInkUI headers need more than 4 KB once the render loop and nested
  // screen builders share the task stack. Some S3 network flows can render a
  // parent screen before their deferred Wi-Fi child is promoted, so their
  // caller selects the reader-sized stack. Lightweight network targets use
  // 8 KB; reader rendering retains its 16 KB budget.
#ifdef SIMULATOR
  if (std::getenv("CROSSINK_SIMULATOR_SMOKE_CHARGE_PREPARATION_SMALL_STACK")) useReaderRenderStack = false;
#endif
  activityManager.begin(useReaderRenderStack ? ActivityManager::ReaderRenderStackBytes
                                             : NETWORK_RENDER_TASK_STACK_BYTES);

#if CROSSPOINT_HIRES_UI_ICONS
  renderer.setHiResIcons(kHiResIcons, sizeof(kHiResIcons) / sizeof(kHiResIcons[0]));
#endif
  // UI faces follow the board's UI scale; reader fonts keep their own sizes.
  // Native-size faces and unscaled boards register the face as it is; any
  // other scale has the renderer scale the 8, 10 and 12 pt faces at runtime.
  if (kScaledUi && !kNativeUiFaces) {
    renderer.insertUiFont(UI_10_FONT_ID, ui10FontFamily);
    renderer.insertUiFont(UI_12_FONT_ID, ui12FontFamily);
    renderer.insertUiFont(SMALL_FONT_ID, smallFontFamily);
  } else {
    renderer.insertFont(UI_10_FONT_ID, ui10FontFamily);
    renderer.insertFont(UI_12_FONT_ID, ui12FontFamily);
    renderer.insertFont(SMALL_FONT_ID, smallFontFamily);
  }
  if (builtInUiOnly) return;  // Recovery must not open SD fonts, caches or other private data.

  // Initialize font decompressor for compressed reader fonts
  if (!fontDecompressor.init()) {
    LOG_ERR("MAIN", "Font decompressor init failed");
  }
  fontCacheManager.setFontDecompressor(&fontDecompressor);
  renderer.setFontCacheManager(&fontCacheManager);

#if !CROSSINK_SCALABLE_FONTS
  renderer.insertFont(LEXENDDECA_10_FONT_ID, lexenddeca10FontFamily.withSize(LEXENDDECA_10_FONT_ID, 10));
  renderer.insertFont(LEXENDDECA_12_FONT_ID, lexenddeca12FontFamily.withSize(LEXENDDECA_10_FONT_ID, 12));
  renderer.insertFont(LEXENDDECA_14_FONT_ID, lexenddeca14FontFamily.withSize(LEXENDDECA_10_FONT_ID, 14));
  renderer.insertFont(LEXENDDECA_16_FONT_ID, lexenddeca16FontFamily.withSize(LEXENDDECA_10_FONT_ID, 16));
  renderer.insertFont(BITTER_10_FONT_ID, bitter10FontFamily.withSize(BITTER_10_FONT_ID, 10));
  renderer.insertFont(BITTER_12_FONT_ID, bitter12FontFamily.withSize(BITTER_10_FONT_ID, 12));
  renderer.insertFont(BITTER_14_FONT_ID, bitter14FontFamily.withSize(BITTER_10_FONT_ID, 14));
  renderer.insertFont(BITTER_16_FONT_ID, bitter16FontFamily.withSize(BITTER_10_FONT_ID, 16));
#endif
  // Network screens can return Home without another reboot. Keep the lookup
  // callback available for the next reader, without loading font data here.
  sdFontSystem.begin(renderer, loadReaderResources);
  if (!loadReaderResources) {
    LOG_DBG("MAIN", "Deferring SD reader fonts for minimal network boot");
  }
  // Set up lazy UI fallback; the first missing character loads it before shaping/drawing.
  filenameFontSystem.enableOnDemand(renderer);
}

static bool isolatedBoot = false;

static void finishBootInput() {
#ifndef SIMULATOR
  gpio.startButtonCapture();  // Devices without background capture use the normal polling fallback.
#endif
  if (pending_firmware_boot::pending()) {
    mappedInputManager.update();
    if (activityManager.paintUsableBootScreen()) pending_firmware_boot::confirm();
  }
}

// Main task only. Both schedules use the same trusted UTC sample and display offset.
static uint64_t lightBoundaryKey = 0;
static bool darkWakePending = false;

static DailySchedule::Boundary lightBoundary(int64_t now) {
  return FrontlightSchedule::latestBoundary(now, SETTINGS.clockUtcOffsetQ, SETTINGS.frontlightScheduleEnabled != 0,
                                            SETTINGS.frontlightScheduleStart, SETTINGS.frontlightScheduleEnd);
}

static void updateScheduledLight(int64_t now) {
  const auto boundary = lightBoundary(now);
  if (!boundary.isNew(lightBoundaryKey) || !Frontlight.present()) return;
  lightBoundaryKey = boundary.key;
  if (buttonShortcutController.isQuickLocked()) {
    // Keep the panel dark until the lock is released.
    APP_STATE.quickLockRestoreFrontlight = boundary.on;
  } else if (Frontlight.isOn() != boundary.on) {
    Frontlight.setOn(boundary.on);
    activityManager.requestUpdate();
  }
  SETTINGS.frontlightOn = boundary.on ? 1 : 0;
  LOG_INF("LIGHT", "Schedule applied: %s", boundary.on ? "on" : "off");
}

static void applyDarkModeSchedule(const bool atBoot, int64_t now) {
  if (!SETTINGS.darkModeScheduleEnabled || SETTINGS.slideSwitchControlsDarkMode()) return;
  const auto boundary = DarkModeSchedule::latestBoundary(now, SETTINGS.clockUtcOffsetQ, SETTINGS.darkModeOnSlot,
                                                         SETTINGS.darkModeOffSlot);
  // A real wake ends a manual override, even when time only becomes valid after boot.
  if (boundary.key == 0) return;
  const bool apply =
      boundary.shouldApply(SETTINGS.darkModeAppliedBoundary, darkWakePending, SETTINGS.screenInverted != 0);
  darkWakePending = false;
  if (!apply) return;

  const bool changed = (SETTINGS.screenInverted != 0) != boundary.on;
  SETTINGS.screenInverted = boundary.on ? 1 : 0;
  SETTINGS.darkModeAppliedBoundary = boundary.key;
  if (atBoot) {
    SETTINGS.saveToFile();
  } else {
    // A reader can own temporary per-book overrides, even under a modal.
    activityManager.persistGlobalSettings();
    if (changed) activityManager.requestUpdate();
  }
  LOG_INF("DARK", "Schedule applied: %s", boundary.on ? "on" : "off");
}

void setup() {
#ifdef SIMULATOR
  SimulatorLifecycle::restoreSilentRebootToken(silentRebootMagic, silentRebootTarget, silentRebootPayload);
#endif
  BoardConfig::holdPowerRails();
#ifdef CROSSINK_PSRAM_MALLOC_THRESHOLD
  // Plain allocations of this size and above go to PSRAM first, as on the
  // boards that set CONFIG_SPIRAM_MALLOC_ALWAYSINTERNAL for the framework. A
  // board built on the prebuilt framework keeps that at 4096, which leaves
  // too little internal RAM for a TLS download next to Wi-Fi and the panel
  // driver: mbedTLS and the AES driver take theirs from internal RAM only.
  heap_caps_malloc_extmem_enable(CROSSINK_PSRAM_MALLOC_THRESHOLD);
#endif
#if FREEINK_DEVICE_METALIO_EINK4_PLUS
  // A deep-sleep wake is the power-off fallback (the Plus's only deep sleep),
  // woken by the expander's INT, which any key or the accelerometer can pull.
  // Unless the power key is held, sleep again now: before the rest of setup, so
  // a short press is still down, and without repeating the power-off pulses.
  if (BoardConfig::isMetalioEInk4Plus() && esp_reset_reason() == ESP_RST_DEEPSLEEP &&
      !freeink::metalioplus::powerKeyHeld()) {
    powerManager.sleepOnExpanderKey();
  }
#endif

  const esp_reset_reason_t rawResetReason = esp_reset_reason();
  if (rawResetReason != ESP_RST_DEEPSLEEP &&
      !(rawResetReason == ESP_RST_SW && silentRebootMagic == SILENT_REBOOT_MAGIC)) {
    ProgressBookIterator::resetLegacyLookups();
  }
  const esp_sleep_wakeup_cause_t rawWakeupCause = esp_sleep_get_wakeup_cause();
  const bool usbSleepWake = usbSleepWakeToken.consume(rawResetReason == ESP_RST_SW);
  bool preparationRestartFromTimeout = false;
  const bool preparationRestart =
      chargePreparationRestartToken.consume(rawResetReason == ESP_RST_SW, preparationRestartFromTimeout);
  if (libraryScanSleepToken.consume(rawResetReason == ESP_RST_DEEPSLEEP)) library::restoreLibraryIndexAfterSleep();

#ifdef ENABLE_SERIAL_LOG
#ifdef CROSSPOINT_WAIT_FOR_USB_SERIAL
  // Development builds preserve reliable early CDC logs; release builds let
  // enumeration proceed asynchronously so users do not pay this startup cost.
  delay(250);
#endif
  // Web Serial sends file data in 256-byte chunks and waits for a 1-byte ACK.
  // Native USB CDC needs a larger queue because TinyUSB can deliver several
  // chunks before the cooperative transfer loop runs.
#if !defined(SIMULATOR) && FREEINK_DEVICE_X4PRO && !ARDUINO_USB_MODE
  logSerial.setRxBufferSize(4096);
#else
  logSerial.setRxBufferSize(1024);
#endif
#if ARDUINO_USB_MODE
  logSerial.setTxBufferSize(1024);
#endif
  Serial.begin(115200);
#if !defined(SIMULATOR) && FREEINK_DEVICE_X4PRO && !ARDUINO_USB_MODE
  UsbSerialFileTransfer::registerUsbCdcOverflowHandler();
#endif
#if !defined(SIMULATOR) && LOG_SERIAL_HAS_TX_TIMEOUT
  logSerial.setTxTimeoutMs(1);  // This is a load-bearing 1. Do not modify.
#endif
#endif

  HalSystem::begin();
#if FREEINK_DEVICE_LILYGO
  // The T5 S3's shared buses are board-owned and the SDK does not bring them up:
  // I2C (PCA9535 expander, TPS65185 EPD PMIC, GT911, battery gauge/charger) and
  // the SD SPI bus, plus parking LoRa/GPS pins and the expander button hook.
  // Must run before GPIO/input, storage, and the display's PMIC power hooks.
  BoardT5S3::begin();
  // Every route into deep sleep runs this last, while I2C is still alive. The
  // panel PMIC hangs off the PCA9535 expander, whose output latches outlive the
  // ESP's sleep and wake reset, so an unparked TPS65185 would draw all night.
  // The display driver's own power-down is cached and can be skipped, and two
  // early sleep paths in setup() run before the display is ever initialised.
  freeink::PowerManager::setSleepParkHook([] {
    BoardT5S3::parkEpdPowerForSleep();
    // "When Time Runs Out: Power Off": the sleep screen is already on the
    // panel and everything is parked, so cut the battery through the
    // BQ25896's ship mode instead of idling in deep sleep. Never with USB
    // power: the charger cannot charge a disconnected pack, and the device
    // would die the moment the cable came out. If the write fails (or USB is
    // present) the normal deep sleep simply continues.
    if (!t5PowerOffOnSleep) return;
    if (gpio.isUsbConnected()) {
      LOG_INF("SLP", "Power Off skipped: USB power present, sleeping instead");
      return;
    }
    if (BatteryMonitor::enterShipMode()) {
      delay(200);  // The rail collapses here; if it does not, deep sleep follows.
      LOG_ERR("SLP", "Ship mode set but power stayed on, sleeping instead");
    } else {
      LOG_ERR("SLP", "Ship mode write failed, sleeping instead");
    }
  });
#endif
  // checkPanic() clears the watchdog capture marker after a successful SD
  // dump, so retain the boot classification for the later activity route.
  const bool rebootedFromPanic = HalSystem::isRebootFromPanic();
  LOG_INF("BOOT", "Reset diagnostic: reset=%d(%s) sleepWake=%d(%s)", static_cast<int>(rawResetReason),
          resetReasonName(rawResetReason), static_cast<int>(rawWakeupCause), wakeupCauseName(rawWakeupCause));

  // Read-and-clear so a panic later in setup() doesn't loop into silent reboot.
  // Validate the target too — RTC_NOINIT memory is uninitialized on cold boot.
  const bool isSilentReboot = (silentRebootMagic == SILENT_REBOOT_MAGIC) && !pending_firmware_boot::pending();
  const bool hasRestartFrontlight = (silentRebootTarget & SILENT_REBOOT_FRONTLIGHT_VALID) != 0;
  const bool restartFrontlightOn = (silentRebootTarget & SILENT_REBOOT_FRONTLIGHT_ON) != 0;
  silentRebootTarget &= ~(SILENT_REBOOT_FRONTLIGHT_VALID | SILENT_REBOOT_FRONTLIGHT_ON);
  const bool isValidSilentTarget =
      silentRebootTarget <= SILENT_REBOOT_TARGET_READER || isNetworkBootTargetValue(silentRebootTarget);
  const uint32_t snapshotTarget = (isSilentReboot && isValidSilentTarget) ? silentRebootTarget : 0;
  const uint32_t snapshotPayload = (isSilentReboot && isValidSilentTarget) ? silentRebootPayload : 0;
  const bool cleanImageBaseOnEntry =
      snapshotTarget == SILENT_REBOOT_TARGET_READER && (snapshotPayload & SILENT_REBOOT_READER_CLEAN_IMAGE_BASE) != 0;
  const bool isNetworkResume = snapshotTarget >= static_cast<uint32_t>(NetworkBootTarget::OTA);
  // Network screens need the reader-sized render stack on S3, including OTA
  // and KOReader Auth after their Wi-Fi child completes. C3 retains the smaller
  // network stack to preserve internal RAM.
  const bool useReaderRenderStack = !isNetworkResume || kLargeRenderStacks;
  silentRebootMagic = 0;
  silentRebootTarget = 0;
  silentRebootPayload = 0;
  if (!isSilentReboot || snapshotTarget != SILENT_REBOOT_TARGET_READER) {
    clearSilentRestartReaderPageBuild();
  }

  gpio.begin();
#if FREEINK_DEVICE_PICCO
  // Latch the boot position without changing the saved firmware state.
  piccoSlideSwitch.update(gpio.isToggleSwitchOn());
#endif
  // Sticky shares Confirm and Power on one GPIO. Emit Power first so the
  // configured shortcut wins; MappedInputManager mirrors it back to Confirm
  // only on screens that explicitly allow the fallback.
  gpio.setSharedConfirmPowerShortPressEmitsPower(true);
  powerManager.begin();
#if FREEINK_DEVICE_PICCO
  powerManager.restoreBatteryAfterSleep(usbSleepWake);
#endif
#if FREEINK_DEVICE_METALIO_EINK4_PLUS
  // The AP dropped the S31 for missing ACKs (802.11 reason 34) seconds after
  // joining and NTP replies went missing. Alongside the profile's 15 dBm TX cap
  // (applied in HalWifi's esp_wifi_start wrapper): no modem sleep from station
  // start and 802.11b/g/n only (the S31's 11ax runs on a pre-release driver).
  // Set before the station connects.
  WiFi.onEvent(
      [](arduino_event_id_t, arduino_event_info_t) {
        esp_err_t err = esp_wifi_set_ps(WIFI_PS_NONE);
        if (err != ESP_OK) LOG_ERR("WIFI", "Disabling power save failed: %d", err);
        err = esp_wifi_set_protocol(WIFI_IF_STA, WIFI_PROTOCOL_11B | WIFI_PROTOCOL_11G | WIFI_PROTOCOL_11N);
        if (err != ESP_OK) LOG_ERR("WIFI", "Limiting to 802.11b/g/n failed: %d", err);
      },
      ARDUINO_EVENT_WIFI_STA_START);
  // The board is told when the radio starts and stops. It acts on it only when
  // built to hold the panel's XSTL line low while the radio is on, which this
  // build is not (FREEINK_METALIOPLUS_XSTL_LOW_WITH_RADIO=0, see
  // MetalioPlusPanelIdle.h).
  WiFi.onEvent([](arduino_event_id_t event, arduino_event_info_t) {
    static bool sta = false;
    static bool ap = false;
    if (event == ARDUINO_EVENT_WIFI_STA_START || event == ARDUINO_EVENT_WIFI_STA_STOP) {
      sta = event == ARDUINO_EVENT_WIFI_STA_START;
    } else if (event == ARDUINO_EVENT_WIFI_AP_START || event == ARDUINO_EVENT_WIFI_AP_STOP) {
      ap = event == ARDUINO_EVENT_WIFI_AP_START;
    } else {
      return;
    }
    freeink::metalioplus::setRadioActive(sta || ap);
  });
#endif

  const auto wakeupReason = usbSleepWake ? HalGPIO::WakeupReason::PowerButton : gpio.getWakeupReason();
#ifndef SIMULATOR
  const bool shortPressWakes = readWakeShortPressFromNvs();
  // The Metalio Plus boots after its power key is released, so it skips the check.
  if (!pending_firmware_boot::pending() && wakeupReason == HalGPIO::WakeupReason::PowerButton && !usbSleepWake &&
      !BoardConfig::isMetalioEInk4Plus() && !(FREEINK_DEVICE_PICCO && gpio.isUsbConnected()) &&
      !gpio.verifyPowerButtonWakeup(shortPressWakes, CrossPointSettings::POWER_BUTTON_LONG_PRESS_MS)) {
    LOG_DBG("MAIN", "Power-button wake not held through verification, sleeping");
    powerManager.startDeepSleep(gpio);
  }
#if FREEINK_DEVICE_LILYGO
  // Safe mode chord: hold IO48, then press BOOT to wake. IO48 sits on the
  // PCA9535 expander (BoardT5S3::begin() above set up its read hook) and is not
  // a wake source; only BOOT (GPIO0) wakes the T5, so holding IO48 through a
  // BOOT wake is always deliberate. Wait for both keys to come up so the
  // BOOT + IO48 combo shortcut does not also fire once the UI is running.
  if (wakeupReason == HalGPIO::WakeupReason::PowerButton) {
    gpio.update();
    if (gpio.isPressed(HalGPIO::BTN_DOWN)) {
      t5SafeModeBoot = true;
      LOG_INF("MAIN", "Safe mode boot (IO48 held at wake)");
      const unsigned long waitStart = millis();
      while ((gpio.isPressed(HalGPIO::BTN_DOWN) || gpio.isPressed(HalGPIO::BTN_POWER)) &&
             millis() - waitStart < 10000) {
        delay(10);
        gpio.update();
      }
    }
  }
  // Not a wake anyone asked for: the last sleep found the power line still
  // asserted when its (now bounded) release wait timed out, so instead of idling
  // at ~25 mA it parked on a retry timer. Re-test and go straight back down;
  // there is no one in front of the screen to show a boot to.
  if (freeink::PowerManager::wokeFromStuckRetry()) {
    LOG_DBG("MAIN", "Stuck power-line retry wake, sleeping again");
    powerManager.startDeepSleep(gpio);
  }
#endif
#endif

#ifndef SIMULATOR
  // X4 Pro and X4 Classic both map Up to the GPIO0 boot strap. Use Down for
  // recovery so holding the recovery chord cannot strand either S3 board in a
  // boot-mode loop.
  const auto recoveryButton = (BoardConfig::isX4Pro() || CROSSINK_APP_DEVICE_X4CLASSIC)
                                  ? MappedInputManager::Button::Down
                                  : MappedInputManager::Button::Up;
  const bool recoveryFirmwareMode = wakeupReason == HalGPIO::WakeupReason::PowerButton && !BoardConfig::isPaperMono() &&
                                    !FREEINK_DEVICE_PICCO && mappedInputManager.isPressed(recoveryButton);
#else
  const bool recoveryFirmwareMode = false;
#endif

  halTiltSensor.begin();
  halClock.begin();
  trustedtime::initWallClock();
#ifndef SIMULATOR
  // Convert the RTC's UTC calendar without depending on the display timezone.
  uint16_t rtcYear;
  uint8_t rtcMonth, rtcDay, rtcHour, rtcMinute, rtcSecond;
  if (halClock.getReadingDateTime(rtcYear, rtcMonth, rtcDay, rtcHour, rtcMinute, rtcSecond)) {
    int year = rtcYear - (rtcMonth <= 2);
    const int era = year / 400;
    const unsigned yoe = year - era * 400;
    const unsigned doy = (153 * (rtcMonth + (rtcMonth > 2 ? -3 : 9)) + 2) / 5 + rtcDay - 1;
    const int64_t days = era * 146097LL + yoe * 365 + yoe / 4 - yoe / 100 + doy - 719468;
    trustedtime::adopt(days * 86400 + rtcHour * 3600 + rtcMinute * 60 + rtcSecond);
  }
#endif
  trustedtime::init();

#if FREEINK_DEVICE_X4 || FREEINK_DEVICE_X3
  LOG_INF("MAIN", "Hardware detect: %s", gpio.deviceIsX3() ? "X3" : "X4");
  LOG_INF("BOOT", "Post-GPIO diagnostic: device=%s usb=%d silentReboot=%d silentTarget=%lu",
          gpio.deviceIsX3() ? "X3" : "X4", gpio.isUsbConnected() ? 1 : 0, isSilentReboot ? 1 : 0,
          static_cast<unsigned long>(snapshotTarget));
#else
#ifdef SIMULATOR
  LOG_INF("MAIN", "Device: Simulator");
#else
  LOG_INF("MAIN", "Device: %s", BoardConfig::ACTIVE.name);
#endif
#endif

  bool cablePreparation = false;
  LOG_INF("BOOT", "Wake route: %s", wakeupRouteName(wakeupReason));
  wakePowerReleasePending = wakeupReason == HalGPIO::WakeupReason::PowerButton;
#if FREEINK_DEVICE_PICCO && !defined(SIMULATOR)
  // A Picco cold boot can report Other even when Power is physically held.
  if (wakeupReason == HalGPIO::WakeupReason::Other && gpio.isPowerButtonPhysicallyPressed()) {
    wakePowerReleasePending = true;
  }
#endif
  if (wakePowerReleasePending) {
    mappedInputManager.suppressNextPowerRelease();
    mappedInputManager.suppressNextPowerConfirmRelease();
  }
  if (preparationRestart) {
    // The reader is asleep as far as its owner knows: prepare the books and
    // sleep, or sleep at once when there is nothing to prepare after all.
#ifndef SIMULATOR
    if (deviceSupportsChargePreparation() && Storage.begin()) {
      cablePreparation = APP_STATE.loadFromFile() && !APP_STATE.chargePreparationFolder.empty();
      if (!cablePreparation && !Storage.shutdown()) LOG_ERR("BOOT", "Preparation restart: storage shutdown failed");
    }
#endif
    if (!cablePreparation) {
      LOG_INF("BOOT", "Preparation restart: nothing to prepare, returning to sleep");
      powerManager.startDeepSleep(gpio);
      return;
    }
    LOG_INF("BOOT", "Preparation restart: preparing books");
  } else
    switch (wakeupReason) {
      case HalGPIO::WakeupReason::PowerButton:
        break;
      case HalGPIO::WakeupReason::AfterUSBPower:
        if (pending_firmware_boot::pending()) break;  // First boot must not go back to sleep before verification.
#if FREEINK_DEVICE_EEGO_A4
        // Native-USB resets after flashing can report POWERON. Keep A4 awake
        // so a flash or USB Drive exit cannot immediately send it back to sleep.
        LOG_INF("BOOT", "AfterUSBPower route: continuing EEGO A4 boot");
        break;
#endif
      // Some boards power up on cable insertion. Inspect the card before the
      // early USB sleep route, without opening Home or starting a reader session.
#ifndef SIMULATOR
        if (deviceSupportsChargePreparation() && Storage.begin()) {
          cablePreparation = APP_STATE.loadFromFile() && !APP_STATE.chargePreparationFolder.empty();
          if (cablePreparation) break;
          if (!Storage.shutdown()) {
            LOG_ERR("BOOT", "USB sleep storage shutdown failed");
            break;
          }
        }
#endif
        LOG_INF("BOOT", "AfterUSBPower route: returning to sleep");
#if FREEINK_DEVICE_PICCO
        // Keep the retained screen and use the normal USB sleep/wake path.
        Frontlight.begin(0, 0, false);
        putTiltSensorToSleepForDeepSleep();
        {
          // A cable-only boot reaches this path before the normal settings load.
          const bool buttonPressed = holdPiccoUsbSleep();
          if (buttonPressed) {
            usbSleepWakeToken.arm();
            ESP.restart();
            return;
          }
        }
#endif
        powerManager.startDeepSleep(gpio);
        return;
      case HalGPIO::WakeupReason::AfterFlash:
        // After flashing, just proceed to boot
        LOG_INF("BOOT", "AfterFlash route: continuing boot");
        break;
      case HalGPIO::WakeupReason::Other:
      default:
        LOG_INF("BOOT", "Other wake route: continuing boot");
        break;
    }

  // SD Card Initialization
  // We need 6 open files concurrently when parsing a new chapter
  if (!cablePreparation && !Storage.begin()) {
    auto description = StrId::STR_SD_START_FAILED;
#ifndef SIMULATOR
    switch (Storage.startupError()) {
      case HalStorage::StartupError::CardNotDetected:
      case HalStorage::StartupError::CardCommunicationFailure:
        description = StrId::STR_SD_NO_RESPONSE;
        break;
      case HalStorage::StartupError::VolumeMountFailed:
        description = StrId::STR_SD_MOUNT_FAILED;
        break;
      default:
        break;
    }
#endif
    LOG_ERR("MAIN", "SD card initialization failed: %s", I18n::getInstance().get(description));
    setupDisplayAndFonts(isSilentReboot, false, useReaderRenderStack, recoveryFirmwareMode);
    activityManager.goToFullScreenMessage(StrId::STR_SD_START_ERROR, description);
    // An unmounted card cannot demonstrate a usable reader or recovery picker.
    // Keep a managed slot pending; proprietary loaders without OTA states are untouched.
    return;
  }
  if (recoveryFirmwareMode) {
    // Recovery needs a readable card, not a writable data folder,
    // SD fonts, saved settings, or a completed reader session.
    isolatedBoot = true;
    Frontlight.begin(0, 0, false);
    setupDisplayAndFonts(false, false, true, /*builtInUiOnly=*/true);
    ButtonNavigator::setMappedInputManager(mappedInputManager);
    auto picker = makeUniqueNoThrow<SdFirmwareUpdateActivity>(renderer, mappedInputManager, true);
    if (picker) {
      activityManager.replaceActivity(std::move(picker));
    } else {
      // Do not allocate a second activity on an already exhausted heap.
      GUI.drawPopup(renderer, tr(STR_MEMORY_ERROR));
    }
    finishBootInput();
    return;
  }
  if (!Storage.ensureDirectoryExists("/.crosspoint")) {
    LOG_ERR("BOOT", "Cannot create storage folder");
    setupDisplayAndFonts(false, false, false);
    activityManager.goToFullScreenMessage(StrId::STR_SD_START_ERROR, StrId::STR_SD_START_FAILED);
    return;
  }
  if (!FilePublication::recoverAtBoot()) LOG_ERR("MAIN", "Interrupted SD transfer needs recovery");
  logBootHeap("storage ready");
  display.startBegin();

  HalSystem::checkPanic();

  if (!PluginBundle::recoverPending()) LOG_ERR("PLUG", "Plugin install recovery pending");
  // I2C light capabilities must be known before settings validate saved gestures.
  // Apply brightness and wake policy only after the saved settings are loaded.
  Frontlight.initializeHardware();
  SETTINGS.loadFromFile();
#if FREEINK_DEVICE_LILYGO
  if (t5SafeModeBoot) {
    // Session-only: saveToFile() writes the saved value, never this override.
    SETTINGS.safeModeSavedPluginsEnabled = SETTINGS.pluginsEnabled;
    SETTINGS.pluginsEnabled = 0;
  }
#endif
#if FREEINK_DEVICE_METALIO_EINK4_PLUS
  HalPanelVcom::setMv(SETTINGS.panelVcomTargetMv());
  // The factory's panel record is read once, in the background (the Bluetooth
  // audio chip takes a second or two); syncPanelVcom() stores the answer.
  if (SETTINGS.panelVcomRecordMv == CrossPointSettings::PANEL_VCOM_RECORD_UNREAD) HalPanelVcom::startRecordRead();
#endif
#if FREEINK_DEVICE_EEGO_A4
  // Up + Down resets EEGO, so every boot must restore touch as the recovery path.
  SETTINGS.disableReaderTouchscreen = 0;
#endif
  pluginevents::refreshSubscriptions();
  Storage.installDateTimeCallback(&SETTINGS.clockUtcOffsetQ);
  APP_STATE.loadFromFile();
#ifdef SIMULATOR
  prepareSimulatorSmokeState();
#endif
  mirrorWakeShortPressToNvs();
  // Needs SETTINGS for the clock's UTC offset, so it cannot run any earlier.
  BatteryDiagnosticLog::record(BatteryDiagnosticLog::Event::Wake, BoardConfig::ACTIVE.name,
                               wakeupRouteName(wakeupReason));
  const bool isSleepWake = wakeupReason == HalGPIO::WakeupReason::PowerButton;
  I18N.begin(SETTINGS.languageCode, SETTINGS.languageCacheGeneration);
  HyphenationPackStore::begin();
  // Normal boot store deferral adapted from Sichroteph/YACP commit
  // 20af8aee8d3e1d560456753b08d1f52e5488621f (MIT). Accessors load these
  // stores when Home, reader bookkeeping, or sync actually need them.
  if (isNetworkResume) {
    if (snapshotTarget == static_cast<uint32_t>(NetworkBootTarget::KOREADER_SYNC) ||
        snapshotTarget == static_cast<uint32_t>(NetworkBootTarget::KOREADER_AUTH) ||
        snapshotTarget == static_cast<uint32_t>(NetworkBootTarget::FILE_TRANSFER)) {
      KOREADER_STORE.loadFromFile();
    }
  } else if (isSleepWake && (rawResetReason == ESP_RST_DEEPSLEEP || usbSleepWake)) {
    // The power-button route can also be used on cold boot. Only defer after
    // actual sleep; dictionary lookups and the selector still validate files.
    LOG_INF("BOOT", "Deferring dictionary validation on wake");
  } else {
    Dictionary::isValidDictionary();
  }
  UITheme::getInstance().reload();
  ButtonNavigator::setMappedInputManager(mappedInputManager);
  logBootHeap("boot state ready");
  // Silent restarts are invisible recovery steps, so they always retain the
  // current light state rather than applying wake or schedule policy.
  const bool wasLightOnBeforeSleep =
      isSilentReboot && isValidSilentTarget && hasRestartFrontlight ? restartFrontlightOn : SETTINGS.frontlightOn != 0;
  const bool preserveLightAcrossRestart = FrontlightSchedule::shouldPreserveLightAcrossRestart(isSilentReboot);
  const auto scheduleNow = trustedtime::wallNow();
  const auto light = lightBoundary(scheduleNow);
  lightBoundaryKey = light.key;
  const bool restoreLightOn = FrontlightSchedule::lightOnAtBoot(
      preserveLightAcrossRestart, SETTINGS.frontlightRestoreOnWake != 0, wasLightOnBeforeSleep, light);
  if (!isSilentReboot && !cablePreparation && light.key != 0) SETTINGS.frontlightOn = restoreLightOn ? 1 : 0;
  LOG_DBG("LIGHT", "Frontlight boot state: %s (silent=%d)", restoreLightOn ? "on" : "off", isSilentReboot ? 1 : 0);
  Frontlight.begin(SETTINGS.frontlightBrightness, SETTINGS.frontlightWarmth, restoreLightOn && !cablePreparation);
  if (cablePreparation) {
    setupDisplayAndFonts(true, true, true);
    SleepRequest request{.trigger = preparationRestart ? SleepTrigger::PreparationRestart : SleepTrigger::CableBoot};
    request.sleptOnTimeout = preparationRestartFromTimeout;
#if FREEINK_DEVICE_PICCO
    request.hasSavedPage = Storage.exists(SLEEP_FRAME_FILE) && loadSleepFrameBuffer(/*consume=*/false);
#endif
    sleepWithChargingPreparation(request);
    return;
  }

  darkWakePending = !isSilentReboot;
  applyDarkModeSchedule(/*atBoot=*/true, scheduleNow);
  LOG_DBG("MAIN", "Starting CrossInk version %s", AppVersion::version());
  logMemoryStats("Boot");

  // Resolve the single boot-presentation decision. Skipping the splash also
  // skips the panel-clearing pass and the X3 initial-full-sync arming (see
  // HalDisplay::begin), so the first paint is FAST_REFRESH (~500ms) over the
  // retained frame and input dispatches against a visible UI.
  if (APP_STATE.quickLockResumePending) {
    // A timeout wake starts an unlocked session. Keep this separate from the
    // persisted short Power-button wake policy used before settings load.
    APP_STATE.quickLockResumePending = false;
    APP_STATE.quickLockRestoreFrontlight = false;
    APP_STATE.saveToFile();
  }
  // A boot-screen folder or an explicitly selected BMP opts a reader into
  // seeing its boot image after a power-button wake as well as a cold boot.
  // Without either, retain the fast splashless resume path.
  bool hasBootScreenDirectory = false;
  bool hasPinnedBootScreen = false;
  if (SETTINGS.customBootscreenEnabled && isSleepWake && !APP_STATE.showBootScreen) {
    std::string bootScreenDirectory;
    hasBootScreenDirectory = ImageFolderIndex::resolveBootScreenDirectory(bootScreenDirectory);
    hasPinnedBootScreen = !APP_STATE.favoriteBootImagePath.empty() &&
                          FsHelpers::hasBmpExtension(APP_STATE.favoriteBootImagePath) &&
                          Storage.exists(APP_STATE.favoriteBootImagePath.c_str());
  }
  const bool skipSplashOnWake =
      isSleepWake && !APP_STATE.showBootScreen && !hasBootScreenDirectory && !hasPinnedBootScreen;
  const BootResume resume = isNetworkResume    ? BootResume::Network
                            : isSilentReboot   ? BootResume::Silent
                            : skipSplashOnWake ? BootResume::SplashlessWake
                                               : BootResume::Splash;
  bool isUc8279X3 = false;
#ifndef SIMULATOR
  isUc8279X3 = gpio.deviceIsX3() && BoardConfig::ACTIVE.board == BoardConfig::Board::XteinkX3Uc8279;
#endif
  const bool hasValidSleepFrame = resume == BootResume::SplashlessWake && isUc8279X3 && preflightSleepFrameBuffer();
  const bool shouldRestoreSleepFrame =
      resume == BootResume::SplashlessWake && (isUc8279X3 ? hasValidSleepFrame : Storage.exists(SLEEP_FRAME_FILE));
  bool allowFastInitialReaderRefresh = false;
  bool x4WakeCanFastPaint = false;
  bool x3WakeNeedsRefresh = false;
  // A retained page is useful opening feedback even when a fast refresh is unavailable.
  bool quickResumeFrameVisible = false;

  setupDisplayAndFonts(SleepWakePolicy::shouldInitializeSeamlessly(resume, isUc8279X3, hasValidSleepFrame),
                       resume != BootResume::Network, useReaderRenderStack);
  logBootHeap("display and font resolver ready");

  switch (resume) {
    case BootResume::Silent:
      // Splash skipped: the routing block below picks the target activity; the
      // panel keeps showing the pre-reboot popup until that first paint lands.
      break;
    case BootResume::Network:
      LOG_INF("BOOT", "Minimal network boot ready: target=%lu free=%u maxAlloc=%u",
              static_cast<unsigned long>(snapshotTarget), ESP.getFreeHeap(), ESP.getMaxAllocHeap());
      break;
    case BootResume::SplashlessWake:
      // Like upstream, clean the first Home paint unless a saved frame restores
      // the controller baseline or the recovery below already clears the panel.
      x3WakeNeedsRefresh = gpio.deviceIsX3();
      // One-shot flag: re-arm the splash for the next ordinary boot. Save
      // before any painting so a hang in the blocking paint path can't strand
      // us in a splashless-with-no-frame loop on the next boot.
      APP_STATE.showBootScreen = true;
      APP_STATE.saveToFile();
      if (shouldRestoreSleepFrame && loadSleepFrameBuffer()) {
        quickResumeFrameVisible = true;
        if (gpio.deviceIsX3()) {
          // begin() clears the X3 controller RAM. Restore the saved frame as
          // the baseline for the first reader paint without refreshing the panel.
          renderer.cleanupGrayscaleWithFrameBuffer();
          allowFastInitialReaderRefresh = true;
          x3WakeNeedsRefresh = false;
        }
#ifndef SIMULATOR
        else if (display.restoreVisibleFrame()) {
          // Quick Resume left this exact frame on the glass. Rebuild the panel's
          // old-image plane so the first Home/reader paint only drives changed
          // pixels, including removal of the sleep moon.
          allowFastInitialReaderRefresh = true;
          x4WakeCanFastPaint = true;
        }
#endif
      } else if (isUc8279X3 && hasValidSleepFrame) {
        // The frame passed the size preflight but could not be read after display
        // setup. Do one clean, device-specific recovery rather than painting
        // differentially against an invalid controller baseline.
        LOG_ERR("BOOT", "Quick Resume frame load failed; rebuilding UC8279 X3 display baseline");
        Storage.remove(SLEEP_FRAME_FILE);
        renderer.clearScreen();
        renderer.displayBuffer(HalDisplay::HALF_REFRESH);
        x3WakeNeedsRefresh = false;
      } else if (shouldClearX4WakeGhosting() && SETTINGS.fadingFix != 0) {
        LOG_INF("BOOT", "X4 wake: clearing retained sleep image with half refresh");
        renderer.clearScreen();
        renderer.displayBuffer(HalDisplay::HALF_REFRESH);
        // The explicit HALF refresh above has already established a clean panel
        // baseline, so the reader's first page can use its fast initial cycle
        // instead of repeating the cleanup waveform.
        allowFastInitialReaderRefresh = true;
        x4WakeCanFastPaint = true;
      }
      break;
    case BootResume::Splash:
      activityManager.goToBoot();
      break;
  }

  if (pending_firmware_boot::pending()) {
    // A first boot must demonstrate a usable navigator. Don't mutate the saved
    // reader position or silently reboot through a book/network resume first.
    activityManager.goHome();
  } else if (rebootedFromPanic) {
    // If we rebooted from a panic, go to crash report screen to show the panic info
    activityManager.goToCrashReport();
  } else if (resume == BootResume::Network) {
    bool launched = false;
    switch (static_cast<NetworkBootTarget>(snapshotTarget)) {
      case NetworkBootTarget::OTA: {
        auto otaActivity = makeUniqueNoThrow<OtaUpdateActivity>(renderer, mappedInputManager);
        if (otaActivity) {
          activityManager.replaceActivity(std::move(otaActivity));
          launched = true;
        } else {
          LOG_ERR("MAIN", "OOM: OTA activity after minimal boot (free=%u maxAlloc=%u)", ESP.getFreeHeap(),
                  ESP.getMaxAllocHeap());
        }
        break;
      }
      case NetworkBootTarget::OPDS:
        launched = activityManager.goToOpdsServer(snapshotPayload, true);
        break;
      case NetworkBootTarget::PLUGINS:
        launched = activityManager.goToPlugins(true);
        break;
      case NetworkBootTarget::KOREADER_SYNC:
        launched = startGlobalSyncProgress(true, decodeKOReaderSyncOrientation(snapshotPayload));
        break;
      case NetworkBootTarget::KOREADER_AUTH: {
        const auto mode =
            snapshotPayload == 1 ? KOReaderAuthActivity::Mode::SIGN_UP : KOReaderAuthActivity::Mode::AUTHENTICATE;
        auto authActivity = makeUniqueNoThrow<KOReaderAuthActivity>(renderer, mappedInputManager, mode);
        if (authActivity) {
          activityManager.replaceActivity(std::move(authActivity));
          launched = true;
        } else {
          LOG_ERR("MAIN", "OOM: KOReader auth activity after minimal boot (free=%u maxAlloc=%u)", ESP.getFreeHeap(),
                  ESP.getMaxAllocHeap());
        }
        break;
      }
      case NetworkBootTarget::FILE_TRANSFER:
        launched = activityManager.resumeFileTransferFromNetworkBoot(snapshotPayload);
        break;
      case NetworkBootTarget::DOWNLOAD_ASSETS: {
        if (!AssetDownloadActivity::validBootPayload(snapshotPayload)) break;
        auto assets = makeUniqueNoThrow<AssetDownloadActivity>(renderer, mappedInputManager, snapshotPayload);
        if (assets) {
          activityManager.replaceActivity(std::move(assets));
          launched = true;
        } else {
          LOG_ERR("MAIN", "OOM: asset downloads after minimal boot");
        }
        break;
      }
      case NetworkBootTarget::MANAGE_FONTS: {
        auto fontsActivity = makeUniqueNoThrow<FontDownloadActivity>(renderer, mappedInputManager);
        if (fontsActivity) {
          activityManager.replaceActivity(std::move(fontsActivity));
          launched = true;
        } else {
          LOG_ERR("MAIN", "OOM: Manage Fonts activity after minimal boot (free=%u maxAlloc=%u)", ESP.getFreeHeap(),
                  ESP.getMaxAllocHeap());
        }
        break;
      }
      case NetworkBootTarget::BUGOUT_UPDATE: {
#if INKMUX_BUGOUT
        auto update = makeUniqueNoThrow<BugoutUpdateActivity>(renderer, mappedInputManager);
        if (update) {
          activityManager.replaceActivity(std::move(update));
          launched = true;
        } else {
          LOG_ERR("MAIN", "OOM: Bugout update after minimal boot");
        }
#endif
        break;
      }
      case NetworkBootTarget::ASK_MINI: {
        auto ask = makeUniqueNoThrow<AskMiniActivity>(renderer, mappedInputManager, AskMiniActivity::Mode::Network,
                                                      snapshotPayload);
        if (ask) {
          activityManager.replaceActivity(std::move(ask));
          launched = true;
        } else {
          LOG_ERR("MAIN", "OOM: Ask Mini after minimal boot");
        }
        break;
      }
    }
    if (!launched) {
      LOG_ERR("MAIN", "Minimal network boot target failed; returning home");
      silentRestart();
    }
  } else if (resume == BootResume::Silent && snapshotTarget == SILENT_REBOOT_TARGET_HOME &&
             APP_STATE.pendingOverlayResume.returnsToBookList()) {
    if (APP_STATE.pendingOverlayResume.origin == PendingOverlayOrigin::Library) {
      activityManager.goToLibrary();
    } else {
      activityManager.goToFileBrowser(APP_STATE.pendingOverlayResume.fileBrowserPath);
    }
  } else if (resume == BootResume::Silent && snapshotTarget == SILENT_REBOOT_TARGET_READER &&
             !APP_STATE.openEpubPath.empty()) {
    activityManager.goToReader(APP_STATE.openEpubPath, false, false, cleanImageBaseOnEntry);
  } else if (resume == BootResume::Silent) {
    // target == home (or reader with no open book): land on home — don't fall
    // through to the sleep-wake "resume reader" logic, which fires on stale
    // openEpubPath + lastSleepFromReader from a prior session.
    // X4's HALF refresh is the same single-pass clean transition already used
    // by network screens. Keep X3's existing full refresh behavior unchanged.
    const auto homeRefreshMode = gpio.deviceIsX3() ? HalDisplay::FULL_REFRESH : HalDisplay::HALF_REFRESH;
    activityManager.goHome(HomeMenuItem::NONE, homeRefreshMode);
  } else if (T5_SAFE_MODE_BOOT || APP_STATE.openEpubPath.empty() || !APP_STATE.lastSleepFromReader ||
             mappedInputManager.isPressed(MappedInputManager::Button::Back) || APP_STATE.readerActivityLoadCount > 0) {
    // Boot to home screen if no book is open, last sleep was not from reader, back button is held, or reader activity
    // crashed (indicated by readerActivityLoadCount > 0)
    // Use the first Home paint to clean any retained sleep image without a restored baseline.
    const auto homeRefreshMode = x3WakeNeedsRefresh || (resume == BootResume::SplashlessWake &&
                                                        shouldClearX4WakeGhosting() && !x4WakeCanFastPaint)
                                     ? HalDisplay::HALF_REFRESH
                                     : HalDisplay::FAST_REFRESH;
    activityManager.goHome(HomeMenuItem::NONE, homeRefreshMode);
  } else {
    // Clear app state to avoid getting into a boot loop if the epub doesn't load
    const auto path = APP_STATE.openEpubPath;
    APP_STATE.openEpubPath = "";
    APP_STATE.readerActivityLoadCount++;
    APP_STATE.saveToFile();
    // Keep a restored Quick Resume page intact; otherwise use the normal loading delay.
    const auto notice = quickResumeFrameVisible ? ReaderOpeningNotice::Disabled : ReaderOpeningNotice::Delayed;
    activityManager.goToReader(path, false, allowFastInitialReaderRefresh, false, notice);
  }

  if (T5_SAFE_MODE_BOOT) activityManager.requestSafeModePrompt();

  if (resume == BootResume::Silent || resume == BootResume::Network) {
    // Block until the first paint physically completes. refreshDisplay()
    // waits on the panel BUSY pin so when this returns the user can see the
    // new activity. Without the wait, an edge captured by gpio.update()
    // during boot dispatches against an invisible Home and the default
    // selectorIndex=0 opens the most-recent book.
    activityManager.requestUpdateAndWait();
    // Absorb any button held at this point into currentState as a non-edge:
    // two gpio.update() calls separated by > InputManager's 5ms debounce
    // transition the held bit through lastDebounceTime into currentState
    // without setting pressedEvents, so the first loop()'s own gpio.update()
    // sees state == currentState and emits nothing.
    gpio.update();
    delay(10);
    gpio.update();
  }

  finishBootInput();
  allowSleepAt = millis() + 2000;
}

#if FREEINK_DEVICE_PICCO
static bool handleSlideSwitch() {
  if (!gpio.hasToggleSwitch() || !piccoSlideSwitch.update(gpio.isToggleSwitchOn())) return false;
  switch (static_cast<CrossPointSettings::SlideSwitchAction>(SETTINGS.slideSwitchAction)) {
    case CrossPointSettings::SlideSwitchAction::Light:
      if (!Frontlight.present()) return false;
      Frontlight.setOn(!Frontlight.isOn());
      SETTINGS.frontlightOn = Frontlight.isOn();
      break;
    case CrossPointSettings::SlideSwitchAction::NightMode:
      SETTINGS.screenInverted = SETTINGS.screenInverted ? 0 : 1;
      break;
    case CrossPointSettings::SlideSwitchAction::TouchControls:
      SETTINGS.disableReaderTouchscreen = SETTINGS.disableReaderTouchscreen ? 0 : 1;
      break;
    case CrossPointSettings::SlideSwitchAction::TiltPageTurn:
      if (!halTiltSensor.isAvailable()) return false;
      SETTINGS.tiltPageTurn = SETTINGS.tiltPageTurn == CrossPointSettings::TILT_OFF ? CrossPointSettings::TILT_ON
                                                                                    : CrossPointSettings::TILT_OFF;
      halTiltSensor.clearPendingEvents();
      break;
    default:
      LOG_ERR("SWITCH", "Unknown slide switch action");
      return false;
  }
  activityManager.persistGlobalSettings();
  activityManager.requestUpdate();
  return true;
}
#endif

// Adapted from Justin Mitchell, CrossPoint #4494. The A4 driver keeps panel
// power on for 500 ms after a completed refresh, regardless of input activity.
static void idleDisplayWhileAwake() {
#if FREEINK_DEVICE_EEGO_A4
  RenderLock lock(RenderLock::Mode::Try);
  if (lock.ownsLock()) display.controllerIdle();
#endif
}

#if FREEINK_DEVICE_METALIO_EINK4_PLUS
// Keeps the panel supply on the Panel Voltage setting, and stores the factory's
// panel record once the background read started in setup() has an answer. A
// chip that did not answer is asked again at the next boot.
void syncPanelVcom() {
  if (SETTINGS.panelVcomRecordMv == CrossPointSettings::PANEL_VCOM_RECORD_UNREAD) {
    uint16_t recordMv = 0;
    const auto state = HalPanelVcom::recordState(&recordMv);
    const bool found = state == HalPanelVcom::RecordState::Found;
    if (found || state == HalPanelVcom::RecordState::NoRecord) {
      SETTINGS.panelVcomRecordMv = found ? recordMv : CrossPointSettings::PANEL_VCOM_RECORD_NONE;
      if (!SETTINGS.saveToFile()) LOG_ERR("VCOM", "Could not save the factory panel record");
    }
  }
  HalPanelVcom::setMv(SETTINGS.panelVcomTargetMv());
}
#endif

static bool buttonOrTouchActivity() {
#if CROSSINK_APP_CAP_TOUCH
  if (gpio.wasTouchActivity()) return true;
#endif
  return gpio.wasAnyPressed() || gpio.wasAnyReleased();
}

// Firmware recovery runs before normal stores are loaded.
// Sleep must not publish default reader settings or state on these paths.
static void loopIsolatedBoot() {
  static unsigned long lastInteraction = millis();
  mappedInputManager.update();
  const bool busy = activityManager.preventAutoSleep();
  if (buttonOrTouchActivity() || busy) lastInteraction = millis();
  const auto timeout = SETTINGS.getSleepTimeoutMs();
  auto powerAction = CrossPointSettings::IGNORE;
  if (powerButtonReleasedSinceWake) {
    powerAction = getPowerButtonAction();
  } else if (!gpio.isPressed(HalGPIO::BTN_POWER)) {
    powerButtonReleasedSinceWake = true;
  }
  if (powerAction == CrossPointSettings::SLEEP || powerAction == CrossPointSettings::SLEEP_ONLY ||
      (timeout && millis() - lastInteraction >= timeout)) {
    RenderLock lock;
    GUI.drawPopup(renderer, tr(STR_SLEEPING));
    if (stopStorageForSleep()) {
#ifndef SIMULATOR
      gpio.stopButtonCapture();
#endif
      LOG_INF("BOOT", "Sleeping from isolated startup screen");
      Frontlight.setOutputSuspended(true);
      putTiltSensorToSleepForDeepSleep();
      display.deepSleep();
      powerManager.startDeepSleep(gpio);
    } else {
      LOG_ERR("BOOT", "Could not stop storage for sleep");
      activityManager.requestUpdate(true);
    }
    lastInteraction = millis();
    return;
  }
  activityManager.loop(/*isolatedInput=*/true);
  if (busy) lastInteraction = millis();  // A foreground copy may take minutes.
  idleDisplayWhileAwake();
  delay(10);
}

void loop() {
  if (isolatedBoot) {
    loopIsolatedBoot();
    return;
  }
  static unsigned long maxLoopDuration = 0;
  const unsigned long loopStartTime = millis();
  static unsigned long lastMemPrint = 0;

#ifndef SIMULATOR
  // The main task owns calibration. Exclude render-task battery/clock reads
  // during each short SDK step without blocking input behind a busy renderer.
  static bool checkBatteryCapacity = true;
  static bool batteryCalibrationStarted = false;
  if (checkBatteryCapacity) {
    RenderLock lock(RenderLock::Mode::Try);
    if (lock.ownsLock()) {
      checkBatteryCapacity = powerManager.updateBatteryCalibration();
      if (!checkBatteryCapacity && batteryCalibrationStarted) activityManager.requestUpdate();
      batteryCalibrationStarted = checkBatteryCapacity;
    }
  }
#endif

  // Keep release suppression in the mapped-input layer in sync with every
  // hardware input frame. A shortcut may open an activity that never queries
  // the originating button, so its one-shot release guard must still expire.
  mappedInputManager.update();
#ifdef SIMULATOR
  simulatorHomeKeyInput.update();
#elif FREEINK_DEVICE_LILYGO
  trackT5HomeKeyPress();
#endif
  if (activityManager.requiresExclusiveStorageLoop()) {
    // USB Drive owns the USB PHY and raw SD card. Keep the normal serial
    // transfer handler suspended with the other filesystem users.
    activityManager.loop();
    idleDisplayWhileAwake();
#ifdef SIMULATOR
    // Let storage-handoff smoke checks advance while normal app work is paused.
    runSimulatorSmokeTestTick();
#endif
    if (activityManager.preventAutoSleep()) {
      powerManager.setPowerSaving(false);
      delay(10);
    } else {
      // No host is active, so a slower loop is safe. The activity itself times
      // out the raw-storage handoff rather than entering deep sleep detached.
      powerManager.setPowerSaving(true);
      delay(50);
    }
    return;
  }

#if FREEINK_DEVICE_PICCO
  bool slideSwitchChanged = false;
  {
    RenderLock lock(RenderLock::Mode::Try);
    if (lock.ownsLock()) slideSwitchChanged = handleSlideSwitch();
  }
#endif
  const bool scheduleLight = FrontlightSchedule::hasCompleteWindow(
      SETTINGS.frontlightScheduleEnabled != 0, SETTINGS.frontlightScheduleStart, SETTINGS.frontlightScheduleEnd);
  if (!scheduleLight) lightBoundaryKey = 0;
  if (SETTINGS.darkModeScheduleEnabled || scheduleLight) {
    static unsigned long lastScheduleCheck = 0;
    const auto now = millis();
    if (now - lastScheduleCheck >= 5000) {
      RenderLock lock(RenderLock::Mode::Try);
      if (lock.ownsLock()) {
        lastScheduleCheck = now;
        const auto scheduleNow = trustedtime::wallNow();
        if (scheduleLight) updateScheduledLight(scheduleNow);
        applyDarkModeSchedule(/*atBoot=*/false, scheduleNow);
      }
    }
  }
  if (!buttonShortcutController.isQuickLocked()) {
    halTiltSensor.update(SETTINGS.tiltPageTurn, SETTINGS.tiltPageTurnDirection, SETTINGS.orientation,
                         activityManager.isReaderActivity(), SETTINGS.tiltSensitivity);
  }

  renderer.setFadingFix(SETTINGS.fadingFix && CrossPointSettings::fadingFixSupported());
#if FREEINK_DEVICE_METALIO_EINK4_PLUS
  syncPanelVcom();
#endif

  // ROM logging works even when Arduino Serial reports no connected listener.
  if ((Serial || FREEINK_LOG_TRANSPORT == FREEINK_LOG_TRANSPORT_ROM_PRINTF) && millis() - lastMemPrint >= 10000) {
    logMemoryStats("Periodic");
    lastMemPrint = millis();
  }

  auto serialResult = buttonShortcutController.isQuickLocked()
                          ? UsbSerialFileTransfer::ProcessResult::None
                          : UsbSerialFileTransfer::process(activityManager.isHomeActivity());
  // The screen-changing dev commands (theme, sleep preview, open) navigate away
  // from the current activity. Refuse them while it is busy (Wi-Fi, OTA, a
  // transfer, a sync, an open keyboard): the same activities keep the device
  // awake, so preventAutoSleep() is the "busy" signal.
  if ((serialResult == UsbSerialFileTransfer::ProcessResult::ThemeRequested ||
       serialResult == UsbSerialFileTransfer::ProcessResult::SleepPreviewRequested ||
       serialResult == UsbSerialFileTransfer::ProcessResult::OpenRequested) &&
      activityManager.preventAutoSleep()) {
    logSerial.printf("DEV_ERR:busy\n");
    serialResult = UsbSerialFileTransfer::ProcessResult::None;
  }
  if (serialResult == UsbSerialFileTransfer::ProcessResult::ThemeRequested) {
    // In-memory only (not saved): the next settings load restores the user's theme.
    SETTINGS.uiTheme = static_cast<uint8_t>(UsbSerialFileTransfer::requestedTheme());
    UITheme::getInstance().reload();
    activityManager.goHome();
    logSerial.printf("THEME_OK:%d\n", UsbSerialFileTransfer::requestedTheme());
  }
  if (serialResult == UsbSerialFileTransfer::ProcessResult::SleepPreviewRequested) {
    activityManager.previewSleepScreen();
    logSerial.printf("SLEEPPREVIEW_OK\n");
  }
  if (serialResult == UsbSerialFileTransfer::ProcessResult::OpenRequested) {
    const char* screen = UsbSerialFileTransfer::requestedScreen();
    logSerial.printf(openScreenForDev(screen) ? "OPEN_OK:%s\n" : "OPEN_ERR:%s\n", screen);
  }
  if (serialResult == UsbSerialFileTransfer::ProcessResult::ScreenshotRequested) {
    RenderLock lock;
    const uint32_t bufferSize = display.getBufferSize();
#if !defined(SIMULATOR) && LOG_SERIAL_HAS_TX_TIMEOUT
    // The 1 ms TX timeout keeps logging from stalling the app, but on the S3's
    // hardware USB-CDC (small FIFO) it drops most of a 64 KB frame. A host that
    // asked for the dump is reading, so allow it to drain for this one write.
    logSerial.setTxTimeoutMs(200);
#endif
    logSerial.printf("SCREENSHOT_START:%lu:%u:%u:%u\n", static_cast<unsigned long>(bufferSize),
                     static_cast<unsigned>(display.getDisplayWidth()),
                     static_cast<unsigned>(display.getDisplayHeight()),
                     static_cast<unsigned>(display.getDisplayWidthBytes()));
    uint8_t* buf = display.getFrameBuffer();
    // A stalled host can cause a short write. Only mark a complete frame.
    if (logSerial.write(buf, bufferSize) == bufferSize) {
      logSerial.printf("SCREENSHOT_END\n");
    }
#if !defined(SIMULATOR) && LOG_SERIAL_HAS_TX_TIMEOUT
    logSerial.setTxTimeoutMs(1);  // Restore the load-bearing 1 (see setup()).
#endif
  }

  // Notify the active activity before global shortcut and gesture routes consume
  // the input and skip its loop() for this frame.
  const bool userInputReceived = buttonOrTouchActivity()
#if FREEINK_DEVICE_PICCO
                                 || slideSwitchChanged
#endif
                                 || halTiltSensor.hadActivity();
  // Match upstream after all input sources have been sampled, before shortcut returns.
  idleDisplayWhileAwake();

  // Check for any user activity (button press or release) or active background work
  static unsigned long lastActivityTime = millis();
  const bool transitionWasAborted = storageTransitionAborted.exchange(false, std::memory_order_relaxed);
  if (userInputReceived || activityManager.preventAutoSleep() || transitionWasAborted ||
      serialResult == UsbSerialFileTransfer::ProcessResult::SyncActivity) {
    lastActivityTime = millis();         // Reset inactivity timer
    powerManager.setPowerSaving(false);  // Restore normal CPU frequency on user activity
  }
  if (userInputReceived) {
    activityManager.notifyUserInput();
  }

  // Let wake continue as soon as its hold has been verified. The release can
  // arrive after setup, so consume that one input frame rather than making it
  // a page turn, refresh, or other short power-button action.
  if (wakePowerReleasePending && !gpio.isPressed(HalGPIO::BTN_POWER)) {
    wakePowerReleasePending = false;
    return;
  }

  const bool modalOwnsInput = activityManager.blocksGlobalInput();

  // Keep Power + Down screenshot-only. The configurable chord below uses Up,
  // so it cannot replace or double-fire this one. The controller consumes both
  // release orders even when an open modal blocks the screenshot itself.
  // Two-key devices (LilyGo T5) have no Up key: BOOT + IO48 is the configurable
  // chord below instead, so this fixed one is skipped there.
  if (!deviceUsesTwoKeyNavigation()) {
    const bool screenshotActionBlocked = modalOwnsInput || buttonShortcutController.isQuickLocked();
    const auto screenshotChordResult = buttonShortcutController.updatePowerDown(
        gpio.isPressed(HalGPIO::BTN_POWER), gpio.isPressed(HalGPIO::BTN_DOWN), screenshotActionBlocked);
    if (screenshotChordResult.event == ButtonShortcutController::Event::Screenshot) {
      RenderLock lock;
      ScreenshotUtil::takeScreenshot(renderer);
    }
    if (screenshotChordResult.consumeInput) {
      return;
    }
  }

#if !FREEINK_DEVICE_EEGO_A4
  const bool touchscreenEscapeHatch = !modalOwnsInput && !buttonShortcutController.isQuickLocked() && gpio.hasTouch() &&
                                      SETTINGS.disableReaderTouchscreen &&
                                      (activityManager.isReaderActivity() || deviceUsesGlobalTouchscreenLock());
  const auto sideButtonShortcutResult = buttonShortcutController.updateUpDown(
      mappedInputManager.buttonSampleTime(), gpio.isPressed(HalGPIO::BTN_UP), gpio.isPressed(HalGPIO::BTN_DOWN),
      configuredSideButtonChordAction(), touchscreenEscapeHatch, modalOwnsInput);
  if (dispatchButtonShortcut(sideButtonShortcutResult) || sideButtonShortcutResult.consumeInput) {
    lastActivityTime = millis();
    return;
  }
#endif

  const bool powerPressed = gpio.isPressed(HalGPIO::BTN_POWER);
  const bool chordButtonPressed = gpio.isPressed(deviceUsesTwoKeyNavigation() ? HalGPIO::BTN_DOWN : HalGPIO::BTN_UP);
  const bool shortPowerRelease = gpio.wasReleased(HalGPIO::BTN_POWER) &&
                                 gpio.getPowerButtonHeldTime() < SETTINGS.getPowerButtonLongPressDuration();
  const bool quickLockOnShortPower =
      shortPowerRelease && SETTINGS.shortPwrBtn == CrossPointSettings::SHORT_PWRBTN::QUICK_LOCK;
  const auto shortcutResult = buttonShortcutController.update(
      mappedInputManager.buttonSampleTime(), powerPressed, chordButtonPressed, shortPowerRelease, quickLockOnShortPower,
      configuredChordAction(), modalOwnsInput);
  if (dispatchButtonShortcut(shortcutResult)) {
    lastActivityTime = millis();
    return;
  }

  if (buttonShortcutController.isQuickLocked()) {
#ifdef SIMULATOR
    // Let this regression inject the slide-switch touch lock while Quick Lock
    // is active; ordinary smoke scenarios still wait for unlocked input.
    if (std::getenv("CROSSINK_SIMULATOR_SMOKE_QUICK_LOCK_TOUCH_RECOVERY")) runSimulatorSmokeTestTick();
#endif
    const bool longPowerPressed =
        powerPressed && gpio.getPowerButtonHeldTime() >= SETTINGS.getPowerButtonLongPressDuration();
    if (buttonShortcutController.tryUnlockLongPower(mappedInputManager.buttonSampleTime(), longPowerPressed)) {
      notifyQuickLockChanged();
      lastActivityTime = millis();
      return;
    }
    if (buttonShortcutController.tryUnlockSide(
            mappedInputManager.buttonSampleTime(), mappedInputManager.isPressed(MappedInputManager::Button::Up),
            mappedInputManager.wasPressed(MappedInputManager::Button::Up),
            mappedInputManager.wasReleased(MappedInputManager::Button::Up),
            SETTINGS.sideButtonUpLong != CrossPointSettings::IGNORE,
            mappedInputManager.isPressed(MappedInputManager::Button::Down),
            mappedInputManager.wasPressed(MappedInputManager::Button::Down),
            mappedInputManager.wasReleased(MappedInputManager::Button::Down),
            SETTINGS.sideButtonDownLong != CrossPointSettings::IGNORE, ReaderUtils::SKIP_HOLD_MS)) {
      notifyQuickLockChanged();
      lastActivityTime = millis();
      return;
    }
    if (buttonShortcutController.tryUnlockFront(
            mappedInputManager.buttonSampleTime(), mappedInputManager.isPressed(MappedInputManager::Button::Left),
            mappedInputManager.wasPressed(MappedInputManager::Button::Left),
            mappedInputManager.wasReleased(MappedInputManager::Button::Left),
            mappedInputManager.isPressed(MappedInputManager::Button::Right),
            mappedInputManager.wasPressed(MappedInputManager::Button::Right),
            mappedInputManager.wasReleased(MappedInputManager::Button::Right), ReaderUtils::SKIP_HOLD_MS)) {
      mappedInputManager.suppressNextFrontRelease(MappedInputManager::Button::Left);
      mappedInputManager.suppressNextFrontRelease(MappedInputManager::Button::Right);
      notifyQuickLockChanged();
      lastActivityTime = millis();
      return;
    }
    if (handleX4ProHomeKeyQuickLockUnlock()) {
      lastActivityTime = millis();
      return;
    }
    if (activityManager.handleQuickLockUnlock(buttonShortcutController.quickLockTrigger())) {
      lastActivityTime = millis();
      return;
    }
    const unsigned long sleepTimeoutMs = SETTINGS.getSleepTimeoutMs();
    if (sleepTimeoutMs > 0 && buttonShortcutController.shouldQuickLockSleep(millis(), sleepTimeoutMs)) {
      LOG_DBG("SLP", "Quick Lock timeout triggered after %lu ms", sleepTimeoutMs);
      APP_STATE.quickLockResumePending = true;
      enterDeepSleep(true);
      // The simulator's deep sleep returns, unlike hardware. Keep its next
      // test loop from treating the marker as a real reboot resume.
#ifdef SIMULATOR
      APP_STATE.quickLockResumePending = false;
#endif
      lastActivityTime = millis();
    }
    mappedInputManager.clearInjectedReleases();
    return;
  }

  // The entire chord is consumed until both buttons are released, so the
  // Power release cannot also run its ordinary short-press action.
  if (shortcutResult.consumeInput) return;

#ifdef SIMULATOR
  if (gpio.consumeSimulatorSleepRequest()) {
    enterDeepSleep();
    lastActivityTime = millis();
    return;
  }
#endif
  // Home-key taps are consumed until their single- or double-tap action is
  // known.
  if (handleX4ProHomeKeyShortcuts()) {
    // Simulator Home-key events bypass HalGPIO's raw touch activity signal.
    activityManager.notifyUserInput();
    return;
  }

  const unsigned long sleepTimeoutMs = SETTINGS.getSleepTimeoutMs();
  if (sleepTimeoutMs > 0 && millis() - lastActivityTime >= sleepTimeoutMs) {
    LOG_DBG("SLP", "Auto-sleep triggered after %lu ms of inactivity", sleepTimeoutMs);
#if FREEINK_DEVICE_LILYGO
    // Read by the sleep park hook (setup()), the last step before deep sleep.
    t5PowerOffOnSleep = SETTINGS.sleepTimeoutAction == CrossPointSettings::TIMEOUT_ACT_POWER_OFF;
#endif
    enterDeepSleep(true);
    // This should never be hit as `enterDeepSleep` calls esp_deep_sleep_start
    // In the simulator, deep sleep is a no-op and returns — reset the timer so
    // the main loop does not immediately re-trigger auto-sleep.
    lastActivityTime = millis();
    return;
  }

  // Do not feed the wake gesture into getPowerButtonAction(). In particular,
  // the release edge can otherwise run the configured short/long Power action
  // in the same loop that arms the post-wake guard.
  if (!powerButtonReleasedSinceWake) {
    if (!gpio.isPressed(HalGPIO::BTN_POWER)) {
      powerButtonReleasedSinceWake = true;
    }
  } else if (millis() >= allowSleepAt) {
    const auto powerAction = getPowerButtonAction();
    const auto* inputActivity = activityManager.inputActivity();
    // Menus that request Power-as-Confirm own reader-only Power actions.
    // Keep actions that are available outside the reader (e.g. sleep) global.
    const bool menuOwnsReaderPower = inputActivity && inputActivity->isBookReaderActivity() &&
                                     inputActivity->allowPowerAsConfirmInReaderMode() &&
                                     !isGlobalPowerButtonAction(powerAction);
    if (powerAction == CrossPointSettings::SHORT_PWRBTN::QUICK_LOCK) {
      const bool longPower = gpio.getPowerButtonHeldTime() >= SETTINGS.getPowerButtonLongPressDuration();
      if (handleGlobalPowerButtonAction(powerAction,
                                        longPower ? QuickLockTrigger::LongPower : QuickLockTrigger::ShortPower)) {
        lastActivityTime = millis();
        return;
      }
    } else if (!menuOwnsReaderPower && dispatchShortcutAction(powerAction)) {
      lastActivityTime = millis();
      return;
    }
  }

  // Refresh the battery icon when USB is plugged or unplugged.
  // Placed after sleep guards so we never queue a render that won't be processed.
  if (gpio.wasUsbStateChanged()) {
    activityManager.requestUpdate();
  }

  // While on external power the percent climbs with no user interaction to
  // repaint it (gauge boards like the X4 Pro report SoC continuously), so poll
  // for a change once a minute. Off-charger the percent moves too slowly to
  // justify unsolicited e-ink refreshes.
#ifdef SIMULATOR
  const bool usbConnected = gpio.isUsbConnected();
#else
  const bool usbConnected = gpio.isUsbConnectedCached();
#endif
  if (usbConnected) {
    static unsigned long lastBatteryPollTime = 0UL;
    static uint16_t lastBatteryPercent = 0xFFFF;
    if (millis() - lastBatteryPollTime >= 60000UL) {
      lastBatteryPollTime = millis();
      const uint16_t percent = powerManager.getBatteryPercentage();
      if (lastBatteryPercent != 0xFFFF && percent != lastBatteryPercent) {
        activityManager.requestUpdate();
      }
      lastBatteryPercent = percent;
#if FREEINK_DEVICE_PICCO && CROSSINK_BATTERY_DIAG_LOG
      if (BatteryDiagnosticLog::enabled()) BatteryDiagnosticLog::pollChargeComplete(BoardConfig::ACTIVE.name);
#endif
    }
#if FREEINK_DEVICE_PICCO && CROSSINK_BATTERY_DIAG_LOG
  } else {
    BatteryDiagnosticLog::noteUsbDisconnected();
#endif
  }

  // Background delivery must not hold up text entry or wait for a screen
  // refresh after input was sampled: a stale touch-down can become a false hold.
  if (!activityManager.isReaderActivity() && !activityManager.hasActivityNamed("KeyboardEntry")) {
    RenderLock lock(RenderLock::Mode::Try);
    if (lock.ownsLock()) pluginevents::pollOnline();
  }
  const unsigned long activityStartTime = millis();
  activityManager.loop();
#if CROSSINK_APP_CAP_TOUCH
  // A delayed Home event is valid for this activity dispatch only. If an
  // unrelated gesture took priority, do not carry it into the next activity.
  mappedInputManager.clearDeferredHomeGesture();
#endif
  const unsigned long activityDuration = millis() - activityStartTime;
  // A blocking activity (for example an OPDS download) is not idle time.
  lastActivityTime += activityDuration;

#ifdef SIMULATOR
  runSimulatorSmokeTestTick();
#endif

  const unsigned long loopDuration = millis() - loopStartTime;
  if (loopDuration > maxLoopDuration) {
    maxLoopDuration = loopDuration;
    if (maxLoopDuration > 50) {
      LOG_DBG("LOOP", "New max loop duration: %lu ms (activity: %lu ms)", maxLoopDuration, activityDuration);
      (void)activityDuration;
    }
  }

  // Add delay at the end of the loop to prevent tight spinning
  // When an activity requests skip loop delay (e.g., webserver running), use yield() for faster response
  // Otherwise, use longer delay to save power
  const auto waitForInput = [](const uint32_t timeoutMs) {
#ifdef SIMULATOR
    delay(timeoutMs);
#else
    // Wake before decoding/debouncing input, without raising the idle clock
    // or running the whole main loop more often while the device is untouched.
    if (gpio.waitForInput(timeoutMs)) powerManager.setPowerSaving(false);
#endif
  };
  const uint8_t inputPollDelayMs = activityManager.inputPollDelayMs();
  bool skipLoopDelay = false;
  {
    // Reader scheduling inspects state also owned by the render task. Never wait
    // here: the input loop must stay available while a page is being rendered.
    RenderLock lock(RenderLock::Mode::Try);
    if (!lock.ownsLock()) {
      // Continue polling at the activity's rate while its screen is drawn.
      waitForInput(inputPollDelayMs);
      return;
    }
    skipLoopDelay = activityManager.skipLoopDelay();
  }
  if (skipLoopDelay) {
    powerManager.setPowerSaving(false);  // Make sure we're at full performance when skipLoopDelay is requested
    yield();                             // Give FreeRTOS a chance to run tasks, but return immediately
  } else {
    if (millis() - lastActivityTime >= HalPowerManager::IDLE_POWER_SAVING_MS) {
      // If we've been inactive for a while, increase the delay to save power
      powerManager.setPowerSaving(true);  // Lower CPU frequency after extended inactivity
#if FREEINK_DEVICE_EEGO_A4
      // The A4's GSLX680 is polled, not an input-wake source. A short
      // capacitive Home tap can start and end inside the normal 50 ms wait.
      waitForInput(16);
#else
      waitForInput(50);
#endif
    } else {
      // Short delay to prevent tight loop while still being responsive
      waitForInput(inputPollDelayMs);
    }
  }
}
