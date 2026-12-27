#pragma once

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>

namespace tts {

// Converts the engine's 24 kHz float audio to the speaker's 16 kHz 16-bit
// PCM: upsample by 2, low-pass the 48 kHz stream, keep every third sample. The two
// polyphase branches need only the even or the odd taps.
class Resampler24To16 {
 public:
  static constexpr size_t TAPS = 64;  // 48 kHz taps; 32 multiplies per output

  Resampler24To16() {
    // Windowed sinc, cut off at 6.8 kHz, below the 8 kHz output Nyquist limit.
    constexpr double PI_RADIANS = 3.14159265358979323846;  // Arduino defines PI as a macro
    constexpr double CUTOFF = 6800.0 / 48000.0;
    double sum = 0;
    for (size_t k = 0; k < TAPS; ++k) {
      const double x = static_cast<double>(k) - (TAPS - 1) / 2.0;
      const double sinc = x == 0 ? 2 * CUTOFF : std::sin(2 * PI_RADIANS * CUTOFF * x) / (PI_RADIANS * x);
      const double window = 0.54 - 0.46 * std::cos(2 * PI_RADIANS * k / (TAPS - 1));
      taps_[k] = static_cast<float>(sinc * window);
      sum += taps_[k];
    }
    // Unity gain per branch: zero-stuffing halves the signal, so sum to 2.
    for (float& tap : taps_) tap = static_cast<float>(tap * 2.0 / sum);
    reset();
  }

  void reset() {
    std::memset(history_, 0, sizeof(history_));
    pending_ = 0;
  }

  // Upper bound of outputs for `count` inputs.
  static constexpr size_t maxOutput(size_t count) { return (count + 2) / 3 * 2; }

  // Returns the number of samples written to out (at most maxOutput(count)).
  size_t process(const float* in, const size_t count, int16_t* out) {
    size_t written = 0;
    for (size_t i = 0; i < count; ++i) {
      history_[HISTORY - 3 + pending_] = in[i];
      if (++pending_ < 3) continue;
      // Newest group x[3g..3g+2] sits at history_[HISTORY-3..HISTORY-1].
      constexpr size_t G = HISTORY - 3;
      float even = 0;
      float odd = 0;
      for (size_t j = 0; j < TAPS / 2; ++j) {
        even += taps_[2 * j] * history_[G - j];         // y[2g]   = sum h[2j]   x[3g - j]
        odd += taps_[2 * j + 1] * history_[G + 1 - j];  // y[2g+1] = sum h[2j+1] x[3g + 1 - j]
      }
      out[written++] = toPcm(even);
      out[written++] = toPcm(odd);
      std::memmove(history_, history_ + 3, (HISTORY - 3) * sizeof(float));
      pending_ = 0;
    }
    return written;
  }

 private:
  static constexpr size_t HISTORY = TAPS / 2 + 3;

  static int16_t toPcm(const float v) {
    const float scaled = v * 32767.0f;
    if (scaled >= 32767.0f) return 32767;
    if (scaled <= -32768.0f) return -32768;
    return static_cast<int16_t>(std::lrintf(scaled));
  }

  float taps_[TAPS];
  float history_[HISTORY];
  size_t pending_ = 0;
};

}  // namespace tts
