#include <BatteryMonitor.h>
#include <BoardConfig.h>
#include <HalGPIO.h>
#include <Logging.h>
#include <PowerManager.h>
#include <Preferences.h>
#include <SPI.h>
#include <XteinkDetect.h>
#include <esp_sleep.h>

#include <algorithm>
#include <atomic>

#include "InputWake.h"

#if FREEINK_MCU_S3 || FREEINK_DEVICE_X3
#include <soc/usb_serial_jtag_reg.h>
#endif

#if FREEINK_DEVICE_X4PRO && !ARDUINO_USB_MODE
extern "C" bool tud_mounted(void);
#endif

// Global HalGPIO instance
HalGPIO gpio;

namespace {
constexpr unsigned long BUTTON_DEBOUNCE_REPOLL_MS = 6;
// Poll cadence adapted from Sichroteph/YACP commit
// 6d1f10f4bae52d282a088f9b2e45aaac96da8377 (MIT).
constexpr unsigned long X3_USB_POLL_MS = 1000;

// The X3-vs-X4 fingerprint (freeink::detectXteinkVerdict) only makes sense on
// Xteink hardware; other boards keep their compile-time BoardConfig profile.
#if FREEINK_DEVICE_X4 || FREEINK_DEVICE_X3
constexpr char HW_NAMESPACE[] = "cphw";
constexpr char NVS_KEY_DEV_OVERRIDE[] = "dev_ovr";  // 0=auto, 1=x4, 2=x3
constexpr char NVS_KEY_DEV_CACHED[] = "dev_det";    // 0=unknown, 1=x4, 2=x3

enum class NvsDeviceValue : uint8_t { Unknown = 0, X4 = 1, X3 = 2 };

NvsDeviceValue readNvsDeviceValue(const char* key, NvsDeviceValue defaultValue) {
  Preferences prefs;
  if (!prefs.begin(HW_NAMESPACE, true)) {
    return defaultValue;
  }
  const uint8_t raw = prefs.getUChar(key, static_cast<uint8_t>(defaultValue));
  prefs.end();
  if (raw > static_cast<uint8_t>(NvsDeviceValue::X3)) {
    return defaultValue;
  }
  return static_cast<NvsDeviceValue>(raw);
}

void writeNvsDeviceValue(const char* key, NvsDeviceValue value) {
  Preferences prefs;
  if (!prefs.begin(HW_NAMESPACE, false)) {
    return;
  }
  prefs.putUChar(key, static_cast<uint8_t>(value));
  prefs.end();
}

HalGPIO::DeviceType nvsToDeviceType(NvsDeviceValue value) {
  return value == NvsDeviceValue::X3 ? HalGPIO::DeviceType::X3 : HalGPIO::DeviceType::X4;
}

HalGPIO::DeviceType detectDeviceTypeWithFingerprint() {
  // Explicit override for recovery/support:
  // 0 = auto, 1 = force X4, 2 = force X3
  const NvsDeviceValue overrideValue = readNvsDeviceValue(NVS_KEY_DEV_OVERRIDE, NvsDeviceValue::Unknown);
  if (overrideValue == NvsDeviceValue::X3 || overrideValue == NvsDeviceValue::X4) {
    LOG_INF("HW", "Device override active: %s", overrideValue == NvsDeviceValue::X3 ? "X3" : "X4");
    return nvsToDeviceType(overrideValue);
  }

  const NvsDeviceValue cachedValue = readNvsDeviceValue(NVS_KEY_DEV_CACHED, NvsDeviceValue::Unknown);
  if (cachedValue == NvsDeviceValue::X3 || cachedValue == NvsDeviceValue::X4) {
    LOG_INF("HW", "Using cached device type: %s", cachedValue == NvsDeviceValue::X3 ? "X3" : "X4");
    return nvsToDeviceType(cachedValue);
  }

  // No cache yet: run the SDK's X3 fingerprint probe and persist the result.
  uint8_t score1 = 0;
  uint8_t score2 = 0;
  const freeink::XteinkVerdict verdict = freeink::detectXteinkVerdict(&score1, &score2);
  LOG_INF("HW", "X3 probe scores: pass1=%u pass2=%u", score1, score2);

  switch (verdict) {
    case freeink::XteinkVerdict::X3Confirmed:
      writeNvsDeviceValue(NVS_KEY_DEV_CACHED, NvsDeviceValue::X3);
      return HalGPIO::DeviceType::X3;
    case freeink::XteinkVerdict::X4Confirmed:
      writeNvsDeviceValue(NVS_KEY_DEV_CACHED, NvsDeviceValue::X4);
      return HalGPIO::DeviceType::X4;
    case freeink::XteinkVerdict::Inconclusive:
      break;
  }

  // Conservative fallback for first boot with inconclusive probes; not cached,
  // so the next boot re-probes.
  return HalGPIO::DeviceType::X4;
}

// --- X3 panel-controller fingerprint (UC8253 vs UC8279) ----------------------
// Newer X3 production units ship a UC8279d panel controller on the same board,
// glass and pins. The SDK probe reads the UC8279's VER/FLG registers over a
// bit-banged half-duplex SPI on the EPD pins; same override/cache scheme as
// the device fingerprint (values reuse NvsDeviceValue: 1 = UC8253, 2 = UC8279).
constexpr char NVS_KEY_EPD_OVERRIDE[] = "epd_ovr";  // 0=auto, 1=uc8253, 2=uc8279
constexpr char NVS_KEY_EPD_CACHED[] = "epd_det";    // 0=unknown, 1=uc8253, 2=uc8279

bool detectX3DisplayIsUc8279() {
  const NvsDeviceValue overrideValue = readNvsDeviceValue(NVS_KEY_EPD_OVERRIDE, NvsDeviceValue::Unknown);
  if (overrideValue != NvsDeviceValue::Unknown) {
    LOG_INF("HW", "EPD controller override active: %s", overrideValue == NvsDeviceValue::X3 ? "UC8279" : "UC8253");
    return overrideValue == NvsDeviceValue::X3;
  }

  const NvsDeviceValue cachedValue = readNvsDeviceValue(NVS_KEY_EPD_CACHED, NvsDeviceValue::Unknown);
  if (cachedValue != NvsDeviceValue::Unknown) {
    LOG_INF("HW", "Using cached EPD controller: %s", cachedValue == NvsDeviceValue::X3 ? "UC8279" : "UC8253");
    return cachedValue == NvsDeviceValue::X3;
  }

  uint8_t ver[5] = {0};
  uint8_t flg = 0;
  const freeink::X3DisplayVerdict verdict = freeink::detectX3DisplayController(ver, &flg);
  LOG_INF("HW", "EPD probe: ver=%02X %02X %02X %02X %02X flg=%02X verdict=%u", ver[0], ver[1], ver[2], ver[3], ver[4],
          flg, static_cast<unsigned>(verdict));
  if (verdict == freeink::X3DisplayVerdict::Uc8279Confirmed) {
    writeNvsDeviceValue(NVS_KEY_EPD_CACHED, NvsDeviceValue::X3);
    return true;
  }
  if (verdict == freeink::X3DisplayVerdict::Uc8253Assumed) {
    writeNvsDeviceValue(NVS_KEY_EPD_CACHED, NvsDeviceValue::X4);
  }
  // Inconclusive: run as UC8253 (the shipping controller) but don't persist,
  // so a flaky first boot gets re-probed.
  return false;
}

#endif  // FREEINK_DEVICE_X4 || FREEINK_DEVICE_X3

}  // namespace

