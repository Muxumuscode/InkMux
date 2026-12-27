#include "HapticFeedback.h"

#if CROSSINK_APP_CAP_HAPTICS

#include <HalHaptics.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>

#include <atomic>

#include "CrossPointSettings.h"

namespace {
// A reaction while the finger has rested this long is a hold being recognised.
// Below the shortest Long-press Time (300 ms) and above the length of a tap.
constexpr unsigned long HOLD_RECOGNISED_MS = 250;

// Written by the task that reads input, and read by it alone: onUiReaction()
// returns early on any other task (the render task and network tasks ask for
// redraws too, and those are not answers to a touch).
std::atomic<TaskHandle_t> inputTask{nullptr};
bool armed = false;        // this frame carries a touch that has not vibrated yet
bool holdFrame = false;    // this frame's contact is a finger at rest, long enough
bool touchPulsed = false;  // the contact has had its pulse
bool holdPulsed = false;   // the contact has had its hold pulse

uint8_t level() {
  return SETTINGS.hapticIntensity <= CrossPointSettings::HAPTIC_HIGH ? SETTINGS.hapticIntensity
                                                                     : CrossPointSettings::HAPTIC_HIGH;
}
}  // namespace

namespace HapticFeedback {

void onInputFrame(const InputFrame& frame) {
  inputTask.store(xTaskGetCurrentTaskHandle(), std::memory_order_relaxed);
  if (SETTINGS.hapticFeedback == CrossPointSettings::HAPTIC_OFF) {
    armed = false;
    return;
  }
  if (frame.touchDown) {
    touchPulsed = false;
    holdPulsed = false;
  }
  const bool touchFrame = frame.touchDown || frame.touchHeld || frame.touchReleased;
  armed = touchFrame && !frame.keyBusy;
  holdFrame = !frame.touchDown && !frame.touchReleased && frame.restingMs >= HOLD_RECOGNISED_MS;
  if (SETTINGS.hapticFeedback != CrossPointSettings::HAPTIC_SCREEN_AND_FRONT_KEYS) return;
  // A touch key has no click of its own: it vibrates as it goes down, whatever
  // it then does. What it does is not also answered as a touch on the screen.
  if (frame.frontKeyHeld) {
    armed = false;
    HalHaptics::doublePulse(level());
  } else if (frame.frontKeyPressed) {
    armed = false;
    HalHaptics::pulse(level());
  }
}

void onUiReaction() {
  if (xTaskGetCurrentTaskHandle() != inputTask.load(std::memory_order_relaxed) || !armed) return;
  if (holdFrame) {
    if (holdPulsed) return;
    holdPulsed = true;
    touchPulsed = true;
    HalHaptics::doublePulse(level());
    return;
  }
  if (touchPulsed) return;
  touchPulsed = true;
  HalHaptics::pulse(level());
}

void stop() {
  armed = false;
  HalHaptics::end();
}

}  // namespace HapticFeedback

#endif  // CROSSINK_APP_CAP_HAPTICS
