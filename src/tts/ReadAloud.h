#pragma once

#include "InkMuxBuild.h"
#if INKMUX_VOICE

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>

#include "Resampler.h"

namespace tts {

// The six voices of the model. The values are stored in the settings: add at the end.
enum class Voice : uint8_t { Cassidy = 0, Mark = 1, Hope = 2, Sophia = 3, James = 4, Jasper = 5, Count };
// How fast the voice speaks. Normal is the voice's own pace.
enum class Speed : uint8_t { Slow = 0, Normal = 1, Fast = 2, Faster = 3 };
// InkMux: which voice reads. Automatic: MiniMux's natural voice while there is Wi-Fi, this reader's own voice when
// there is none, changing over in the middle of a page if Wi-Fi goes. The values are stored in the settings.
enum class Engine : uint8_t { Automatic = 0, Offline = 1, Online = 2 };
enum class Failure : uint8_t { None, Speaker, NoVoiceFiles, OfflineEnglishOnly, NoWifi };

// From Zentalio (mikstraz/Zentalio, src/tts, MIT), with the online voice added for InkMux (2026-12-27).
//
// Reads book text aloud. The reader queues the text of each page in reading
// order; a worker task speaks it through the speaker and reports each page
// whose audio has finished playing, so the reader can turn the page.
//
// Threads: the reader calls the public methods; the worker synthesizes and
// fills a PSRAM ring buffer; AudioManager's task drains it at 16 kHz.
class ReadAloud {
 public:
  static constexpr size_t MAX_PENDING_PAGES = 2;

  // Starts the worker. False if a previous worker is still finishing a piece
  // or memory is short. Voice and speaker problems show up as hasFailed().
  // `spanish`: the book's language. The voice on the reader speaks English only.
  bool start(Voice voice, uint8_t volumePercent, Speed speed, Engine engine, bool spanish);
  Failure failure() const { return failure_; }
  // Silences the speaker at once. The worker exits after its current piece.
  void stop();
  // stop(), then waits up to timeoutMs for the worker and powers the speaker
  // down. For deep sleep.
  void shutdown(uint32_t timeoutMs);
  void setVolume(uint8_t volumePercent);
  // Paused: the speaker plays silence and the place in the text is kept. The
  // worker goes on preparing speech until its buffer is full.
  void setPaused(bool paused) { paused_ = paused; }
  bool isPaused() const { return paused_; }

  bool isActive() const { return active_; }
  // False from start() until the worker has ended and let go of the speaker, which
  // can be some seconds after stop().
  bool isIdle() const { return !active_ && !workerRunning_; }
  // Audio is waiting to be played and is not paused: with the reader covered by
  // another screen, reading continues only until the queued pages run out.
  bool isSpeaking() const {
    return active_ && !failed_ && !paused_ &&
           written_.load(std::memory_order_acquire) != played_.load(std::memory_order_acquire);
  }
  // False from start() until the first sound has left for the speaker: the voice
  // is being loaded and the first piece prepared, which takes some seconds.
  bool hasSpoken() const { return played_.load(std::memory_order_acquire) != 0; }
  // The piece being spoken now, as a byte range of all the text queued since
  // start(). False when no piece is playing (before the first one, between pages
  // with nothing queued, after the last).
  bool spokenText(uint32_t& textStart, uint32_t& textEnd);
  // Home's Read aloud button: the reader starts reading once its page is shown.
  void requestStartOnOpen() { startOnOpen_ = true; }
  bool startOnOpenRequested() const { return startOnOpen_; }
  bool takeStartOnOpen() {
    const bool requested = startOnOpen_;
    startOnOpen_ = false;
    return requested;
  }
  bool hasFailed() const { return failed_; }

  // Text of the next page. chapterEnd also speaks an unfinished last sentence.
  void queuePage(std::string text, bool chapterEnd);
  size_t pagesPending() const { return pagesQueued_ - pagesFinished_; }
  // True once for each queued page whose audio has played to the end.
  bool takeFinishedPage();

 private:
  bool openOnline();
  bool openOffline();
  bool speakOnline(const std::string& piece);
  bool speakOffline(const std::string& piece);
  static void workerEntry(void* self);
  void workerMain();
  bool popPage(std::string& text, bool& chapterEnd);
  void pushMarker(uint32_t endSample);
  void openPiece(uint32_t textStart, uint32_t textEnd, uint32_t startSample);
  void closePiece(uint32_t endSample);
  static void onSamples(const float* samples, size_t count, void* self);
  static bool isCancelled(void* self);
  void writeRing(const int16_t* samples, size_t count);
  int readStream(uint8_t* dst, size_t len);
  bool seekStream(size_t pos);
  bool waitForWorker(uint32_t timeoutMs) const;

  // Set by the reader thread.
  std::atomic<bool> active_{false};
  std::atomic<bool> stopRequested_{false};
  std::atomic<bool> paused_{false};
  size_t pagesQueued_ = 0;
  size_t pagesFinished_ = 0;
  Voice voice_ = Voice::Cassidy;
  Speed speed_ = Speed::Normal;
  uint8_t volume_ = 70;
  Engine engine_ = Engine::Automatic;
  bool spanish_ = false;
  std::atomic<Failure> failure_{Failure::None};
  // Worker only.
  struct Online;
  std::unique_ptr<Online> online_;
  bool offlineReady_ = false;

  // Set by the worker.
  std::atomic<bool> workerRunning_{false};
  std::atomic<bool> failed_{false};
  Resampler24To16 resampler_;

  // Ring buffer: the worker advances written_, the audio task played_.
  int16_t* ring_ = nullptr;
  std::atomic<uint32_t> written_{0};
  std::atomic<uint32_t> played_{0};
  size_t streamPos_ = 0;

  // Pages handed over to the worker, and the sample count at which each
  // spoken page ends. Guarded by lock_.
  void* lock_ = nullptr;  // SemaphoreHandle_t
  bool startOnOpen_ = false;
  std::string pageText_[MAX_PENDING_PAGES];
  bool pageChapterEnd_[MAX_PENDING_PAGES] = {};
  size_t pageHead_ = 0;
  size_t pageCount_ = 0;
  uint32_t markers_[MAX_PENDING_PAGES + 1] = {};
  size_t markerHead_ = 0;
  size_t markerCount_ = 0;

  // Pieces whose audio has not finished playing, oldest first. The ring buffer
  // holds 20 s of speech, so more than MAX_PIECES would have to be under a second
  // each; one that does not fit is left out and is spoken without being reported.
  // Guarded by lock_.
  struct Piece {
    uint32_t textStart;
    uint32_t textEnd;
    uint32_t startSample;
    uint32_t endSample;
    bool open;  // still being made: endSample is not known yet
  };
  static constexpr size_t MAX_PIECES = 32;
  Piece pieces_[MAX_PIECES] = {};
  size_t pieceHead_ = 0;
  size_t pieceCount_ = 0;
};

extern ReadAloud readAloud;

}  // namespace tts

#endif  // INKMUX_VOICE
