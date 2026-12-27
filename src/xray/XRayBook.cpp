#include "XRayBook.h"

#include <Arduino.h>
#include <Epub.h>
#include <HalStorage.h>
#include <I18n.h>
#include <Logging.h>
#include <Memory.h>
#include <Print.h>
#include <XRayIndex.h>
#include <XRayText.h>
#include <XRayWordCounter.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>

#include <algorithm>
#include <cstdio>
#include <cstring>

#include "activities/RenderLock.h"

namespace xray {

namespace {

constexpr char SIDECAR_SUFFIX[] = ".xray.json";
// Everything X-Ray keeps for a book lives in this folder of the book cache and is rebuilt
// when missing or out of date. The definition screen shows the folder's name as the
// dictionary's name, which is why it is spelled the way the reader should see it.
constexpr char CACHE_FOLDER[] = "/X-Ray";
constexpr char INDEX_FILE[] = "/X-Ray/index.bin";
constexpr char WORDS_FILE[] = "/X-Ray/words.bin";
constexpr char CARD_BASE[] = "/X-Ray/card";
// Change the last character when WordCounter counts differently: stored counts are then recounted.
constexpr char WORDS_MAGIC[4] = {'X', 'R', 'W', '1'};
constexpr size_t WORDS_HEADER_BYTES = 12;
// Indexing and counting read hundreds of kilobytes on the loop task: let others run.
constexpr size_t YIELD_EVERY_BYTES = 32 * 1024;

struct ActiveBook {
  std::shared_ptr<const Epub> epub;
  ReadingSpot spot;
};
// Written and read on the main loop task only.
ActiveBook activeBook;
// Key of the book whose words could not be counted in this session; see loadWordCounts().
uint64_t uncountableBook = 0;

std::string sidecarPath(const std::string& bookPath) {
  const size_t slash = bookPath.find_last_of('/');
  const size_t dot = bookPath.find_last_of('.');
  const bool hasExtension = dot != std::string::npos && dot > 0 && (slash == std::string::npos || dot > slash + 1);
  return bookPath.substr(0, hasExtension ? dot : std::string::npos) + SIDECAR_SUFFIX;
}

// Tells the caller once that the lookup is about to take a while.
class SlowWorkNotice {
 public:
  SlowWorkNotice(const SlowWorkFn fn, void* context) : fn(fn), context(context) {}
  void raise() {
    if (fn && !raised) fn(context);
    raised = true;
  }

 private:
  SlowWorkFn fn;
  void* context;
  bool raised = false;
};

class FileSource final : public Source {
 public:
  explicit FileSource(HalFile& file) : file(file) {}

  int read(uint8_t* buffer, const size_t length) override {
    const int count = file.read(buffer, length);
    if (count > 0) {
      sinceYield += static_cast<size_t>(count);
      if (sinceYield >= YIELD_EVERY_BYTES) {
        sinceYield = 0;
        vTaskDelay(1);
      }
    }
    return count;
  }

  bool seek(const uint32_t position) override { return file.seek(position); }

 private:
  HalFile& file;
  size_t sinceYield = 0;
};

// Gathers the index's small records into fewer SD writes.
class FileSink final : public Sink {
 public:
  explicit FileSink(HalFile& file) : file(file) {}

  bool write(const uint8_t* data, size_t length) override {
    while (length > 0) {
      const size_t chunk = std::min(length, sizeof(buffer) - used);
      memcpy(buffer + used, data, chunk);
      used += chunk;
      data += chunk;
      length -= chunk;
      if (used == sizeof(buffer) && !flush()) return false;
    }
    return true;
  }

  bool flush() {
    const bool ok = used == 0 || file.write(buffer, used) == used;
    used = 0;
    return ok;
  }

 private:
  HalFile& file;
  uint8_t buffer[128] = {};
  size_t used = 0;
};

class WordSink final : public Print {
 public:
  size_t write(const uint8_t c) override { return write(&c, 1); }
  size_t write(const uint8_t* data, const size_t size) override {
    counter.feed(data, size);
    sinceYield += size;
    if (sinceYield >= YIELD_EVERY_BYTES) {
      sinceYield = 0;
      vTaskDelay(1);
    }
    return size;
  }
  uint32_t words() const { return counter.words(); }

