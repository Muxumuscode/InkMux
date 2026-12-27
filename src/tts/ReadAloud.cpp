#include "ReadAloud.h"

#if INKMUX_VOICE

#include <AudioManager.h>
#include <Logging.h>
#include <SecureHttpClient.h>
#include <esp_freertos_hooks.h>
#include <esp_heap_caps.h>
#include <freertos/FreeRTOS.h>
#include <freertos/idf_additions.h>
#include <freertos/semphr.h>
#include <freertos/task.h>
#include <nanovoice_api.h>

#include <algorithm>
#include <atomic>
#include <cstring>
#include <iterator>
#include <vector>

#include "SpeechText.h"
#include "VoiceFiles.h"
#include "minimux/Voice.h"

namespace tts {

ReadAloud readAloud;

struct ReadAloud::Online {
  freeink::SecureHttpClient http;
  minimux::Voice::SpeechSource source;
  bool joined = false;  // this worker turned Wi-Fi on
  bool usable = false;
  uint32_t failedAt = 0;
};

namespace {

freeink::AudioManager speaker;

constexpr uint32_t OUTPUT_RATE = 16000;
// 20 s of speech, 640 KB in PSRAM: enough to cover the slowest piece.
constexpr uint32_t RING_SAMPLES = OUTPUT_RATE * 20;
// About 10 s of speech per piece. Synthesis memory grows with the piece: the
// engine holds three float copies of its audio at 24 kHz (~3 MB for 10 s).
constexpr size_t MAX_PIECE_CHARS = 160;
// Online a piece can be a whole long sentence, which sounds better than one cut in two.
constexpr size_t MAX_ONLINE_PIECE_CHARS = 450;
constexpr uint32_t ONLINE_RETRY_MS = 60000;         // after a failed request
constexpr uint32_t NO_WIFI_MEMORY_MS = 10 * 60000;  // a join that failed is not tried again at each start
constexpr int MAX_FRAMES = 80 * 20;                 // 80 frames per second; 20 s hard cap
// Length of each sound for tts::Speed, against the voice's own: 0.85, 1, 1.15
// and 1.3 times its pace. A 160-byte piece is about 11 s of speech at the
// voice's own pace, so the slowest stays far below MAX_FRAMES.
constexpr float PACE_OF_SPEED[] = {1.0f / 0.85f, 1.0f, 1.0f / 1.15f, 1.0f / 1.3f};
constexpr uint32_t WORKER_STACK_BYTES = 16 * 1024;
constexpr int WORKER_CORE = 0;
constexpr int MAX_FAILURES_IN_ROW = 3;
// How far ahead of the speaker spokenText() reports: about the time the reader
// needs to draw the page with the new sentence marked.
constexpr uint32_t SPOKEN_LEAD_SAMPLES = OUTPUT_RATE * 3 / 10;
// The worker's stack must be main internal RAM. A plain task stack may come from
// the low-power domain's RAM instead, where the engine's arrays on the stack
// are about 60 times slower to work on.
constexpr uint32_t WORKER_STACK_CAPS = MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA | MALLOC_CAP_8BIT;

// Core 0's idle task keeps its whole time slice even when the worker, which has
// the same priority, is ready: the worker would get half of the core. This hook
// hands the slice over. The idle task still runs every tick, so the watchdog
// that checks it stays fed. The flag is set only while the worker computes, so
// the core can sleep while the worker waits for a page or for room in the ring.
std::atomic<bool> workerWantsCpu{false};

bool giveIdleSliceToWorker() {
  if (!workerWantsCpu.load(std::memory_order_relaxed)) return true;  // the worker waits: the core may sleep
  taskYIELD();
  return false;
}

// While on, every malloc and new in the firmware tries PSRAM first (Zentalio's HalMemory).
void preferPsram(const bool on) { heap_caps_malloc_extmem_enable(on ? 0 : CROSSINK_PSRAM_MALLOC_THRESHOLD); }

// Free and lowest-ever sizes only: both are counters. The largest free block
// needs a heap walk with interrupts off, which a screen update cannot afford.
void logInternalRam(const char* stage) {
  LOG_DBG("TTS", "%s: main RAM %u free (lowest %u), with low-power RAM %u, PSRAM %u", stage,
          static_cast<unsigned>(heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA)),
          static_cast<unsigned>(heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA)),
          static_cast<unsigned>(heap_caps_get_free_size(MALLOC_CAP_INTERNAL)),
          static_cast<unsigned>(heap_caps_get_free_size(MALLOC_CAP_SPIRAM)));
}

