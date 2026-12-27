#pragma once

#include <cstddef>
#include <cstdint>

// Exception-free entry points for firmware built with -fno-exceptions. Each
// call catches the engine's exceptions and reports failure instead.
namespace nanovoice {

constexpr uint32_t SAMPLE_RATE = 24000;

using SampleSink = void (*)(const float* samples, size_t count, void* user);
using CancelCheck = bool (*)(void* user);

// Opens the model and the pronunciation lexicon. The lexicon stays open and
// is read on demand. Returns true if already loaded.
bool load(const char* modelPath, const char* lexiconPath);
void unload();
// Least free stack of the helper thread so far, in bytes; 0 without a helper.
size_t helperStackHeadroom();

// Speaks text as mono float samples (SAMPLE_RATE) passed to sink in pieces of
// up to 512. Keep text short: memory grows with the longest sentence, capped
// by maxFrames (80 frames per second). pace scales the length of every sound:
// 1 is the voice's own pace, 0.8 speaks a quarter faster. Returns false on
// failure or when cancelled() turned true; sink may already have received
// part of the audio.
bool speak(const char* text, int speaker, int maxFrames, float pace, SampleSink sink, void* sinkUser,
           CancelCheck cancelled, void* cancelUser);

}  // namespace nanovoice
