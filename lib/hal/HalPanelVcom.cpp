#include "HalPanelVcom.h"

#if FREEINK_DEVICE_METALIO_EINK4_PLUS && !defined(SIMULATOR)

#include <Logging.h>
#include <MetalioPlusPanelVcom.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>

#include <atomic>

namespace HalPanelVcom {
namespace {

static_assert(DEFAULT_MV == freeink::metalioplus::DEFAULT_VCOM_MV, "default VCOM differs from the SDK's");
static_assert(MIN_MV == freeink::metalioplus::MIN_VCOM_MV && MAX_MV == freeink::metalioplus::MAX_VCOM_MV,
              "VCOM limits differ from the SDK's");

std::atomic<RecordState> state{RecordState::Idle};
std::atomic<uint16_t> recordMv{0};

void readRecordTask(void*) {
  // Static: one read runs at a time (guarded by `state`), and this keeps the
  // 316-byte result off the 4 KB task stack.
  static freeink::metalioplus::PanelRecord record;
  const auto result = freeink::metalioplus::readPanelRecord(record);
  switch (result) {
    case freeink::metalioplus::PanelRecordResult::Found:
      recordMv.store(static_cast<uint16_t>(record.vcomMv));
      LOG_INF("VCOM", "Factory record: %d mV, panel %s (chip %s)", record.vcomMv, record.panelId,
              record.chipVersion[0] ? record.chipVersion : "version unknown");
      state.store(RecordState::Found);
      break;
    case freeink::metalioplus::PanelRecordResult::NoRecord:
      LOG_INF("VCOM", "No factory record (chip %s); it sent: %s",
              record.chipVersion[0] ? record.chipVersion : "version unknown", record.transcript);
      state.store(RecordState::NoRecord);
      break;
    case freeink::metalioplus::PanelRecordResult::NoAnswer:
      LOG_ERR("VCOM", "Bluetooth audio chip did not answer; factory record not read");
      state.store(RecordState::NoAnswer);
      break;
  }
  vTaskDelete(nullptr);
}

}  // namespace

bool setMv(const uint16_t mv) {
  if (mv == currentMv()) return true;
  if (!freeink::metalioplus::setPanelVcomMv(mv)) {
    LOG_ERR("VCOM", "Rejected %u mV (allowed %u..%u in steps of 10)", mv, MIN_MV, MAX_MV);
    return false;
  }
  LOG_INF("VCOM", "Panel VCOM %u mV from the next frame", mv);
  return true;
}

uint16_t currentMv() { return static_cast<uint16_t>(freeink::metalioplus::panelVcomMv()); }

bool startRecordRead() {
  RecordState expected = state.load();
  if (expected == RecordState::Reading) return true;
  if (!state.compare_exchange_strong(expected, RecordState::Reading)) return true;
  // 4096 bytes: the UART driver calls plus snprintf; the result is static.
  if (xTaskCreate(readRecordTask, "PanelVcomRead", 4096, nullptr, 1, nullptr) != pdPASS) {
    LOG_ERR("VCOM", "Could not start the factory record read");
    state.store(RecordState::Idle);
    return false;
  }
  return true;
}

RecordState recordState(uint16_t* mv) {
  const RecordState current = state.load();
  if (mv && current == RecordState::Found) *mv = recordMv.load();
  return current;
}

}  // namespace HalPanelVcom

#else

namespace HalPanelVcom {
bool setMv(uint16_t) { return false; }
uint16_t currentMv() { return 0; }
bool startRecordRead() { return false; }
RecordState recordState(uint16_t*) { return RecordState::Idle; }
}  // namespace HalPanelVcom

#endif