// Speaker index of each Voice in the Atom model.
constexpr int SPEAKER_OF_VOICE[] = {2 /* cassidy */, 5 /* mark */,  0 /* hope */,
                                    1 /* sophia */,  3 /* james */, 4 /* jasper */};
static_assert(std::size(SPEAKER_OF_VOICE) == static_cast<size_t>(Voice::Count), "one speaker for each Voice");

// Mono 16-bit PCM at 16 kHz, with a data length no book reaches (18 hours).
constexpr uint8_t WAV_HEADER[] = {'R', 'I', 'F', 'F', 0x14, 0x00, 0x00, 0x80, 'W', 'A',  'V',  'E',  'f',  'm',  't',
                                  ' ', 16,  0,   0,   0,    1,    0,    1,    0,   0x80, 0x3E, 0,    0,    0x00, 0x7D,
                                  0,   0,   2,   0,   16,   0,    'd',  'a',  't', 'a',  0xF0, 0xFF, 0xFF, 0x7F};

class LockGuard {
 public:
  explicit LockGuard(void* lock) : lock_(static_cast<SemaphoreHandle_t>(lock)) { xSemaphoreTake(lock_, portMAX_DELAY); }
  ~LockGuard() { xSemaphoreGive(lock_); }

 private:
  SemaphoreHandle_t lock_;
};

}  // namespace

bool ReadAloud::start(const Voice voice, const uint8_t volumePercent, const Speed speed, const Engine engine,
                      const bool spanish) {
  if (active_) return true;
  if (workerRunning_ && !waitForWorker(6000)) {
    LOG_ERR("TTS", "Previous read-aloud worker still running");
    return false;
  }
  if (!lock_) lock_ = xSemaphoreCreateMutex();
  if (!lock_) return false;

  ring_ = static_cast<int16_t*>(heap_caps_malloc(RING_SAMPLES * sizeof(int16_t), MALLOC_CAP_SPIRAM));
  if (!ring_) {
    LOG_ERR("TTS", "OOM: audio buffer (%u bytes)", static_cast<unsigned>(RING_SAMPLES * sizeof(int16_t)));
    return false;
  }
  voice_ = voice;
  speed_ = speed;
  volume_ = volumePercent;
  engine_ = engine;
  spanish_ = spanish;
  failure_ = Failure::None;
  written_ = 0;
  played_ = 0;
  streamPos_ = 0;
  pagesQueued_ = 0;
  pagesFinished_ = 0;
  pageHead_ = pageCount_ = 0;
  markerHead_ = markerCount_ = 0;
  pieceHead_ = pieceCount_ = 0;
  paused_ = false;
  for (auto& text : pageText_) std::string().swap(text);
  resampler_.reset();
  failed_ = false;
  stopRequested_ = false;
  workerRunning_ = true;
  // Priority 0 (idle): synthesis takes only time the reader leaves free.
  if (xTaskCreatePinnedToCoreWithCaps(workerEntry, "read_aloud", WORKER_STACK_BYTES, this, tskIDLE_PRIORITY, nullptr,
                                      WORKER_CORE, WORKER_STACK_CAPS) != pdPASS) {
    workerRunning_ = false;
    heap_caps_free(ring_);
    ring_ = nullptr;
    LOG_ERR("TTS", "Could not start the read-aloud worker");
    return false;
  }
  active_ = true;
  return true;
}

void ReadAloud::stop() {
  active_ = false;
  stopRequested_ = true;
}

void ReadAloud::shutdown(const uint32_t timeoutMs) {
  stop();
  if (waitForWorker(timeoutMs)) return;  // the worker powered the speaker down
  // Still inside one synthesis step. Only the worker may power the speaker down;
  // sleep turns the amplifier off (HalPowerManager) and resets the chip.
  LOG_ERR("TTS", "Read-aloud worker did not stop in time");
}

