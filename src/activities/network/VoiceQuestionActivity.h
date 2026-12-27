#pragma once
#include <string>

#include "activities/Activity.h"
#include "minimux/Voice.h"

// Listens to a spoken question for Ask MiniMux (2026-12-27): recording starts when the screen opens and stops with a
// tap, the Select or Power key, or after 15 seconds. The recording is kept on the SD card (AskMini::VOICE_PATH) and the
// screen finishes with a MenuResult; Back cancels.
class VoiceQuestionActivity final : public Activity {
 public:
  // Dictation: the recording is written down here instead, and the result is a KeyboardResult with the words.
  enum class Purpose : uint8_t { Question, Dictation };
  VoiceQuestionActivity(GfxRenderer& renderer, MappedInputManager& mappedInput, Purpose purpose = Purpose::Question);
  void onEnter() override;
  void onExit() override;
  void loop() override;
  void render(RenderLock&&) override;
  bool preventAutoSleep() override { return state != State::Failed; }

 private:
  enum class State : uint8_t { Starting, Listening, Writing, Failed };
  const Purpose purpose;
  State state = State::Starting;
  std::string message;  // Failed: what went wrong
  minimux::Voice::Recorder recorder;
  void finishRecording();
  void fail(const char* text);
};