#if FREEINK_DEVICE_METALIO_EINK4_PLUS
namespace {
// The Plus has no USB-detect pin; its charger says over I2C whether power is
// plugged in. That bus is shared with the panel's supply chip and the touch
// controller, and a transfer can be held up for a long time while a frame is
// drawn. Asked from the main loop, the read held up input with it, so a task
// asks every 500 ms and isUsbConnected() reads its answer (CrossPoint #4742).
constexpr uint32_t PLUS_USB_POLL_MS = 500;
std::atomic<bool> plusUsbPollStop{false};
std::atomic<bool> plusUsbPollRunning{false};
std::atomic<bool> plusUsbPolledValid{false};
std::atomic<bool> plusUsbPolledConnected{false};

// A read of the charger that fails says nothing about the cable. Its stand-in,
// "is the battery charging", is false for a full battery, so one failed read with
// the cable in used to count as the cable pulled out. The poll task therefore
// keeps its last answer through this many failed reads in a row (3 s) before it
// takes the stand-in.
constexpr uint8_t PLUS_USB_MAX_FAILED_READS = 6;

const BatteryMonitor& plusCharger() {
  static const BatteryMonitor battery;
  return battery;
}

bool readPlusUsbFromCharger() {
  bool known = false;
  const bool present = plusCharger().isExternalPowerPresent(&known);
  return known ? present : plusCharger().isCharging();
}

void plusUsbPollTask(void*) {
  uint32_t polledAt = 0;
  bool polled = false;
  uint8_t failedReads = 0;
  while (!plusUsbPollStop.load()) {
    const uint32_t now = millis();
    if (!polled || now - polledAt >= PLUS_USB_POLL_MS) {
      polledAt = now;
      polled = true;
      bool known = false;
      const bool present = plusCharger().isExternalPowerPresent(&known);
      if (known) {
        failedReads = 0;
        plusUsbPolledConnected = present;
        plusUsbPolledValid = true;
      } else if (!plusUsbPolledValid.load() || ++failedReads > PLUS_USB_MAX_FAILED_READS) {
        failedReads = PLUS_USB_MAX_FAILED_READS;
        plusUsbPolledConnected = plusCharger().isCharging();
        plusUsbPolledValid = true;
      }
    }
    vTaskDelay(pdMS_TO_TICKS(10));
  }
  plusUsbPollRunning = false;
  vTaskDelete(nullptr);
}
}  // namespace
#endif