void ReadAloud::setVolume(const uint8_t volumePercent) {
  volume_ = volumePercent;
  speaker.setVolume(volumePercent);
}

void ReadAloud::queuePage(std::string text, const bool chapterEnd) {
  if (!active_ || !lock_) return;
  LockGuard guard(lock_);
  if (pageCount_ == MAX_PENDING_PAGES) return;  // caller checks pagesPending()
  const size_t slot = (pageHead_ + pageCount_) % MAX_PENDING_PAGES;
  pageText_[slot] = std::move(text);
  pageChapterEnd_[slot] = chapterEnd;
  ++pageCount_;
  ++pagesQueued_;
}

bool ReadAloud::takeFinishedPage() {
  if (!lock_) return false;
  LockGuard guard(lock_);
  if (markerCount_ == 0) return false;
  // Modular: the counters wrap after 74 hours of speech.
  if (static_cast<int32_t>(played_.load(std::memory_order_acquire) - markers_[markerHead_]) < 0) return false;
  markerHead_ = (markerHead_ + 1) % (MAX_PENDING_PAGES + 1);
  --markerCount_;
  ++pagesFinished_;
  return true;
}

bool ReadAloud::popPage(std::string& text, bool& chapterEnd) {
  LockGuard guard(lock_);
  if (pageCount_ == 0) return false;
  text = std::move(pageText_[pageHead_]);
  chapterEnd = pageChapterEnd_[pageHead_];
  pageHead_ = (pageHead_ + 1) % MAX_PENDING_PAGES;
  --pageCount_;
  return true;
}

void ReadAloud::pushMarker(const uint32_t endSample) {
  LockGuard guard(lock_);
  if (markerCount_ == MAX_PENDING_PAGES + 1) return;
  markers_[(markerHead_ + markerCount_) % (MAX_PENDING_PAGES + 1)] = endSample;
  ++markerCount_;
}

void ReadAloud::openPiece(const uint32_t textStart, const uint32_t textEnd, const uint32_t startSample) {
  LockGuard guard(lock_);
  if (pieceCount_ == MAX_PIECES) return;
  pieces_[(pieceHead_ + pieceCount_) % MAX_PIECES] = {textStart, textEnd, startSample, startSample, true};
  ++pieceCount_;
}

// Closes the piece openPiece() added last. A piece that made no sound is dropped.
void ReadAloud::closePiece(const uint32_t endSample) {
  LockGuard guard(lock_);
  if (pieceCount_ == 0) return;
  Piece& last = pieces_[(pieceHead_ + pieceCount_ - 1) % MAX_PIECES];
  if (!last.open) return;  // the ring was full when it was opened
  last.open = false;
  last.endSample = endSample;
  if (endSample == last.startSample) --pieceCount_;
}

bool ReadAloud::spokenText(uint32_t& textStart, uint32_t& textEnd) {
  if (!lock_ || !active_) return false;
  LockGuard guard(lock_);
  // A little ahead of the speaker: the page needs a moment to show the new place.
  const uint32_t now = played_.load(std::memory_order_acquire) + SPOKEN_LEAD_SAMPLES;
  // Modular comparisons, as in takeFinishedPage().
  while (pieceCount_ != 0) {
    const Piece& first = pieces_[pieceHead_];
    if (first.open || static_cast<int32_t>(now - first.endSample) < 0) break;
    pieceHead_ = (pieceHead_ + 1) % MAX_PIECES;
    --pieceCount_;
  }
  if (pieceCount_ == 0) return false;
  const Piece& first = pieces_[pieceHead_];
  if (static_cast<int32_t>(now - first.startSample) < 0) return false;
  if (first.open && written_.load(std::memory_order_acquire) == first.startSample) return false;  // no sound yet
  textStart = first.textStart;
  textEnd = first.textEnd;
  return true;
}

