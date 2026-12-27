#pragma once

#include <cstdint>

// Kept in RTC memory across one software reset: the reader went to sleep with
// books still to prepare, and restarts into a start that does nothing else
// (see sleepWithChargingPreparation). The low bit says the sleep came from the
// inactivity timeout, which decides whether the sleep screen keeps the page.
struct ChargePreparationRestartToken {
  uint32_t marker;

  void arm(const bool fromTimeout) { marker = MAGIC | (fromTimeout ? 1u : 0u); }
  bool consume(const bool softwareReset, bool& fromTimeout) {
    const bool requested = softwareReset && (marker & ~1u) == MAGIC;
    fromTimeout = requested && (marker & 1u) != 0;
    marker = 0;
    return requested;
  }

 private:
  static constexpr uint32_t MAGIC = 0xC4A26E50;
};