void HalGPIO::begin() {
#if FREEINK_DEVICE_X4 || FREEINK_DEVICE_X3
#ifdef FORCE_DEVICE_X3
  _deviceType = DeviceType::X3;
  LOG_INF("HW", "Device override active via build flag: X3");
#else
  _deviceType = detectDeviceTypeWithFingerprint();
#endif
  // The panel-controller probe bit-bangs the EPD pins, so it must run before
  // SPI.begin() attaches them to the SPI matrix. I2C-only device fingerprint
  // above doesn't care about SPI ordering.
  const bool x3IsUc8279 = deviceIsX3() && detectX3DisplayIsUc8279();
  BoardConfig::selectDevice(!deviceIsX3() ? BoardConfig::Board::XteinkX4
                            : x3IsUc8279  ? BoardConfig::Board::XteinkX3Uc8279
                                          : BoardConfig::Board::XteinkX3);

  // CrossInk's X3 override/cache remains authoritative. X4 has no equivalent
  // local override, so use the SDK's factory-aware controller selection before
  // SPI claims the display pins.
  if (deviceIsX4()) {
    freeink::applyXteinkDisplayController();
  }

  SPI.begin(EPD_SCLK, SPI_MISO, EPD_MOSI, EPD_CS);

  if (deviceIsX4()) {
    pinMode(BAT_GPIO0, INPUT);
    pinMode(UART0_RXD, INPUT);
  }
#endif
  inputMgr.begin();
#if FREEINK_DEVICE_METALIO_EINK4 || FREEINK_DEVICE_METALIO_EINK4_PLUS
  if (!inputMgr.beginBufferedTouch()) LOG_ERR("GPIO", "Touch sampler unavailable; using main-loop polling");
#endif
#if FREEINK_DEVICE_METALIO_EINK4_PLUS
  if (BoardConfig::isMetalioEInk4Plus() && !plusUsbPollRunning.load()) {
    plusUsbPollStop = false;
    plusUsbPollRunning = true;
    // One charger read every 500 ms. CrossPoint measured a peak of 1.1 KB of
    // stack for it on this chip and about 1.5 KB when the read falls back to
    // the gauge.
    if (xTaskCreate(plusUsbPollTask, "usb_poll", 2048, nullptr, 2, nullptr) != pdPASS) {
      plusUsbPollRunning = false;
      LOG_ERR("GPIO", "USB poller unavailable; using main-loop reads");
    }
  }
#endif
  InputWake::begin();
}

#if FREEINK_DEVICE_METALIO_EINK4 || FREEINK_DEVICE_METALIO_EINK4_PLUS
namespace {
// The Metalio boards read their keys through an I2C expander and their touch
// panel by polling, and the bezel page keys arrive in touch frames. InputWake's
// button capture runs a second, touch-less decoder on GPIO edges, which would
// see none of those, so these boards keep the SDK's own decoder on the main
// loop (as CrossPoint does) with the SDK's buffered touch sampler behind it.
bool usesMainLoopInputDecoder() { return BoardConfig::isMetalioEInk4() || BoardConfig::isMetalioEInk4Plus(); }
}  // namespace