bool ReadAloud::waitForWorker(const uint32_t timeoutMs) const {
  const TickType_t started = xTaskGetTickCount();
  while (workerRunning_) {
    if (xTaskGetTickCount() - started >= pdMS_TO_TICKS(timeoutMs)) return false;
    vTaskDelay(pdMS_TO_TICKS(20));
  }
  return true;
}

void ReadAloud::workerEntry(void* self) { static_cast<ReadAloud*>(self)->workerMain(); }

void ReadAloud::workerMain() {
  // The engine makes thousands of small allocations. While the worker runs, every
  // malloc and new in the firmware tries PSRAM first, which keeps main RAM for code
  // that asks for it by capability (display, speaker).
  preferPsram(true);
  const bool hooked = esp_register_freertos_idle_hook_for_cpu(giveIdleSliceToWorker, WORKER_CORE) == ESP_OK;
  logInternalRam("worker start");
  // Offline loads only when it is needed: its first piece in Automatic, after Wi-Fi has failed.
  bool ok = engine_ != Engine::Offline && openOnline();
  if (!ok && engine_ == Engine::Online) failure_ = Failure::NoWifi;
  if (!ok && engine_ != Engine::Online) ok = openOffline();
  logInternalRam("voice ready");
  if (ok) {
    ok = speaker.begin();
    logInternalRam(ok ? "speaker ready" : "speaker failed");
    if (!ok) {
      failure_ = Failure::Speaker;
      LOG_ERR("TTS", "Speaker could not be set up (free DMA memory %u bytes)",
              static_cast<unsigned>(heap_caps_get_free_size(MALLOC_CAP_DMA)));
    }
  }
  if (ok) {
    speaker.setVolume(volume_);
    freeink::AudioManager::WavSource source;
    source.read = [this](uint8_t* dst, size_t len) { return readStream(dst, len); };
    source.seek = [this](size_t pos) { return seekStream(pos); };
    ok = !stopRequested_ && speaker.play(source, false);
    if (!ok && !stopRequested_) {
      failure_ = Failure::Speaker;
      LOG_ERR("TTS", "Speaker did not start");
    }
  }
  if (!ok && !stopRequested_) failed_ = true;

  SpeechChunker chunker(online_ ? MAX_ONLINE_PIECE_CHARS : MAX_PIECE_CHARS);
  std::string text;
  std::string piece;
  bool chapterEnd = false;
  int failuresInRow = 0;
  while (ok && !stopRequested_) {
    if (!popPage(text, chapterEnd)) {
      vTaskDelay(pdMS_TO_TICKS(50));
      continue;
    }
    chunker.append(text);
    while (!stopRequested_ && chunker.next(piece, chapterEnd)) {
      const uint32_t startedMs = millis();
      const uint32_t writtenBefore = written_.load(std::memory_order_relaxed);
      // The first samples reach the speaker before speak() returns.
      openPiece(chunker.pieceStart(), chunker.pieceEnd(), writtenBefore);
      bool spoken = false;
      if (online_ && !online_->usable && millis() - online_->failedAt > ONLINE_RETRY_MS) online_->usable = true;
      if (online_ && online_->usable) spoken = speakOnline(piece);
      // A piece whose sound broke off is said again from its start, by the reader's own voice.
      if (!spoken && !stopRequested_ && engine_ != Engine::Online && openOffline()) spoken = speakOffline(piece);
      if (!spoken && !stopRequested_ && online_ && !offlineReady_) spoken = speakOnline(piece);  // the only voice
      if (!spoken && !stopRequested_ && online_ && !offlineReady_) failure_ = Failure::NoWifi;
      closePiece(written_.load(std::memory_order_relaxed));
      // One line per piece: the time spent against the speech it made. The time includes
      // waits for room in the ring, so the two are equal once the ring is full.
      LOG_DBG("TTS", "Piece of %u bytes: %s, %u ms for %u ms of speech; played %u ms; main RAM %u free",
              static_cast<unsigned>(piece.size()),
              spoken           ? "ok"
              : stopRequested_ ? "stopped"
                               : "failed",
              static_cast<unsigned>(millis() - startedMs),
              static_cast<unsigned>((written_.load(std::memory_order_relaxed) - writtenBefore) * 1000ULL / OUTPUT_RATE),
              static_cast<unsigned>(played_.load(std::memory_order_relaxed) * 1000ULL / OUTPUT_RATE),
              static_cast<unsigned>(heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA)));
      if (spoken) {
        failuresInRow = 0;
        continue;
      }
      if (stopRequested_) break;
      // The engine refuses a piece whose audio would clip; skip it.
      LOG_ERR("TTS", "Could not speak %u bytes", static_cast<unsigned>(piece.size()));
      if (++failuresInRow == MAX_FAILURES_IN_ROW) {
        failed_ = true;
        ok = false;
        break;
      }
    }
    pushMarker(written_.load(std::memory_order_relaxed));
  }

  // Returns once the audio task no longer reads the ring, and turns the
  // amplifier off until the next start.
  speaker.powerDown();
  const size_t helperHeadroom = nanovoice::helperStackHeadroom();
  nanovoice::unload();
  if (offlineReady_) voiceFilesRelease();
  offlineReady_ = false;
  if (online_) {
    const bool joined = online_->joined;
    online_.reset();
    if (joined) minimux::Voice::disconnect();
  }
  LOG_INF("TTS", "Read-aloud worker done; stack headroom %u bytes, helper %u",
          static_cast<unsigned>(uxTaskGetStackHighWaterMark(nullptr)), static_cast<unsigned>(helperHeadroom));
  heap_caps_free(ring_);
  ring_ = nullptr;
  if (hooked) esp_deregister_freertos_idle_hook_for_cpu(giveIdleSliceToWorker, WORKER_CORE);
  preferPsram(false);
  workerRunning_ = false;
  vTaskDeleteWithCaps(nullptr);
}

