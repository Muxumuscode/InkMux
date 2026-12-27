#pragma once

#include <BoardConfig.h>

#include <cstdint>

#if FREEINK_CAP_HAPTIC && FREEINK_DEVICE_METALIO_EINK4_PLUS && !defined(SIMULATOR)
#include <HapticManager.h>
#define CROSSINK_HAL_HAPTICS 1
#else
#define CROSSINK_HAL_HAPTICS 0
#endif

// The vibration motor of the Metalio E-Ink 4 Plus, from CrossPoint's
// HalHaptics. The application decides when to vibrate; the SDK's HapticManager
// owns the motor's timing and plays without blocking the caller. Every call is
// a no-op on a board without a motor.
class HalHaptics {
#if CROSSINK_HAL_HAPTICS
  // The motor is switched on and off through the I/O expander, so strength is
  // two things: the drive the SDK derives from this gain (14 ms, 18 ms or all of
  // every 20 ms) and the length of the pulse, as the vendor's 35/50/70 ms levels.
  static constexpr uint8_t gain(const uint8_t level) { return level == 0 ? 153 : level == 1 ? 191 : 224; }
  static constexpr uint32_t pulseMs(const uint8_t level) { return level == 0 ? 35 : level == 1 ? 50 : 70; }

  // The motor starts on first use: with haptics off no timer is ever created.
  static bool ready(const uint8_t level) {
    auto& motor = HapticManager::getInstance();
    motor.setEnabled(true);
    if (!motor.begin()) return false;
    motor.setIntensity(gain(level));
    return true;
  }
#endif

 public:
  // level: 0 low, 1 medium, 2 high.
  static void pulse(const uint8_t level) {
#if CROSSINK_HAL_HAPTICS
    if (ready(level)) HapticManager::getInstance().pulse(pulseMs(level));
#else
    (void)level;
#endif
  }

  // Two pulses: a hold was recognised, as opposed to a touch.
  static void doublePulse(const uint8_t level) {
#if CROSSINK_HAL_HAPTICS
    static constexpr HapticManager::Step pattern[] = {{45, 255}, {55, 0}, {45, 255}};
    if (ready(level)) HapticManager::getInstance().play(pattern, 3);
#else
    (void)level;
#endif
  }

  // Motor off now, and released: before sleep and power-off.
  static void end() {
#if CROSSINK_HAL_HAPTICS
    HapticManager::getInstance().end();
#endif
  }
};
