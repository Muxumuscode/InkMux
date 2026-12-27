#include "ChargingBookPreparation.h"

#include <Epub/Section.h>
#include <FsHelpers.h>
#include <HalGPIO.h>
#include <HalStorage.h>
#include <Logging.h>
#include <MemoryBudget.h>

#include <algorithm>
#include <array>

#ifndef SIMULATOR
#include <InputWake.h>
#endif

#include "CrossPointSettings.h"
#include "CrossPointState.h"
#include "RecentBooksStore.h"
#include "SleepActivity.h"
#include "activities/home/BookActions.h"
#include "activities/reader/EpubReaderActivity.h"
#include "util/FolderBookIterator.h"

namespace {
constexpr char FRAME_SNAPSHOT[] = "/.crosspoint/charging_frame.tmp";

bool saveFrameSnapshot(const GfxRenderer& renderer) {
  HalFile file;
  if (!Storage.openFileForWrite("CHG", FRAME_SNAPSHOT, file)) return false;
  const auto size = renderer.getBufferSize();
  const bool written = file.write(renderer.getFrameBuffer(), size) == size;
  const bool closed = file.close();
  if (written && closed) return true;
  Storage.remove(FRAME_SNAPSHOT);
  LOG_ERR("CHG", "Cannot save sleep screen to SD");
  return false;
}

bool restoreFrameSnapshot(GfxRenderer& renderer) {
  HalFile file;
  bool restored = false;
  if (Storage.openFileForRead("CHG", FRAME_SNAPSHOT, file)) {
    const auto size = renderer.getBufferSize();
    restored = file.read(renderer.getFrameBuffer(), size) == size;
    file.close();
  }
  if (!Storage.remove(FRAME_SNAPSHOT)) LOG_ERR("CHG", "Cannot remove sleep screen snapshot");
  if (!restored) LOG_ERR("CHG", "Cannot restore sleep screen from SD");
  return restored;
}
}  // namespace

ChargingBookPreparation::ChargingBookPreparation(bool (*powerProbe)())
    : powerPresent(powerProbe),
#if FREEINK_DEVICE_PICCO
      shortWake(true),
#else
      shortWake(SETTINGS.shortPowerPressWakes()),
#endif
      wakeArmed(!gpio.isPressed(HalGPIO::BTN_POWER)) {
}

bool ChargingBookPreparation::hasExternalPower() {
#if FREEINK_DEVICE_X3 && !defined(SIMULATOR)
  // Host traffic confirms power even after the X3's charge current goes to zero.
  // The wall adapter fallback uses the gauge sample already polled by gpio.update().
  if (gpio.deviceIsX3()) return gpio.isUsbHostConnected() || gpio.isUsbConnectedCached();
#endif
  return gpio.isUsbConnected();
}

void ChargingBookPreparation::render(GfxRenderer& renderer, SleepActivity* sleep) {
  if (done.load()) return;
  {
    const auto heap = MemoryBudget::snapshot();
    if (deferOnLowMemory_ && !MemoryBudget::hasHeapForOptionalEpubRebuild("CHG", "prepare books", 0)) {
      LOG_INF("CHG", "Internal memory too broken up to prepare (free=%u max=%u); leaving it to a restart",
              heap.freeHeap, heap.maxAllocHeap);
      deferred_.store(true);
      done.store(true);
      return;
    }
    LOG_INF("CHG", "Starting charging folder scan: internal free=%u max=%u", heap.freeHeap, heap.maxAllocHeap);
  }
#ifndef SIMULATOR
  Storage.beginOptionalWrites();
#endif
  scan(renderer, sleep);
#ifndef SIMULATOR
  [[maybe_unused]] const auto written = Storage.endOptionalWrites();
  LOG_INF("CHG", "Charging folder scan ended: %llu SD bytes written", written);
#endif
  done.store(true);
}

