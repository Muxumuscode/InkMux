// Runtime hooks for the vendored Atom path. Upstream defines these in
// synthesizer.cpp, which also links the v1 acoustic model and vocoder.
#include <esp_cpu.h>
#include <esp_heap_caps.h>
#include <esp_log.h>
#include <esp_timer.h>

#include <cstdarg>
#include <cstdio>
#include <cstdlib>

#include "../ggml/include/ggml-backend.h"
#include "inflect-nano.h"

// ggml-backend.cpp asks whether a buffer belongs to the multi-device "meta"
// backend (ggml-backend-meta.cpp, ~2,300 lines). That backend is not vendored,
// so no such buffer can exist.
extern "C" bool ggml_backend_buffer_is_meta(ggml_backend_buffer_t) { return false; }

namespace inflect {
namespace {
RuntimeConfig g_runtime_config;

// Work buffers come from PSRAM. On the E-Ink4-Plus matrix work on PSRAM (through
// the data cache) measured as fast as on main internal RAM, which is short
// while the reader, the display and the speaker run. So the engine's
// "internal preferred" buffers are served from PSRAM too, and its comments about
// internal scratch buffers do not hold on this port. Internal RAM is the fallback
// for small buffers and the only source for "internal required" ones, and then
// only main RAM: without MALLOC_CAP_DMA the heap also hands out the low-power
// domain's RAM, where the same work measured about 60 times slower.
constexpr uint32_t FAST_INTERNAL = MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA | MALLOC_CAP_8BIT;
constexpr size_t INTERNAL_SCRATCH_LIMIT = 8 * 1024;

void* allocScratch(const size_t bytes, const ScratchMemoryKind kind) {
  if (kind == ScratchMemoryKind::InternalRequired) return heap_caps_malloc(bytes, FAST_INTERNAL);
  if (void* p = heap_caps_malloc(bytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT)) return p;
  if (kind == ScratchMemoryKind::Psram || bytes > INTERNAL_SCRATCH_LIMIT) return nullptr;
  return heap_caps_malloc(bytes, FAST_INTERNAL);
}
}  // namespace

void configure_runtime(const RuntimeConfig& config) { g_runtime_config = config; }

const RuntimeConfig& runtime_config() { return g_runtime_config; }

BackendBufferType runtime_weight_buffer_type() {
  if (g_runtime_config.weight_buffer_type) {
    if (BackendBufferType buft = g_runtime_config.weight_buffer_type()) return buft;
  }
  return ggml_backend_cpu_buffer_type();
}

uint32_t runtime_now_ms() {
  return g_runtime_config.now_ms ? g_runtime_config.now_ms() : static_cast<uint32_t>(esp_timer_get_time() / 1000);
}

uint32_t runtime_now_cycles() {
  return g_runtime_config.now_cycles ? g_runtime_config.now_cycles() : esp_cpu_get_cycle_count();
}

void* runtime_alloc_scratch(const size_t bytes, const ScratchMemoryKind kind) {
  return g_runtime_config.scratch_alloc ? g_runtime_config.scratch_alloc(bytes, kind) : allocScratch(bytes, kind);
}

void runtime_free_scratch(void* ptr) {
  if (!ptr) return;
  if (g_runtime_config.scratch_free) {
    g_runtime_config.scratch_free(ptr);
    return;
  }
  heap_caps_free(ptr);
}

void runtime_trace_heap(const char* label) {
  if (g_runtime_config.trace_heap) g_runtime_config.trace_heap(label);
}

void runtime_log(const char* format, ...) {
  char line[256];
  va_list args;
  va_start(args, format);
  std::vsnprintf(line, sizeof(line), format, args);
  va_end(args);
  if (g_runtime_config.log) {
    g_runtime_config.log(line);
  } else {
    ESP_LOGD("NanoVoice", "%s", line);
  }
}

bool runtime_cancelled() {
  return g_runtime_config.cancelled && g_runtime_config.cancelled(g_runtime_config.cancellation_user);
}
}  // namespace inflect