bool ReadAloud::openOnline() {
  static uint32_t noWifiAt = 0;
  auto online = std::make_unique<Online>();
  if (!minimux::Voice::speechSource(online->source, spanish_)) return false;
  // Out and about there is no network: do not make every start wait for one.
  if (engine_ == Engine::Automatic && noWifiAt != 0 && millis() - noWifiAt < NO_WIFI_MEMORY_MS &&
      !minimux::Voice::connected())
    return false;
  if (!minimux::Voice::connect(online->joined)) {
    noWifiAt = std::max<uint32_t>(1, millis());
    return false;
  }
  noWifiAt = 0;
  online->usable = true;
  online_ = std::move(online);
  return true;
}

bool ReadAloud::openOffline() {
  if (offlineReady_) return true;
  if (spanish_) {
    failure_ = Failure::OfflineEnglishOnly;
    return false;
  }
  if (!voiceFilesMount()) {
    failure_ = Failure::NoVoiceFiles;
    return false;
  }
  workerWantsCpu = true;
  offlineReady_ = nanovoice::load((std::string(VOICE_FS_BASE) + "/atom.gguf").c_str(),
                                  (std::string(VOICE_FS_BASE) + "/lexicon.alx").c_str());
  workerWantsCpu = false;
  if (!offlineReady_) {
    LOG_ERR("TTS", "Could not load the voice");
    voiceFilesRelease();
    failure_ = Failure::NoVoiceFiles;
  }
  return offlineReady_;
}

bool ReadAloud::speakOnline(const std::string& piece) {
  if (!minimux::Voice::connected()) {
    online_->usable = false;
    online_->failedAt = millis();
    return false;
  }
  // What the ring has no room for waits here, so that a pause does not leave the server hanging until it gives up.
  std::vector<int16_t> waiting;
  const bool ok = minimux::Voice::fetchSpeech(
      online_->http, online_->source, piece, PACE_OF_SPEED[std::min<size_t>(static_cast<uint8_t>(speed_), 3)],
      [this, &waiting](const std::vector<int16_t>& samples) {
        const uint32_t room = RING_SAMPLES - (written_.load() - played_.load(std::memory_order_acquire));
        if (waiting.empty() && samples.size() <= room) {
          writeRing(samples.data(), samples.size());
        } else {
          waiting.insert(waiting.end(), samples.begin(), samples.end());
        }
        return !stopRequested_;
      },
      [this] { return stopRequested_.load(); });
  if (ok) writeRing(waiting.data(), waiting.size());
  workerWantsCpu = false;  // writeRing() leaves it set, for the engine
  if (!ok && !stopRequested_) {
    LOG_INF("TTS", "No answer from the online voice; the next pieces are read offline");
    online_->usable = false;
    online_->failedAt = millis();
  }
  return ok;
}

