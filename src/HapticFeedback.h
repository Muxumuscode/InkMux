#pragma once

#include "AppCapabilities.h"

// Vibration on touch for boards with a motor (the Metalio E-Ink 4 Plus).
//
// The bezel's three touch keys (previous page, home, next page) do not click,
// so with "Screen + Front Keys" each vibrates as it goes down, like a key. The
// screen, which "Screen Only" leaves alone with the motor, is different: the
// reader vibrates when it takes a touch, not when the finger lands, and a tap
// on nothing stays silent. CrossPoint calls its haptics from every place that
// accepts a touch. CrossInk has many more such places and no shared one, so
// this watches for the reaction instead: MappedInputManager reports each input
// frame, and ActivityManager reports every redraw or change of screen an
// activity asks for. A reaction in a frame that carries a touch is that touch
// being taken. One contact vibrates once, and once more if it becomes a hold.
namespace HapticFeedback {

struct InputFrame {
  bool touchDown = false;      // a contact began in this frame
  bool touchReleased = false;  // a contact ended in this frame
  bool touchHeld = false;      // a contact is down
  // How long a contact that has not moved has been down; 0 when it moved or lifted.
  unsigned long restingMs = 0;
  bool keyBusy = false;          // a key is down or changed: a reaction is the key's
  bool frontKeyPressed = false;  // one of the bezel's three touch keys went down
  bool frontKeyHeld = false;     // the bezel's home key was held long enough for its long press
};

#if CROSSINK_APP_CAP_HAPTICS
// From MappedInputManager::update(), once per input frame.
void onInputFrame(const InputFrame& frame);
// An activity asked for a redraw, changed screen or queued a page turn.
void onUiReaction();
// Motor off: before sleep and power-off.
void stop();
#else
inline void onInputFrame(const InputFrame&) {}
inline void onUiReaction() {}
inline void stop() {}
#endif

}  // namespace HapticFeedback
