#include "nanovoice_api.h"

#include <esp_heap_caps.h>
#include <esp_pthread.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>

#include <memory>

#include "atom_synthesizer.h"
#include "parallel.h"

namespace nanovoice {
namespace {
inflect::AtomSynthesizer* g_synth = nullptr;
// Held from load() to unload(), so each speak() reuses one helper thread
// instead of creating one (and its stack) per call.
std::unique_ptr<inflect::ParallelScope> g_parallel;

// ParallelScope runs half of each matrix step, the noise branch and half of the
// FIR on a std::thread, on the core the caller does not use. It shares that core
// with the reader's loop and render tasks
// at their priority (1): below them, a loop that spins while a chapter builds would
// stop it in the middle of a step, and synthesis with it.
constexpr int HELPER_CORE = 1;
constexpr int HELPER_PRIORITY = 1;
constexpr size_t HELPER_STACK_BYTES = 8 * 1024;
constexpr char HELPER_NAME[] = "tts_helper";
// The helper's stack comes from PSRAM: main internal RAM is short while the
// speaker is on. The helper only does arithmetic; it never touches flash.
constexpr uint32_t HELPER_STACK_CAPS = MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT;

void configureHelperThread() {
  esp_pthread_cfg_t cfg = esp_pthread_get_default_config();
  cfg.stack_size = HELPER_STACK_BYTES;
  cfg.prio = HELPER_PRIORITY;
  cfg.inherit_cfg = false;
  cfg.thread_name = HELPER_NAME;
  cfg.stack_alloc_caps = HELPER_STACK_CAPS;
  cfg.pin_to_core = HELPER_CORE;
  esp_pthread_set_cfg(&cfg);
}
}  // namespace

bool load(const char* modelPath, const char* lexiconPath) {
  if (g_synth) return true;
  try {
    auto* synth = new inflect::AtomSynthesizer();
    if (!synth->load(modelPath, lexiconPath)) {
      delete synth;
      return false;
    }
    g_synth = synth;
  } catch (...) {
    return false;
  }
  try {
    configureHelperThread();
    g_parallel = std::make_unique<inflect::ParallelScope>();
  } catch (...) {
    // No helper: synthesis runs on one core.
  }
  return true;
}

size_t helperStackHeadroom() {
  const TaskHandle_t helper = xTaskGetHandle(HELPER_NAME);
  return helper ? uxTaskGetStackHighWaterMark(helper) : 0;
}

void unload() {
  g_parallel.reset();
  delete g_synth;
  g_synth = nullptr;
}

bool speak(const char* text, const int speaker, const int maxFrames, const float pace, const SampleSink sink,
           void* sinkUser, const CancelCheck cancelled, void* cancelUser) {
  if (!g_synth || !text || !sink) return false;
  try {
    inflect::RuntimeConfig config = inflect::runtime_config();
    config.cancelled = cancelled;
    config.cancellation_user = cancelUser;
    inflect::configure_runtime(config);
    configureHelperThread();

    inflect::AtomSynthParams params;
    params.speaker = speaker;
    params.max_frames = maxFrames;
    params.pace = pace;
    return g_synth->synthesize(
        text, params, [sink, sinkUser](const float* samples, size_t count) { sink(samples, count, sinkUser); });
  } catch (...) {
    return false;
  }
}

}  // namespace nanovoice
