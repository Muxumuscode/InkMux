#pragma once

#include <cstdint>

#include "CrossPointSettings.h"
#include "MappedInputManager.h"
#include "ReaderUtils.h"
#include "util/QuickLockTrigger.h"

// A reader owns one tracker for each logical side/front navigation button. Page turns fire
// on press when no long action is assigned; other short actions wait for release.
// Long actions fire once when the hold threshold is reached.
// Tracking only starts on a press edge, so a button already held while a
// reader activity opens cannot turn into an accidental shortcut.
class ReaderButtonShortcuts {
 public:
  struct Result {
    bool consumed = false;
    bool triggered = false;
    bool longPress = false;
    bool up = false;
    bool front = false;
    uint8_t action = CrossPointSettings::IGNORE;
  };

  // Short-press action of the front pair. Fixed to the page keys everywhere but
  // on the Metalio E-Ink 4 Plus, whose bezel keys can be given another action.
  static uint8_t frontShortAction(const bool left) {
#if FREEINK_DEVICE_METALIO_EINK4_PLUS
    return left ? SETTINGS.frontButtonLeftShort : SETTINGS.frontButtonRightShort;
#else
    return left ? CrossPointSettings::PREVIOUS_PAGE : CrossPointSettings::PAGE_TURN;
#endif
  }

  // A reader calls this on the Confirm release that would open its menu. True
  // when the Select key (Metalio E-Ink 4 Plus) takes the press for itself: an
  // update() then reports the action and the reader leaves its menu closed.
  // With a double-press action set, the first press waits for a second one;
  // when none follows, its short-press action is reported, Reader Menu included.
  bool queueSelectShortAction() {
#if FREEINK_DEVICE_METALIO_EINK4_PLUS
    const bool hasDoublePress = SETTINGS.selectButtonDouble != CrossPointSettings::IGNORE;
    if (selectTapPending_) {
      selectTapPending_ = selectSecondDown_ = false;
      if (hasDoublePress) {
        selectAction_ = SETTINGS.selectButtonDouble;
        selectActionQueued_ = true;
        return true;
      }
    }
    if (hasDoublePress) {
      selectTapPending_ = true;
      selectTapAt_ = millis();
      return true;
    }
    if (SETTINGS.selectButtonShort == CrossPointSettings::SIDE_READER_MENU) return false;
    selectAction_ = SETTINGS.selectButtonShort;
    selectActionQueued_ = true;
    return true;
#else
    return false;
#endif
  }

  static QuickLockTrigger quickLockTrigger(const Result& result) {
    if (result.front) return result.up ? QuickLockTrigger::FrontLeftLong : QuickLockTrigger::FrontRightLong;
    if (result.up) return result.longPress ? QuickLockTrigger::SideUpLong : QuickLockTrigger::SideUpShort;
    return result.longPress ? QuickLockTrigger::SideDownLong : QuickLockTrigger::SideDownShort;
  }

  static bool shouldConsume(const Result& result, const MappedInputManager& input) {
    // Chord Page Turn arrives as an injected front-button release while a side
    // button may still be held. Let that release reach the reader page handler.
    return result.consumed && !input.hasInjectedRelease(MappedInputManager::Button::Right) &&
           !input.hasInjectedRelease(MappedInputManager::Button::Left);
  }

