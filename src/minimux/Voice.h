#pragma once
// MiniMux by voice (2026-12-27): a spoken question and a spoken answer, on readers with a microphone and a speaker
// (INKMUX_VOICE in InkMuxBuild.h: the Metalio E-Ink 4 Plus). Other builds compile the empty versions.
//
// Recorder fills a buffer in PSRAM from its own task. Speaker asks for the speech, resamples it as it arrives and
// plays it at the same time, also from its own task, so the answer can be read and paged while it is spoken. The
// speech comes from the brain's /speak (InkMux Prime) or from OpenRouter on the device's own key; both send raw
// 16-bit mono at 24 kHz, and the reader's audio chip takes 16 kHz only (lib/MiniMux SpeechResampler).
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "InkMuxBuild.h"

namespace freeink {
class SecureHttpClient;
}

namespace minimux::Voice {
constexpr bool kAvailable = INKMUX_VOICE != 0;
constexpr uint32_t MAX_RECORD_MS = 15000;  // the brain takes at most about 15 s
constexpr uint32_t MIN_RECORD_MS = 500;    // shorter is a slip of the finger; the brain refuses it too

class Recorder {
 public:
  Recorder();
  ~Recorder();
  Recorder(const Recorder&) = delete;
  Recorder& operator=(const Recorder&) = delete;
  // Starts the microphone (about 0.7 s: the audio chip's setup). False when it cannot.
  bool begin();
  uint32_t recordedMs() const;
  bool full() const { return recordedMs() >= MAX_RECORD_MS; }
  bool failed() const;  // the microphone stopped answering
  // Stops, and returns the recording as a 16 kHz mono WAV; empty when it is shorter than MIN_RECORD_MS.
  std::vector<uint8_t> finish();

 private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
};

// Where speech comes from. `url` and the headers of the brain, or OpenRouter when `openRouterKey` is set.
struct SpeechSource {
  std::string url;
  std::string header, token;
  std::string openRouterKey;
  bool spanish = false;
};

// Writes down a recording (dictation on the on-screen keyboard): the brain's /transcribe, or OpenRouter on the
// device's key. Joins the last Wi-Fi network when there is no connection, and turns Wi-Fi off again after. Blocks for
// some seconds. Nothing is asked and nothing is kept.
enum class Dictation : uint8_t { Ok, NothingHeard, NoWifi, Failed };
bool canDictate();  // MiniMux is set up, and a network has been joined before
Dictation dictate(const std::vector<uint8_t>& wav, std::string& text);

// The brain's /speak, or OpenRouter on the device's key. False when MiniMux is not set up.
bool speechSource(SpeechSource& out, bool spanish);
bool connected();
// Joins the last Wi-Fi network when there is no connection (`joined`: this call turned Wi-Fi on). Blocks.
bool connect(bool& joined);
void disconnect();
// One piece of speech (up to about 600 bytes), as 16 kHz samples while they arrive. `pace` scales the length of every
// sound (OpenRouter only; the brain has one pace). False when it failed or `stopped`.
bool fetchSpeech(freeink::SecureHttpClient& http, const SpeechSource& source, const std::string& text, float pace,
                 const std::function<bool(const std::vector<int16_t>&)>& onSamples,
                 const std::function<bool()>& stopped);

class Speaker {
 public:
  Speaker();
  ~Speaker();  // stops
  Speaker(const Speaker&) = delete;
  Speaker& operator=(const Speaker&) = delete;
  // Speaks `text`. `http` is used from the speaker's task until busy() is false: leave it alone until then.
  bool start(freeink::SecureHttpClient& http, SpeechSource source, const std::string& text, uint8_t volume);
  bool busy() const;
  void stop();  // returns when the task is gone

 private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
};
}  // namespace minimux::Voice
