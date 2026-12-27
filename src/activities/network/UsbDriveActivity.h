#pragma once

#include "activities/Activity.h"

#if FREEINK_DEVICE_PICCO && !defined(SIMULATOR)
#include "UsbDriveUnplugDetector.h"
#endif
#include "activities/ScreenTransitionRefresh.h"

// A "Disconnect USB Drive" button on the connected screen, with a confirmation.
// For readers that can sit on that screen with no way out but the cable: the
// EEGO A4, and the Metalio E-Ink 4 Plus, where a computer's safe removal that
// sends no eject command (Windows' tray icon) leaves the reader suspended and
// still mounted, which looks the same as a computer that went to sleep.
#if (FREEINK_DEVICE_EEGO_A4 || FREEINK_DEVICE_METALIO_EINK4_PLUS) && !defined(SIMULATOR)
#define CROSSINK_USB_DRIVE_MANUAL_DISCONNECT 1
#else
#define CROSSINK_USB_DRIVE_MANUAL_DISCONNECT 0
#endif

class UsbDriveActivity final : public Activity {
 public:
  UsbDriveActivity(GfxRenderer& renderer, MappedInputManager& mappedInput)
      : Activity("UsbDrive", renderer, mappedInput) {}

  void onEnter() override;
  void onExit() override;
  void loop() override;
  void render(RenderLock&&) override;
  bool preventAutoSleep() override {
    return state == State::Connected || state == State::Accessed || forcedDisconnectRequested ||
           (!startFailed && state == State::IoError);
  }
  bool requiresExclusiveStorageLoop() const override { return true; }

 private:
  enum class State { Unsupported, WaitingForHost, Connected, Accessed, Ejected, Disconnected, IoError };

  static constexpr unsigned long HOST_WAIT_TIMEOUT_MS = 5UL * 60UL * 1000UL;
  static constexpr unsigned long START_FAILURE_TIMEOUT_MS = 30UL * 1000UL;
  static constexpr unsigned long FORCED_DISCONNECT_TIMEOUT_MS = 1000UL;

  void restartToHome();
  void renderMessage(const char* message, const char* detail = nullptr) const;

  State state = State::Unsupported;
  bool preparing = true;
  bool startFailed = false;
  bool restartRequested = false;
  bool forcedDisconnectRequested = false;
  unsigned long hostWaitStartedAt = 0;
  unsigned long startFailureStartedAt = 0;
  unsigned long forcedDisconnectRequestedAt = 0;
#if FREEINK_DEVICE_PICCO && !defined(SIMULATOR)
  UsbDriveUnplugDetector unplugDetector;
#endif
#if CROSSINK_USB_DRIVE_MANUAL_DISCONNECT
  bool canRequestManualDisconnect() const;
  void attemptManualDisconnect();
  bool confirmManualDisconnect = false;
  bool manualDisconnectPending = false;
  bool manualDisconnectDraining = false;
  unsigned long manualDisconnectAttemptAt = 0;
#endif
  ScreenTransitionRefresh screenTransitionRefresh;
};
