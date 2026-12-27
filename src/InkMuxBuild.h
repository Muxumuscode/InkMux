#pragma once

#include <I18n.h>

// Readers InkMux is made for: the LilyGo T5 S3 and (from 2026-12-27) the Metalio E-Ink 4 Plus. Both have PSRAM, touch
// and room for everything. Other readers built from this repository stay CrossInk with MiniMux added.
#if (defined(FREEINK_DEVICE_LILYGO) && FREEINK_DEVICE_LILYGO) || \
    (defined(FREEINK_DEVICE_METALIO_EINK4_PLUS) && FREEINK_DEVICE_METALIO_EINK4_PLUS)
#define INKMUX_DEVICE 1
#else
#define INKMUX_DEVICE 0
#endif

// InkMux has two builds for each of its readers (2026-12-24):
// - InkMux (env:lilygo, env:metalio_eink4_plus): the public firmware.
// - InkMux Prime (env:lilygo-prime, env:metalio-prime, -DINKMUX_PRIME=1): the owner's personal build. It adds what
//   only works with the owner's own services: MiniMux, the reading companion backed by a private brain (Ask MiniMux,
//   the sleep sync, the story memory, the Previously page and Settings > MiniMux). Its update file has its own name
//   (OtaUpdater).
// Prime-only code is compiled in both builds and hidden in the public one, so each CrossInk release is merged once.
#ifndef INKMUX_PRIME
#define INKMUX_PRIME 0
#endif

// Bugout Ink (2026-12-26): the Bugout Kit emergency cards (activities/bugout). InkMux readers only: the card
// files are read whole into PSRAM, and the X4's app slot has no room left.
#if INKMUX_DEVICE
#define INKMUX_BUGOUT 1
#else
#define INKMUX_BUGOUT 0
#endif

// MiniMux by voice (2026-12-27, minimux/Voice.h): needs a microphone and a speaker, which the T5 does not have.
#if defined(FREEINK_DEVICE_METALIO_EINK4_PLUS) && FREEINK_DEVICE_METALIO_EINK4_PLUS && !defined(SIMULATOR)
#define INKMUX_VOICE 1
#else
#define INKMUX_VOICE 0
#endif

namespace inkmux {
inline constexpr bool kPrime = INKMUX_PRIME != 0;

// The name on the boot and sleep screens. Not translated; other readers built from this repository stay CrossInk.
inline const char* productName() {
#if INKMUX_DEVICE
  return kPrime ? "InkMux Prime" : "InkMux";
#else
  return tr(STR_CROSSINK);
#endif
}
}  // namespace inkmux