bool ReadAloud::speakOffline(const std::string& piece) {
  const int speakerIndex =
      SPEAKER_OF_VOICE[std::min<size_t>(static_cast<uint8_t>(voice_), std::size(SPEAKER_OF_VOICE) - 1)];
  const float pace = PACE_OF_SPEED[std::min<size_t>(static_cast<uint8_t>(speed_), std::size(PACE_OF_SPEED) - 1)];
  // A piece made for the online voice can be longer than the engine's memory allows.
  SpeechChunker chunker(MAX_PIECE_CHARS);
  chunker.append(piece);
  std::string part;
  bool spoken = false;
  while (!stopRequested_ && chunker.next(part, true)) {
    workerWantsCpu = true;
    const bool ok = nanovoice::speak(part.c_str(), speakerIndex, MAX_FRAMES, pace, onSamples, this, isCancelled, this);
    workerWantsCpu = false;
    spoken = ok || spoken;
  }
  return spoken;
}

void ReadAloud::onSamples(const float* samples, const size_t count, void* self) {
  auto* readAloudSelf = static_cast<ReadAloud*>(self);
  constexpr size_t MAX_IN = 512;  // engine contract
  int16_t pcm[Resampler24To16::maxOutput(MAX_IN)];
  for (size_t done = 0; done < count; done += MAX_IN) {
    const size_t n = std::min(MAX_IN, count - done);
    readAloudSelf->writeRing(pcm, readAloudSelf->resampler_.process(samples + done, n, pcm));
  }
}

bool ReadAloud::isCancelled(void* self) { return static_cast<ReadAloud*>(self)->stopRequested_; }

void ReadAloud::writeRing(const int16_t* samples, size_t count) {
  while (count && !stopRequested_) {
    const uint32_t written = written_.load(std::memory_order_relaxed);
    const uint32_t space = RING_SAMPLES - (written - played_.load(std::memory_order_acquire));
    if (space == 0) {
      // Called from inside speak(): let the core sleep while the ring is full.
      workerWantsCpu = false;
      vTaskDelay(pdMS_TO_TICKS(20));
      workerWantsCpu = true;
      continue;
    }
    const uint32_t at = written % RING_SAMPLES;
    const size_t n = std::min<size_t>({count, space, RING_SAMPLES - at});
    std::memcpy(ring_ + at, samples, n * sizeof(int16_t));
    written_.store(written + n, std::memory_order_release);
    samples += n;
    count -= n;
  }
}

// AudioManager's task: header first, then speech, or silence when the worker
// is behind or reading was paused or stopped. Never short, so playback never ends.
int ReadAloud::readStream(uint8_t* dst, const size_t len) {
  size_t done = 0;
  while (streamPos_ < sizeof(WAV_HEADER) && done < len) dst[done++] = WAV_HEADER[streamPos_++];

  const uint32_t played = played_.load(std::memory_order_relaxed);
  uint32_t available = (stopRequested_ || paused_) ? 0 : written_.load(std::memory_order_acquire) - played;
  size_t samples = std::min<size_t>((len - done) / sizeof(int16_t), available);
  uint32_t at = played % RING_SAMPLES;
  for (size_t left = samples; left;) {
    const size_t n = std::min<size_t>(left, RING_SAMPLES - at);
    std::memcpy(dst + done, ring_ + at, n * sizeof(int16_t));
    done += n * sizeof(int16_t);
    at = (at + n) % RING_SAMPLES;
    left -= n;
  }
  played_.store(played + samples, std::memory_order_release);
  std::memset(dst + done, 0, len - done);
  return static_cast<int>(len);
}

bool ReadAloud::seekStream(const size_t pos) {
  if (pos > sizeof(WAV_HEADER)) return false;
  streamPos_ = pos;
  return true;
}

}  // namespace tts

#endif  // INKMUX_VOICE