 private:
  WordCounter counter;
  size_t sinceYield = 0;
};

// Puts `tmpPath` in the place of `path`. The hardware cannot rename onto an existing file.
bool replaceFile(const std::string& tmpPath, const std::string& path) {
  if (Storage.exists(path.c_str()) && !Storage.remove(path.c_str())) return false;
  return Storage.rename(tmpPath.c_str(), path.c_str());
}

bool writeWholeFile(const std::string& path, const char* data, const size_t size) {
  HalFile file;
  if (!Storage.openFileForWrite("XRAY", path, file)) return false;
  const bool written = file.write(data, size) == size;
  // The hardware cannot reopen a file until its writer has closed.
  return file.close() && written;
}

// Writes the index of `sidecar` to `path`, or an index without entries when `empty`.
Status writeIndexFile(HalFile& sidecar, const std::string& path, const SidecarStamp stamp, const bool empty) {
  HalFile out;
  if (!Storage.openFileForWrite("XRAY", path, out)) return Status::IoError;
  FileSink sink(out);
  Status status = Status::Ok;
  if (empty) {
    if (!writeEmptyIndex(sink, stamp)) status = Status::IoError;
  } else {
    FileSource in(sidecar);
    status = sidecar.seek(0) ? buildIndex(in, sink, stamp) : Status::IoError;
  }
  // A failed flush or close would leave a short index that answers fewer words.
  const bool flushed = sink.flush();
  const bool stored = out.close() && flushed;
  return status == Status::Ok && !stored ? Status::IoError : status;
}

// Opens the index of `sidecar`, building it first when it is missing or stale.
bool openIndex(HalFile& sidecar, const std::string& path, HalFile& index, SlowWorkNotice& slowWork) {
  // A sidecar replaced by one of the same size and time is not noticed: files written
  // by the device all carry the same time. Delete Cache drops the index.
  const SidecarStamp stamp{static_cast<uint32_t>(sidecar.fileSize()), sidecar.modificationTime()};
  if (Storage.exists(path.c_str()) && Storage.openFileForRead("XRAY", path, index)) {
    FileSource source(index);
    if (indexIsCurrent(source, stamp)) return true;
    index.close();
  }

  slowWork.raise();
  const std::string tmpPath = path + ".tmp";
  const unsigned long start = millis();
  Status status = writeIndexFile(sidecar, tmpPath, stamp, false);
  LOG_INF("XRAY", "Indexed %u bytes in %lu ms (status %d)", static_cast<unsigned>(stamp.size), millis() - start,
          static_cast<int>(status));
  if (status == Status::WrongFormat || status == Status::Malformed) {
    LOG_ERR("XRAY", "Sidecar is not usable (status %d); X-Ray stays off for it", static_cast<int>(status));
    status = writeIndexFile(sidecar, tmpPath, stamp, true);
  }
  if (status != Status::Ok || !replaceFile(tmpPath, path)) {
    LOG_ERR("XRAY", "Could not store %s (status %d)", path.c_str(), static_cast<int>(status));
    Storage.remove(tmpPath.c_str());
    return false;
  }
  return Storage.openFileForRead("XRAY", path, index);
}

bool readWordCounts(const std::string& path, const uint32_t book[2], uint32_t* counts, const size_t bytes) {
  HalFile file;
  if (!Storage.exists(path.c_str()) || !Storage.openFileForRead("XRAY", path, file)) return false;
  uint8_t header[WORDS_HEADER_BYTES];
  const bool matches = file.read(header, sizeof(header)) == static_cast<int>(sizeof(header)) &&
                       memcmp(header, WORDS_MAGIC, sizeof(WORDS_MAGIC)) == 0 && memcmp(header + 4, book, 8) == 0 &&
                       file.read(counts, bytes) == static_cast<int>(bytes);
  file.close();
  return matches;
}

void saveWordCounts(const std::string& path, const uint32_t book[2], const uint32_t* counts, const size_t bytes) {
  HalFile file;
  if (!Storage.openFileForWrite("XRAY", path, file)) {
    LOG_ERR("XRAY", "Could not create %s", path.c_str());
    return;
  }
  uint8_t header[WORDS_HEADER_BYTES];
  memcpy(header, WORDS_MAGIC, sizeof(WORDS_MAGIC));
  memcpy(header + 4, book, 8);
  const bool written = file.write(header, sizeof(header)) == sizeof(header) && file.write(counts, bytes) == bytes;
  if (file.close() && written) return;
  LOG_ERR("XRAY", "Could not store %s", path.c_str());
  Storage.remove(path.c_str());
}

// Words of every spine item, from the book cache or counted now.
bool loadWordCounts(const Epub& epub, uint32_t* counts, const int spineCount, SlowWorkNotice& slowWork) {
  uint32_t bookSize = 0;
  {
    // The render task reads the book through the same handles: keep it out meanwhile.
    RenderLock lock;
    bookSize = static_cast<uint32_t>(epub.getBookSize());
  }
  // The cached counts belong to a book with this many spine items of this total size.
  const uint32_t book[2] = {static_cast<uint32_t>(spineCount), bookSize};
  const size_t bytes = static_cast<size_t>(spineCount) * sizeof(uint32_t);
  const std::string path = epub.getCachePath() + WORDS_FILE;
  if (readWordCounts(path, book, counts, bytes)) return true;

  // A book with a chapter that cannot be read would be counted again, for seconds, at
  // every lookup of a name. Until the next restart, count such a book once.
  const uint64_t bookKey = hashKey(path) ^ (static_cast<uint64_t>(bookSize) << 32 | static_cast<uint32_t>(spineCount));
  if (uncountableBook == bookKey) return false;

  slowWork.raise();
  const unsigned long start = millis();
  RenderLock lock;
  for (int i = 0; i < spineCount; ++i) {
    WordSink sink;
    if (!epub.readItemContentsToStream(epub.getSpineItem(i).href, sink, 4096)) {
      LOG_ERR("XRAY", "Could not count the words of spine item %d", i);
      uncountableBook = bookKey;
      return false;
    }
    counts[i] = sink.words();
    vTaskDelay(1);
  }
  lock.unlock();
  LOG_INF("XRAY", "Counted the words of %d spine items in %lu ms (stack left %u)", spineCount, millis() - start,
          static_cast<unsigned>(uxTaskGetStackHighWaterMark(nullptr)));
  saveWordCounts(path, book, counts, bytes);
  return true;
}

// Percentage of the book's words up to the end of the page the reader is on, which is
// how the sidecar places its facts. False when it cannot be known: a guess could run
// ahead of the reader and show what the page has not reached.
bool readingPercent(const Epub& epub, const ReadingSpot& spot, float& percent, SlowWorkNotice& slowWork) {
  const int spineCount = epub.getSpineItemsCount();
  if (spot.spineIndex < 0 || spot.spineIndex >= spineCount || spot.page < 0 || spot.pageCount <= 0) return false;
  // An estimated page count may be short of the real one, which would put the reader
  // further into the chapter than they are. Assume a longer chapter until it is exact.
  const int pageCount = spot.pageCountExact ? spot.pageCount : spot.pageCount + spot.pageCount / 4 + 1;
  const double pageShare = std::min(1.0, static_cast<double>(spot.page + 1) / pageCount);

  // One 32-bit count per spine item: sized by the book, so it cannot live on the stack.
  const size_t bytes = static_cast<size_t>(spineCount) * sizeof(uint32_t);
  auto counts = makeUniqueNoThrow<uint32_t[]>(spineCount);
  if (!counts) {
    LOG_ERR("XRAY", "OOM: word counts (%u bytes)", static_cast<unsigned>(bytes));
    return false;
  }
  if (!loadWordCounts(epub, counts.get(), spineCount, slowWork)) return false;
  uint64_t before = 0;
  uint64_t total = 0;
  for (int i = 0; i < spineCount; ++i) {
    if (i < spot.spineIndex) before += counts[i];
    total += counts[i];
  }
  if (total == 0) return false;
  const double read = static_cast<double>(before) + static_cast<double>(counts[spot.spineIndex]) * pageShare;
  percent = static_cast<float>(read * 100.0 / static_cast<double>(total));
  return true;
}

// Stores the card where the definition screen reads dictionary entries from.
bool writeCardFile(const std::string& cachePath, const std::string& html, CardFile& card) {
  card.basePath = cachePath + CARD_BASE;
  const std::string ifoPath = card.basePath + ".ifo";
  // Without a whole .ifo the card would be shown as plain text, tags and all: a missing
  // or cut-off one is written again.
  bool ifoStored = false;
  if (Storage.exists(ifoPath.c_str())) {
    HalFile ifo;
    if (Storage.openFileForRead("XRAY", ifoPath, ifo)) {
      ifoStored = ifo.fileSize() == sizeof(CARD_IFO) - 1;
      ifo.close();
    }
  }
  if (!ifoStored && !writeWholeFile(ifoPath, CARD_IFO, sizeof(CARD_IFO) - 1)) {
    LOG_ERR("XRAY", "Could not store %s", ifoPath.c_str());
    return false;
  }
  const std::string dictPath = card.basePath + ".dict";
  if (!writeWholeFile(dictPath, html.data(), html.size())) {
    LOG_ERR("XRAY", "Could not store %s", dictPath.c_str());
    return false;
  }
  card.size = static_cast<uint32_t>(html.size());
  return true;
}

}  // namespace

bool bookHasSidecar(const std::string& bookPath) { return Storage.exists(sidecarPath(bookPath).c_str()); }

void moveSidecar(const std::string& fromBookPath, const std::string& toBookPath) {
  const std::string from = sidecarPath(fromBookPath);
  const std::string to = sidecarPath(toBookPath);
  if (!Storage.exists(from.c_str())) return;
  if (Storage.exists(to.c_str()) || !Storage.rename(from.c_str(), to.c_str())) {
    LOG_ERR("XRAY", "Could not move the sidecar %s -> %s", from.c_str(), to.c_str());
  }
}

void setActiveBook(std::shared_ptr<const Epub> epub, const ReadingSpot& spot) {
  activeBook.epub = std::move(epub);
  activeBook.spot = spot;
}

void clearActiveBook() { activeBook.epub.reset(); }

bool hasActiveBook() { return static_cast<bool>(activeBook.epub); }

bool isCardPath(const std::string& dictionaryBasePath) {
  constexpr size_t n = sizeof(CARD_BASE) - 1;
  return dictionaryBasePath.size() > n && dictionaryBasePath.compare(dictionaryBasePath.size() - n, n, CARD_BASE) == 0;
}

LookupResult lookUp(const std::string& selection, const SlowWorkFn slowWorkFn, void* context, CardFile& card) {
  if (!activeBook.epub) return LookupResult::NoCard;
  const Epub& epub = *activeBook.epub;
  SlowWorkNotice slowWork(slowWorkFn, context);
  // The selection may come with the punctuation printed around it; a card that several
  // entries share takes the word as its title.
  const std::string_view word = trimWord(selection);
  const std::string path = sidecarPath(epub.getPath());
  HalFile sidecar;
  if (!Storage.exists(path.c_str()) || !Storage.openFileForRead("XRAY", path, sidecar)) return LookupResult::NoCard;
  const std::string folder = epub.getCachePath() + CACHE_FOLDER;
  if (!Storage.ensureDirectoryExists(folder.c_str())) {
    LOG_ERR("XRAY", "Could not create %s", folder.c_str());
    sidecar.close();
    return LookupResult::Failed;
  }
  // The reader may still hold files open for a chapter it is laying out, and the card can
  // refuse more: no more than two files are open here at a time, and none while the
  // book's words are counted.
  const std::string indexPath = epub.getCachePath() + INDEX_FILE;
  HalFile index;
  const bool indexed = openIndex(sidecar, indexPath, index, slowWork);
  sidecar.close();
  if (!indexed) return LookupResult::Failed;
  bool known = false;
  {
    FileSource indexSource(index);
    known = indexHasWord(indexSource, word);
  }
  index.close();
  // Most lookups are ordinary words: answer those before paying for the position.
  if (!known) return LookupResult::NoCard;

  float position = 0;
  if (!readingPercent(epub, activeBook.spot, position, slowWork)) {
    LOG_ERR("XRAY", "Reading position unknown; no card");
    return LookupResult::Failed;
  }
  char footer[64];
  snprintf(footer, sizeof(footer), tr(STR_XRAY_REVEALED_FORMAT), static_cast<int>(position));
  const CardLabels labels{tr(STR_XRAY_RELATIONSHIPS), tr(STR_XRAY_LAST_SEEN), footer};

  if (!Storage.openFileForRead("XRAY", path, sidecar)) {
    LOG_ERR("XRAY", "Could not reopen %s", path.c_str());
    return LookupResult::Failed;
  }
  if (!Storage.openFileForRead("XRAY", indexPath, index)) {
    LOG_ERR("XRAY", "Could not reopen %s", indexPath.c_str());
    sidecar.close();
    return LookupResult::Failed;
  }
  Card built;
  Status status = Status::Ok;
  {
    FileSource sidecarSource(sidecar);
    FileSource indexSource(index);
    status = buildCard(sidecarSource, indexSource, word, position, labels, built);
  }
  index.close();
  sidecar.close();
  if (status == Status::NotFound) return LookupResult::NoCard;
  if (status != Status::Ok) {
    LOG_ERR("XRAY", "Could not read the card (status %d)", static_cast<int>(status));
    // The index points into another version of the sidecar: build it again next time.
    if (status == Status::Malformed) Storage.remove(indexPath.c_str());
    return LookupResult::Failed;
  }

  if (!writeCardFile(epub.getCachePath(), built.html, card)) return LookupResult::Failed;
  card.title = std::move(built.title);
  return LookupResult::Card;
}

}  // namespace xray