bool HalGPIO::rawInputActive() {
  if (inputMgr.isPowerButtonPhysicallyPressed()) return true;
#if FREEINK_DEVICE_METALIO_EINK4_PLUS
  // The Plus's volume keys are inputs of the expander the power key is on. The
  // touch sampler task reads it every 20 ms and this asks for its copy, so no
  // bus transfer happens here. Without this an idle reader noticed a volume
  // key only when its 50 ms wait ran out.
  if (inputMgr.plusExpanderKeys() != 0) return true;
#endif
  if (inputMgr.touchContactPending()) return true;
  // XteinkAdcLadder profiles hold ladder button numbers in these fields, not GPIOs.
  if (BoardConfig::ACTIVE.inputStyle != BoardConfig::InputStyle::XteinkAdcLadder) {
    const int8_t pins[] = {BoardConfig::ACTIVE.input.back, BoardConfig::ACTIVE.input.confirm,
                           BoardConfig::ACTIVE.input.left, BoardConfig::ACTIVE.input.right,
                           BoardConfig::ACTIVE.input.up,   BoardConfig::ACTIVE.input.down};
    for (const int8_t pin : pins) {
      if (pin >= 0 && digitalRead(pin) == LOW) return true;
    }
  }
  return inputMgr.isAdcLadderPhysicallyPressed();
}
#endif

bool HalGPIO::waitForInput(const uint32_t timeoutMs) {
#if FREEINK_DEVICE_METALIO_EINK4 || FREEINK_DEVICE_METALIO_EINK4_PLUS
  if (usesMainLoopInputDecoder()) {
    // update() skipped its debounce re-poll to keep a touch event (see there),
    // or a key changed since: wait the debounce out and poll again at once.
    if (inputMgr.isDebouncePending()) {
      delay(BUTTON_DEBOUNCE_REPOLL_MS);
      return true;
    }
    // Sleep in short slices and end the wait as soon as a key contact closes
    // or the touch sampler has a contact queued (CrossPoint's idle loop).
    constexpr uint32_t RAW_POLL_SLICE_MS = 10;
    const uint32_t startedAt = millis();
    for (;;) {
      const uint32_t elapsed = millis() - startedAt;
      const uint32_t remaining = elapsed < timeoutMs ? timeoutMs - elapsed : 0;
      if (InputWake::wait(std::min(RAW_POLL_SLICE_MS, remaining), inputMgr)) return true;
      if (rawInputActive()) return true;
      if (remaining <= RAW_POLL_SLICE_MS) return false;
    }
  }
#endif
  return InputWake::wait(timeoutMs, inputMgr);
}

void HalGPIO::startButtonCapture() {
#if FREEINK_DEVICE_METALIO_EINK4 || FREEINK_DEVICE_METALIO_EINK4_PLUS
  if (usesMainLoopInputDecoder()) return;
#endif
  InputWake::startCapture();
}
void HalGPIO::stopButtonCapture() { InputWake::stopCapture(); }
uint32_t HalGPIO::buttonSampleTime() const { return InputWake::capturing() ? buttonFrame.timestamp : millis(); }

bool HalGPIO::hasPendingButtonInput() const {
#if FREEINK_DEVICE_METALIO_EINK4 || FREEINK_DEVICE_METALIO_EINK4_PLUS
  // Touch queued by the sampler counts as pending input for optional work.
  if (inputMgr.touchContactPending()) return true;
#endif
  return InputWake::hasPendingButtons() || inputMgr.isDebouncePending();
}

bool HalGPIO::prepareForDeepSleep() {
#if FREEINK_DEVICE_METALIO_EINK4_PLUS
  if (plusUsbPollRunning.load()) {
    plusUsbPollStop = true;
    while (plusUsbPollRunning.load()) vTaskDelay(pdMS_TO_TICKS(1));
  }
#endif
  return inputMgr.prepareForDeepSleep();
}

bool HalGPIO::hasToggleSwitch() const { return inputMgr.hasToggleSwitch(); }

bool HalGPIO::isToggleSwitchOn() const { return inputMgr.isToggleSwitchOn(); }

