#pragma once

#include <cstdint>

// Panel VCOM, on the one board that sets it in software: the Metalio E-Ink 4
// Plus, whose TPS65185 takes the value at every panel power-on. The right value
// is printed on each panel's label. The vendor's factory stores it in the
// Bluetooth audio chip, where it survives a reflash; a reader made before the
// factory began doing that has no record. On other boards nothing is compiled
// in and every call reports "unsupported".
namespace HalPanelVcom {

#if FREEINK_DEVICE_METALIO_EINK4_PLUS && !defined(SIMULATOR)
inline constexpr bool SUPPORTED = true;
#else
inline constexpr bool SUPPORTED = false;
#endif

// Magnitudes in millivolts: 1200 means -1.2 V.
inline constexpr uint16_t DEFAULT_MV = 1200;
inline constexpr uint16_t MIN_MV = 1000;
inline constexpr uint16_t MAX_MV = 3000;

// The value the panel supply uses from its next power-on (every frame, since
// the supply drops after each one). False if unsupported or out of range.
bool setMv(uint16_t mv);
uint16_t currentMv();

enum class RecordState : uint8_t {
  Idle,      // no read has run
  Reading,   // the background read is running
  Found,     // the chip holds a valid record
  NoRecord,  // the chip answered, without a valid record
  NoAnswer,  // the chip did not answer
};

// Starts a one-shot background task that asks the Bluetooth audio chip for the
// factory's record (read only, up to about 5 s). No-op while one is running.
// False if unsupported or the task could not be created.
bool startRecordRead();
// The state of the last read; with Found, *mv is the record's value.
RecordState recordState(uint16_t* mv = nullptr);

}  // namespace HalPanelVcom