  Result update(MappedInputManager& input, const unsigned long now) {
    Result upResult = updateOne(input, MappedInputManager::Button::Up, true, up_, now, SETTINGS.sideButtonUpShort,
                                SETTINGS.sideButtonUpLong);
    Result downResult = updateOne(input, MappedInputManager::Button::Down, false, down_, now,
                                  SETTINGS.sideButtonDownShort, SETTINGS.sideButtonDownLong);
    Result leftResult = updateOne(input, MappedInputManager::Button::Left, true, left_, now, frontShortAction(true),
                                  SETTINGS.frontButtonLeftLong);
    Result rightResult = updateOne(input, MappedInputManager::Button::Right, false, right_, now,
                                   frontShortAction(false), SETTINGS.frontButtonRightLong);
    leftResult.front = rightResult.front = true;
#if FREEINK_DEVICE_METALIO_EINK4_PLUS
    if (selectTapPending_) {
      if (input.isPressed(MappedInputManager::Button::Confirm)) {
        selectSecondDown_ = true;
      } else if (selectSecondDown_) {
        // The second press never reached queueSelectShortAction(): the reader
        // ran its long press. That hold replaces the pending short press.
        selectTapPending_ = selectSecondDown_ = false;
      } else if (millis() - selectTapAt_ >= SELECT_DOUBLE_PRESS_MS) {
        selectTapPending_ = false;
        selectAction_ = SETTINGS.selectButtonShort;
        selectActionQueued_ = true;
      }
    }
    if (selectActionQueued_) {
      // Reported as a plain side press: none of the Select key's actions
      // depend on which key it was.
      selectActionQueued_ = false;
      Result selectResult;
      selectResult.consumed = selectResult.triggered = true;
      selectResult.action = selectAction_;
      return selectResult;
    }
#endif
    if (leftResult.triggered) return leftResult;
    if (rightResult.triggered) return rightResult;
    if (upResult.triggered) return upResult;
    if (downResult.triggered) return downResult;
    upResult.consumed = upResult.consumed || downResult.consumed || leftResult.consumed || rightResult.consumed;
    return upResult;
  }

 private:
  struct ButtonState {
    unsigned long pressedAt = 0;
    bool tracking = false;
    bool actionFired = false;
  };
  ButtonState up_;
  ButtonState down_;
  ButtonState left_;
  ButtonState right_;
#if FREEINK_DEVICE_METALIO_EINK4_PLUS
  // Longest pause between the two presses of a double press, as for the Home key's double tap.
  static constexpr unsigned long SELECT_DOUBLE_PRESS_MS = 300;
  bool selectActionQueued_ = false;
  uint8_t selectAction_ = CrossPointSettings::IGNORE;
  // First press of a possible double press, its release time, and whether the key went down again.
  bool selectTapPending_ = false;
  bool selectSecondDown_ = false;
  unsigned long selectTapAt_ = 0;
#endif

  static Result updateOne(MappedInputManager& input, const MappedInputManager::Button button, const bool up,
                          ButtonState& state, const unsigned long now, const uint8_t shortAction,
                          const uint8_t longAction) {
    Result result;
    result.up = up;
    const bool pressEdge = input.wasPressed(button);
    if (pressEdge) {
      state.pressedAt = now;
      state.tracking = true;
      state.actionFired = false;
    }
    if (!state.tracking) return result;

    result.consumed = true;
    const bool pressed = input.isPressed(button);
    const bool released = input.wasReleased(button);
    const bool immediatePageTurn =
        longAction == CrossPointSettings::IGNORE &&
        (shortAction == CrossPointSettings::PAGE_TURN || shortAction == CrossPointSettings::PREVIOUS_PAGE);
    if (pressEdge && immediatePageTurn) {
      state.actionFired = true;
      result.triggered = true;
      result.action = shortAction;
      // A page turn can open the end-of-book menu before release. Suppress at
      // the input layer so earlier menu handlers cannot reuse this press.
      if (button == MappedInputManager::Button::Left || button == MappedInputManager::Button::Right)
        input.suppressNextFrontRelease(button);
      else
        input.suppressNextSideRelease(button);
    } else if (!state.actionFired && longAction != CrossPointSettings::IGNORE &&
               now - state.pressedAt >= ReaderUtils::SKIP_HOLD_MS && (pressed || released)) {
      state.actionFired = true;
      result.triggered = true;
      result.longPress = true;
      result.action = longAction;
    } else if (released) {
      if (!state.actionFired) {
        result.triggered = true;
        result.action = shortAction;
      }
    }
    if (!pressed) state.tracking = false;
    return result;
  }
};
