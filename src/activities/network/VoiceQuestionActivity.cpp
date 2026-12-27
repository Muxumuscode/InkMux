#include "VoiceQuestionActivity.h"

#include <GfxRenderer.h>
#include <I18n.h>
#include <Logging.h>

#include <algorithm>

#include "MappedInputManager.h"
#include "components/MiniMuxFace.h"
#include "components/TouchHeaderBackButton.h"
#include "components/UITheme.h"
#include "fontIds.h"
#include "minimux/AskMini.h"

VoiceQuestionActivity::VoiceQuestionActivity(GfxRenderer& renderer, MappedInputManager& mappedInput,
                                             const Purpose purpose)
    : Activity("VoiceQuestion", renderer, mappedInput), purpose(purpose) {}

void VoiceQuestionActivity::onEnter() {
  Activity::onEnter();
  // The microphone first (0.7 s): "Listening" on the screen has to be true.
  if (!recorder.begin()) {
    fail(tr(STR_ASK_VOICE_NO_MIC));
    return;
  }
  state = State::Listening;
  requestUpdate();
}

void VoiceQuestionActivity::onExit() {
  Activity::onExit();
  recorder.finish();  // after Back: stops the microphone and drops the recording
}

void VoiceQuestionActivity::fail(const char* text) {
  {
    RenderLock lock(*this);
    state = State::Failed;
    message = text;
  }
  requestUpdate();
}

void VoiceQuestionActivity::finishRecording() {
  const auto wav = recorder.finish();
  if (wav.empty()) {
    fail(tr(STR_ASK_VOICE_NOT_HEARD));
    return;
  }
  if (purpose == Purpose::Dictation) {
    {
      RenderLock lock(*this);
      state = State::Writing;
    }
    requestUpdateAndWait();
    std::string text;
    switch (minimux::Voice::dictate(wav, text)) {
      case minimux::Voice::Dictation::Ok:
        setResult(KeyboardResult{std::move(text)});
        finish();
        return;
      case minimux::Voice::Dictation::NothingHeard:
        fail(tr(STR_ASK_VOICE_NOT_HEARD));
        return;
      case minimux::Voice::Dictation::NoWifi:
        fail(tr(STR_DICTATE_NO_WIFI));
        return;
      case minimux::Voice::Dictation::Failed:
        fail(tr(STR_DICTATE_FAILED));
        return;
    }
    return;
  }
  if (!AskMini::saveVoice(wav)) {
    fail(tr(STR_ASK_MINI_SAVE_FAILED));
    return;
  }
  setResult(MenuResult{});
  finish();
}

void VoiceQuestionActivity::loop() {
  if (mappedInput.wasReleased(MappedInputManager::Button::Back) ||
      (mappedInput.hasTouch() && TouchHeaderBackButton::wasTapped(mappedInput, renderer))) {
    ActivityResult cancelled;
    cancelled.isCancelled = true;
    setResult(std::move(cancelled));
    finish();
    return;
  }
  int x = 0;
  int y = 0;
  const bool pressed = mappedInput.wasReleased(MappedInputManager::Button::Confirm) ||
                       (mappedInput.hasTouch() && mappedInput.wasScreenTapped(x, y));
  if (state == State::Failed) {
    if (!pressed) return;
    // Try again.
    if (!recorder.begin()) return;
    {
      RenderLock lock(*this);
      state = State::Listening;
    }
    requestUpdate();
    return;
  }
  if (state != State::Listening) return;
  if (recorder.failed()) {
    recorder.finish();
    fail(tr(STR_ASK_VOICE_NO_MIC));
    return;
  }
  if (pressed || recorder.full()) finishRecording();
}

void VoiceQuestionActivity::render(RenderLock&&) {
  if (state == State::Starting) return;
  renderer.clearScreen();
  const auto& metrics = UITheme::getInstance().getMetrics();
  const Rect safe = UITheme::getInstance().getScreenSafeArea(renderer, !mappedInput.hasTouch(), false);
  const Rect header = mappedInput.hasTouch() ? TouchHeaderBackButton::headerRect(renderer, mappedInput)
                                             : UITheme::getHeaderRect(renderer, metrics.headerHeight, safe);
  const char* title = purpose == Purpose::Dictation ? tr(STR_DICTATE) : tr(STR_ASK_MINI);
  if (mappedInput.hasTouch()) {
    TouchHeaderBackButton::draw(renderer, header, title, false);
  } else {
    GUI.drawHeader(renderer, header, title);
  }
  const bool failed = state == State::Failed;
  const bool writing = state == State::Writing;
  const int faceSize = std::min(safe.width, safe.height) / 3;
  const int faceY = safe.y + safe.height / 2 - faceSize - metrics.verticalSpacing;
  drawMiniMuxFace(renderer, safe.x + (safe.width - faceSize) / 2, faceY, faceSize,
                  failed ? MiniMuxMood::Error : MiniMuxMood::Idle);
  int textY = safe.y + safe.height / 2 + metrics.verticalSpacing;
  const std::string main = renderer.truncatedText(UI_12_FONT_ID,
                                                  failed    ? message.c_str()
                                                  : writing ? tr(STR_DICTATE_WRITING)
                                                            : tr(STR_ASK_VOICE_LISTENING),
                                                  safe.width - 2 * metrics.contentSidePadding, EpdFontFamily::BOLD);
  renderer.drawCenteredText(UI_12_FONT_ID, textY, main.c_str(), true, EpdFontFamily::BOLD);
  textY += renderer.getLineHeight(UI_12_FONT_ID) + metrics.verticalSpacing;
  if (!writing)
    renderer.drawCenteredText(UI_10_FONT_ID, textY, failed ? tr(STR_ASK_VOICE_TRY_AGAIN) : tr(STR_ASK_VOICE_TAP_DONE));
  renderer.displayBuffer();
}