void HalGPIO::update() {
  if (InputWake::capturing()) {
#if CROSSINK_APP_CAP_TOUCH
    // Touch remains owned by the main thread. Physical buttons come from the
    // independent sampler; on C3 this also avoids a second ADC reader.
    inputMgr.update();
#endif
    buttonFrame = InputWake::takeFrame();
    if (buttonFrame.pressed || buttonFrame.released) {
      LOG_DBG("INPUT", "Buttons @%lu: state=%02x press=%02x release=%02x held=%lu",
              static_cast<unsigned long>(buttonFrame.timestamp), buttonFrame.state, buttonFrame.pressed,
              buttonFrame.released, static_cast<unsigned long>(buttonFrame.heldMs));
    }
  } else {
    inputMgr.update();
#if FREEINK_DEVICE_METALIO_EINK4 || FREEINK_DEVICE_METALIO_EINK4_PLUS
    // The re-poll below starts a new input frame, which would drop a touch
    // event the buffered sampler delivered in this one. Keep such a frame;
    // waitForInput() waits out the debounce before the next loop instead.
    bool repollDebounce = true;
    if (usesMainLoopInputDecoder()) {
      float nx = 0.0f;
      float ny = 0.0f;
      repollDebounce =
          !(inputMgr.wasTouchActivity() || inputMgr.wasTouchLongPress(nx, ny) || inputMgr.wasHomeKeyPressed() ||
            inputMgr.wasHomeKeyTapped() || inputMgr.wasHomeKeyLongPressed());
    }
#else
    constexpr bool repollDebounce = true;
#endif
    if (repollDebounce && inputMgr.isDebouncePending()) {
      // The SDK commits a state change after it remains stable for more than
      // 5 ms. Re-poll before the low-power loop's next ~100 ms sample so short
      // physical button presses are not discarded.
      delay(BUTTON_DEBOUNCE_REPOLL_MS);
      inputMgr.update();
    }
  }

  usbStateChanged = false;
  const unsigned long now = millis();
  if (deviceIsX3() && usbStateSampled && now - lastUsbPollMs < X3_USB_POLL_MS) {
    return;
  }

  const bool connected = isUsbConnected();
  usbStateChanged = (connected != lastUsbConnected);
  lastUsbConnected = connected;
  lastUsbPollMs = now;
  usbStateSampled = true;
}

bool HalGPIO::wasUsbStateChanged() const { return usbStateChanged; }

bool HalGPIO::isPressed(uint8_t buttonIndex) const {
  return InputWake::capturing() ? buttonFrame.state & (1u << buttonIndex) : inputMgr.isPressed(buttonIndex);
}

bool HalGPIO::wasPressed(uint8_t buttonIndex) const {
  return InputWake::capturing() ? buttonFrame.pressed & (1u << buttonIndex) : inputMgr.wasPressed(buttonIndex);
}

bool HalGPIO::wasAnyPressed() const {
  return InputWake::capturing() ? buttonFrame.pressed != 0 : inputMgr.wasAnyPressed();
}

bool HalGPIO::wasReleased(uint8_t buttonIndex) const {
  return InputWake::capturing() ? buttonFrame.released & (1u << buttonIndex) : inputMgr.wasReleased(buttonIndex);
}

bool HalGPIO::wasAnyReleased() const {
  return InputWake::capturing() ? buttonFrame.released != 0 : inputMgr.wasAnyReleased();
}

unsigned long HalGPIO::getHeldTime() const {
  return InputWake::capturing() ? buttonFrame.heldMs : inputMgr.getHeldTime();
}

unsigned long HalGPIO::getPowerButtonHeldTime() const {
  return InputWake::capturing() ? buttonFrame.powerHeldMs : inputMgr.getPowerButtonHeldTime();
}

#if CROSSINK_APP_CAP_TOUCH
bool HalGPIO::hasTouch() const { return inputMgr.hasTouch(); }

bool HalGPIO::supportsMultiTouch() const { return inputMgr.supportsMultiTouch(); }

HalGPIO::TouchSnapshot HalGPIO::getTouchSnapshot() const {
  TouchSnapshot result;
  if (!supportsMultiTouch()) return result;

  const auto source = inputMgr.getTouchSnapshot();
  const auto& touch = BoardConfig::ACTIVE.touch;
  const uint16_t width = touch.rawMaxX > touch.rawMinX ? touch.rawMaxX - touch.rawMinX : 1;
  const uint16_t height = touch.rawMaxY > touch.rawMinY ? touch.rawMaxY - touch.rawMinY : 1;
  result.count = std::min<uint8_t>(source.count, TouchSnapshot::MAX_CONTACTS);
  result.reportedCount = source.reportedCount;
  for (uint8_t i = 0; i < result.count; ++i) {
    const auto& point = source.points[i];
    result.contacts[i].id = point.id;
    result.contacts[i].nx = std::clamp(static_cast<float>(point.point.x) / width, 0.0f, 1.0f);
    result.contacts[i].ny = std::clamp(static_cast<float>(point.point.y) / height, 0.0f, 1.0f);
  }
  return result;
}