void ChargingBookPreparation::scan(GfxRenderer& renderer, SleepActivity* sleep) {
  HeapByteBuffer frame;
  const auto orientation = renderer.getOrientation();
  SectionBuildOptions options{};
  options.shouldCancel = [](void* ctx) { return static_cast<ChargingBookPreparation*>(ctx)->cancel.load(); };
  options.cancelContext = this;
  options.onBuildCheckpoint = [] { delay(1); };
  bool snapshotSaved = false;
  bool stopScan = false;
  unsigned skipped = 0;
  auto beginWork = [&]() {
#ifdef SIMULATOR
    const auto total = Storage.totalBytes();
    const auto used = Storage.usedBytes();
    const bool spaceAvailable = used < total && total - used > 1024 * 1024;
#else
    const bool spaceAvailable = Storage.canStartOptionalWrite();
#endif
    if (!spaceAvailable) {
      stopScan = true;
      return false;
    }
    if (cancel.load()) return false;
    if (sleep && !indicatorShown) {
      if (sleep->needsPreparationSnapshot()) {
        // Chapter layout borrows the actual framebuffer. Preserve the outgoing
        // screen for Quick Resume and Page Overlay without using the C3 heap.
#ifndef SIMULATOR
        if (MemoryBudget::canAllocatePsram(renderer.getBufferSize())) {
          frame = makePsramByteBufferNoThrow(renderer.getBufferSize());
        }
#endif
        if (frame) {
          memcpy(frame.get(), renderer.getFrameBuffer(), renderer.getBufferSize());
        } else if (!saveFrameSnapshot(renderer)) {
          stopScan = true;
          return false;
        }
        snapshotSaved = true;
      }
      if (cancel.load()) return false;
      sleep->paintSleepScreen();
      indicatorShown = true;
    }
    return true;
  };
  const auto prepare = [&](const std::string& bookPath) {
    const auto start = [](void* context) { return (*static_cast<decltype(beginWork)*>(context))(); };
    int built = -1;
    bool ok = EpubReaderActivity::prepareBookWhileCharging(bookPath, renderer, options, start, &beginWork, &built);
    // What an open book has loaded, its own fonts above all, can take the internal
    // heap below the chapter limit part-way through. Closing the book gives that
    // back, so reopen it and carry on. Each pass must end further into the book
    // than the one before: a chapter that is built again every time is not progress.
    for (int furthest = -1; !ok && built > furthest && !stopScan && !cancel.load();) {
      furthest = built;
      LOG_INF("CHG", "Reopening %s after chapter %d", bookPath.c_str(), built);
      ok = EpubReaderActivity::prepareBookWhileCharging(bookPath, renderer, options, start, &beginWork, &built);
    }
    if (!ok && !cancel.load()) {
      // Each refusal is logged where it happens. This line marks the book as left
      // unfinished, with the memory that is free again once the book is closed.
      ++skipped;
      const auto heap = MemoryBudget::snapshot();
      LOG_INF("CHG", "Skipped %s: internal free=%u max=%u", bookPath.c_str(), heap.freeHeap, heap.maxAllocHeap);
    }
#ifndef SIMULATOR
    stopScan = stopScan || Storage.optionalWritesFailed();
#endif
    delay(1);
    return !stopScan && !cancel.load();
  };

  // The reader saves this path on open, and cable-only boot restores it even
  // without constructing a reader. Home's highlighted book is not a reading position.
  const auto isEligiblePriority = [](const std::string& path) {
    return FsHelpers::hasEpubExtension(path) && Storage.exists(path.c_str()) &&
           !BookActions::isBookCompletedForList(path);
  };
  // Borrow paths from the current book and the bounded recent list. No path
  // copies or directory walker are needed until the priority pass is done.
  std::array<const std::string*, RecentBooksStore::MAX_RECENT_BOOKS + 1> attempted{};
  size_t attemptedCount = 0;
  const auto alreadyAttempted = [&](const std::string& path) {
    return std::any_of(attempted.begin(), attempted.begin() + attemptedCount,
                       [&](const std::string* prior) { return *prior == path; });
  };
  const auto preparePriority = [&](const std::string& path) {
    if (cancel.load() || stopScan) return false;
    if (attemptedCount >= attempted.size() || alreadyAttempted(path) || !isEligiblePriority(path)) return true;
    attempted[attemptedCount++] = &path;
    return prepare(path);
  };
  bool continueScan = preparePriority(APP_STATE.openEpubPath);
  if (continueScan) {
    const auto& recentBooks = RECENT_BOOKS.getBooks();
    continueScan = std::all_of(recentBooks.begin(), recentBooks.end(),
                               [&](const auto& recent) { return preparePriority(recent.path); });
  }

  if (continueScan && !cancel.load()) {
    auto books = makeUniqueNoThrow<FolderBookIterator>(APP_STATE.chargePreparationFolder,
                                                       FolderBookIterator::TraversalLimit::Skip);
    if (!books) {
      LOG_ERR("CHG", "Cannot allocate folder walker");
    } else {
      std::string bookPath;
      unsigned entriesSinceYield = 0;
      while (!cancel.load()) {
        if (++entriesSinceYield == 16) {
          delay(1);
          entriesSinceYield = 0;
          if (cancel.load()) break;
        }
        const auto result = books->next(bookPath);
        if (result == FolderBookIterator::Result::Done) break;
        if (result == FolderBookIterator::Result::Error) {
          LOG_ERR("CHG", "Could not finish scanning the selected folder");
          break;
        }
        if (result != FolderBookIterator::Result::Book || !FsHelpers::hasEpubExtension(bookPath) ||
            alreadyAttempted(bookPath) || BookActions::isBookCompletedForList(bookPath))
          continue;
        if (!prepare(bookPath)) break;
      }
    }
  }
  renderer.setOrientation(orientation);
  if (skipped) LOG_INF("CHG", "Books left unfinished in this scan: %u", skipped);
  if (!snapshotSaved) return;
  if (frame) {
    memcpy(renderer.getFrameBuffer(), frame.get(), renderer.getBufferSize());
  } else if (!restoreFrameSnapshot(renderer)) {
    sleep->discardSavedBackground();
  }
}