bool HalGPIO::wasCompletedMultiTouchSwipe(CompletedMultiTouchSwipe& swipe) const {
  if (!supportsMultiTouch()) return false;
  return inputMgr.wasMultiTouchSwipe(swipe.contactCount, swipe.nxStart, swipe.nyStart, swipe.nxEnd, swipe.nyEnd,
                                     swipe.durationMs);
}

bool HalGPIO::wasCompletedMultiTouchRotation(CompletedMultiTouchRotation& rotation) const {
  if (!supportsMultiTouch()) return false;
  return inputMgr.wasMultiTouchRotation(rotation.degrees, rotation.nxCenter, rotation.nyCenter, rotation.durationMs);
}

bool HalGPIO::hasHomeKey() const { return BoardConfig::hasHomeKey(); }

bool HalGPIO::wasHomeKeyPressed() const { return inputMgr.wasHomeKeyPressed(); }

bool HalGPIO::wasHomeKeyTapped() const { return inputMgr.wasHomeKeyTapped(); }

bool HalGPIO::wasHomeKeyLongPressed() const { return inputMgr.wasHomeKeyLongPressed(); }

bool HalGPIO::wasTouchTap(float& nx, float& ny) const { return inputMgr.wasTouchTap(nx, ny); }

bool HalGPIO::wasTouchDown(float& nx, float& ny) const { return inputMgr.wasTouchPressedAt(nx, ny); }

bool HalGPIO::wasTouchReleased() const { return inputMgr.wasTouchReleased(); }

bool HalGPIO::isTouchTapCandidate(float& nx, float& ny, unsigned long& heldMs) const {
  return inputMgr.isTouchTapCandidate(nx, ny, heldMs);
}

bool HalGPIO::wasTouchLongPress(float& nx, float& ny) const { return inputMgr.wasTouchLongPress(nx, ny); }

void HalGPIO::suppressTouchContact() { inputMgr.suppressTouchContact(); }

bool HalGPIO::isTouchHeldAt(float& nx, float& ny) const { return inputMgr.isTouchHeldAt(nx, ny); }

unsigned long HalGPIO::lastTouchHeldMs() const { return inputMgr.lastTouchHeldMs(); }

bool HalGPIO::wasSwipe(float& nxStart, float& nyStart, float& nxEnd, float& nyEnd) const {
  return inputMgr.wasSwipe(nxStart, nyStart, nxEnd, nyEnd);
}

bool HalGPIO::wasPinch(float& scale) const {
  if (!supportsMultiTouch()) return false;
  float nx = 0.0f;
  float ny = 0.0f;
  unsigned long durationMs = 0;
  return inputMgr.wasMultiTouchPinch(scale, nx, ny, durationMs);
}

void HalGPIO::discardBufferedTouch() { inputMgr.discardBufferedTouch(); }

uint32_t HalGPIO::touchFrameTime() const { return inputMgr.touchFrameTime(); }

bool HalGPIO::wasTouchActivity() const { return inputMgr.wasTouchActivity(); }
#endif

void HalGPIO::setSharedConfirmPowerShortPressEmitsPower(const bool enabled) {
  InputWake::setSharedConfirmPowerShortPressEmitsPower(enabled);
}

bool HalGPIO::isXteinkDevice() const {
  return BoardConfig::ACTIVE.board == BoardConfig::Board::XteinkX3 ||
         BoardConfig::ACTIVE.board == BoardConfig::Board::XteinkX3Uc8279 ||
         BoardConfig::ACTIVE.board == BoardConfig::Board::XteinkX4 ||
         BoardConfig::ACTIVE.board == BoardConfig::Board::XteinkX4Classic;
}

bool HalGPIO::hasEdgeSideButtons() const {
  return BoardConfig::ACTIVE.board == BoardConfig::Board::XteinkX3 ||
         BoardConfig::ACTIVE.board == BoardConfig::Board::XteinkX4Pro ||
         BoardConfig::ACTIVE.board == BoardConfig::Board::XteinkX4Classic;
}

bool HalGPIO::verifyPowerButtonWakeup(const bool shortPressWakes, const uint16_t longHoldMs) {
  // M5Paper v1.1 reaches setup after a normal wheel click has already been
  // released. Its hardware pull-ups make this ghost-wake debounce unnecessary.
  if (BoardConfig::isPaperMono() || BoardConfig::isM5PaperV11() || BoardConfig::ACTIVE.input.power < 0) {
    return true;
  }

  constexpr unsigned long POWER_WAKE_STABILITY_MS = 10;
  const bool heldAtFirstSample = inputMgr.isPowerButtonPhysicallyPressed();
  const unsigned long sampleStart = millis();
  inputMgr.update();
  while (millis() - sampleStart < POWER_WAKE_STABILITY_MS || inputMgr.isDebouncePending()) {
    delay(1);
    inputMgr.update();
  }
  if (shortPressWakes) return true;
  if (!heldAtFirstSample || !inputMgr.isPowerButtonPhysicallyPressed()) return false;

  // Deep sleep wakes as soon as the GPIO changes. Keep the panel and SD card
  // asleep until the held press qualifies as a long Power gesture. millis()
  // starts at reset, so time spent reaching this early boot check counts too.
  while (millis() < longHoldMs) {
    delay(1);
    inputMgr.update();
    if (!inputMgr.isPowerButtonPhysicallyPressed()) return false;
  }
  return true;
}

#if FREEINK_MCU_S3 || FREEINK_DEVICE_X3
// USB host presence via the USB-Serial-JTAG peripheral's SOF frame counter: a
// connected host clocks 1 kHz start-of-frame packets, so the counter advancing
// between polls means a data-capable host is attached. Held for a short window
// so multiple callers within one loop tick (update() plus header renders) all
// see the same answer. Limitation: a data-less wall charger sends no SOFs and
// stays invisible — on boards with no VBUS line (X4 Pro, see
// xteink-x4pro-support.md) this is the only observable USB signal.
static bool usbHostSofActive() {
  constexpr unsigned long HOST_PRESENCE_MS = 1500;
  static uint32_t lastFrame = 0;
  static unsigned long lastAdvanceMs = 0;
  static unsigned long lastPollMs = 0;
  static bool seeded = false;
  if (!seeded || millis() - lastPollMs >= HOST_PRESENCE_MS) {
    // At boot and after a polling gap, require fresh traffic. A frame received
    // before the last unplug cannot distinguish cable power from a button wake.
    seeded = true;
    lastAdvanceMs = 0;
    lastFrame = REG_READ(USB_SERIAL_JTAG_FRAM_NUM_REG);
    delay(3);
  }
  lastPollMs = millis();
  const uint32_t frame = REG_READ(USB_SERIAL_JTAG_FRAM_NUM_REG);
  if (frame != lastFrame) {
    lastFrame = frame;
    lastAdvanceMs = lastPollMs;
    return true;
  }
  return lastAdvanceMs != 0 && lastPollMs - lastAdvanceMs < HOST_PRESENCE_MS;
}
#endif

#if FREEINK_DEVICE_X3
bool HalGPIO::isUsbHostConnected() const { return usbHostSofActive(); }
#endif