bool ChargingBookPreparation::pollWake() {
  while (!wakeRequested) {
    gpio.update();
    const bool pressed = gpio.isPressed(HalGPIO::BTN_POWER);
    const bool heldLong = (pressed || gpio.wasReleased(HalGPIO::BTN_POWER)) &&
                          gpio.getPowerButtonHeldTime() >= CrossPointSettings::POWER_BUTTON_LONG_PRESS_MS;
    wakeRequested = wakeArmed && (shortWake ? (pressed || gpio.wasPressed(HalGPIO::BTN_POWER)) : heldLong);
    if (!pressed) wakeArmed = true;
#ifndef SIMULATOR
    if (!InputWake::hasQueuedFrames()) break;
#else
    break;
#endif
  }
  return wakeRequested;
}

bool ChargingBookPreparation::finishWake() {
  // An armed hold can cross the final screen refresh. Let it reach the wake
  // threshold or be released before the hardware sleep path takes over.
  const auto started = millis();
  while (!pollWake() && wakeArmed && gpio.isPressed(HalGPIO::BTN_POWER) &&
         millis() - started < CrossPointSettings::POWER_BUTTON_LONG_PRESS_MS) {
    delay(10);
  }
  return wakeRequested;
}

void ChargingBookPreparation::wait() {
#if FREEINK_DEVICE_METALIO_EINK4_PLUS && !defined(SIMULATOR)
  // The Plus learns about its cable from the charger over a shared bus, not from
  // a pin. The cable has to stay out this long before the scan is given up.
  constexpr int32_t UNPLUG_CONFIRM_MS = 1500;
#else
  constexpr int32_t UNPLUG_CONFIRM_MS = 0;
#endif
  bool unplugged = false;
  uint32_t unpluggedAt = 0;
  do {
    const bool wake = pollWake();
    if (pluggedIn()) {
      unplugged = false;
    } else if (!unplugged) {
      unplugged = true;
      unpluggedAt = millis();
    }
    const bool cableOut = unplugged && static_cast<int32_t>(millis() - unpluggedAt) >= UNPLUG_CONFIRM_MS;
    if ((wake || cableOut) && !cancel.exchange(true) && !done.load()) {
      // A cancelled scan ends like a finished one. This line tells them apart.
      LOG_INF("CHG", "Scan cancelled: %s", wake ? "power key" : "cable out");
    }
    delay(10);
  } while (!done.load());
}