bool HalGPIO::isUsbConnected() const {
#if FREEINK_DEVICE_X3
  if (deviceIsX3()) {
    // X3 has no USB-detect pin; infer external power from the gauge's charge
    // current via the SDK's BatteryMonitor (BQ27220 Current() > 0 = charging).
    static const BatteryMonitor battery;
    return battery.isCharging();
  }
#endif
#if FREEINK_DEVICE_X4PRO && !ARDUINO_USB_MODE
  // X4 Pro uses native TinyUSB for its composite CDC+MSC device. The mounted
  // state is the reliable bus-presence signal for this OTG configuration.
  if (tud_mounted()) return true;
#endif
  if (BoardConfig::ACTIVE.usbDetect >= 0) {
    return digitalRead(BoardConfig::ACTIVE.usbDetect) == (BoardConfig::ACTIVE.usbDetectActiveHigh ? HIGH : LOW);
  }
#if FREEINK_DEVICE_METALIO_EINK4_PLUS
  if (BoardConfig::isMetalioEInk4Plus()) {
    // No USB-detect pin and no S3 SOF counter on the S31: the CX25601N charger
    // reports its input rail (CrossPoint reads it the same way), with charging
    // state as the fallback. The poll task asks it; this reads the bus itself
    // only before the task's first answer or when the task could not start,
    // rate-limited like the other shared-I2C reads.
    if (plusUsbPolledValid.load()) return plusUsbPolledConnected.load();
    static bool sampled = false;
    static bool powerPresent = false;
    static unsigned long lastSampleMs = 0;
    const unsigned long now = millis();
    if (!sampled || now - lastSampleMs >= 500) {
      powerPresent = readPlusUsbFromCharger();
      lastSampleMs = now;
      sampled = true;
    }
    return powerPresent;
  }
#endif
#if FREEINK_MCU_S3
#if !FREEINK_DEVICE_PICCO
  // Native-USB host traffic is cheap to sample; charging is the fallback for
  // power-only adapters on boards without input-rail telemetry.
  if (usbHostSofActive()) return true;
#endif
  static const BatteryMonitor battery;
  static bool sampled = false;
  static bool powerPresent = false;
  static unsigned long lastSampleMs = 0;
  const unsigned long now = millis();
  if (!sampled || now - lastSampleMs >= 500) {
    // Charger and PMIC input-rail measurements also work on a full battery.
    // Where the board exposes only charge activity, stop when that evidence ends.
    bool known = false;
    powerPresent = battery.isExternalPowerPresent(&known);
    if (!known) {
#if FREEINK_DEVICE_PICCO
      powerPresent = usbHostSofActive() || battery.isCharging();
#else
      powerPresent = battery.isCharging();
#endif
    }
    lastSampleMs = now;
    sampled = true;
  }
  return powerPresent;
#else
  return false;
#endif
}

#if FREEINK_DEVICE_PICCO && !defined(SIMULATOR)
bool HalGPIO::readUsbInputPower(bool& present) const {
  static const BatteryMonitor battery;
  bool known = false;
  present = battery.isExternalPowerPresent(&known);
  return known;
}
#endif

bool HalGPIO::isUsbConnectedCached() const { return usbStateSampled ? lastUsbConnected : isUsbConnected(); }

bool HalGPIO::coldBootImpliesPowerButton() const {
  // These boards use a button-energized or otherwise known latch topology, so
  // a no-USB POWERON can be trusted as a power-button boot. Unknown/future
  // topologies must continue booting instead of risking an immediate sleep
  // after flashing or when charge detection is unavailable.
  return isXteinkDevice() || BoardConfig::isPaperMono() || BoardConfig::isSticky();
}

HalGPIO::WakeupReason HalGPIO::getWakeupReason() const {
  const auto wakeupCause = esp_sleep_get_wakeup_cause();
  const auto resetReason = esp_reset_reason();

  const bool usbConnected = isUsbConnected();

  if (resetReason == ESP_RST_DEEPSLEEP &&
      (wakeupCause == ESP_SLEEP_WAKEUP_GPIO || wakeupCause == ESP_SLEEP_WAKEUP_EXT1)) {
    return WakeupReason::PowerButton;
  }
  if (wakeupCause == ESP_SLEEP_WAKEUP_UNDEFINED && resetReason == ESP_RST_POWERON && !usbConnected &&
      coldBootImpliesPowerButton()) {
#if FREEINK_DEVICE_X3
    // A cable-only cold boot can happen after charging has stopped. GPIO
    // deep-sleep wakes and a held power button still take the normal wake route.
    if (deviceIsX3() && !inputMgr.isPowerButtonPhysicallyPressed() && isUsbHostConnected()) {
      return WakeupReason::AfterUSBPower;
    }
#endif
    return WakeupReason::PowerButton;
  }
#if FREEINK_DEVICE_METALIO_EINK4_PLUS
  // The Plus sleeps powered off, and its power switch cuts power even on USB;
  // plugging USB in does not turn it back on (measured), so a cold boot with
  // USB connected is the power key too.
  if (BoardConfig::isMetalioEInk4Plus() && wakeupCause == ESP_SLEEP_WAKEUP_UNDEFINED &&
      resetReason == ESP_RST_POWERON) {
    return WakeupReason::PowerButton;
  }
#endif
  if (wakeupCause == ESP_SLEEP_WAKEUP_UNDEFINED && resetReason == ESP_RST_UNKNOWN && usbConnected) {
    return WakeupReason::AfterFlash;
  }
  if (wakeupCause == ESP_SLEEP_WAKEUP_UNDEFINED && resetReason == ESP_RST_POWERON && usbConnected) {
    return WakeupReason::AfterUSBPower;
  }
  return WakeupReason::Other;
}
