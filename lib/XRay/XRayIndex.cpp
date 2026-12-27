#include "XRayIndex.h"

#include <Memory.h>

#include <algorithm>
#include <cstring>
#include <vector>

#include "XRaySidecar.h"
#include "XRayText.h"

// Index layout, little-endian:
//   header  "XRIX", version, 3 zero bytes, sidecar size (u32), sidecar time (u32)
//   'E'     entry: offset in the sidecar (u32), first position (f32), hash of the id (u64),
//           name length (u8), name
//   'K'     a word that opens the entry before it: hash (u64), own position (f32)
// A position is NO_POSITION when the item has none.

namespace xray {

namespace {

constexpr char MAGIC[4] = {'X', 'R', 'I', 'X'};
// Raise when the records or normalizeKey() change: an index of another version is rebuilt.
constexpr uint8_t VERSION = 1;
constexpr size_t HEADER_BYTES = 16;
constexpr uint8_t TAG_ENTRY = 'E';
constexpr uint8_t TAG_KEY = 'K';
constexpr size_t MAX_NAME_BYTES = 255;
// Words that open one entry: its name, the words of the name and the aliases.
constexpr size_t MAX_ENTRY_KEYS = 64;
// Entries shown for one word, and relationships read for one entry.
constexpr size_t MAX_HITS = 4;
constexpr size_t MAX_RELATIONS = 96;
// Bounds on what one lookup holds in memory: the relationship texts of an entry, and the
// card. Past the card's bound the remaining lines are left out. The largest cards of
// real sidecars are about half of it.
constexpr size_t MAX_RELATION_TEXT_BYTES = 12 * 1024;
constexpr size_t MAX_CARD_BYTES = 12 * 1024;
// Sizes the table of seen ids from the sidecar's size. Entries of real sidecars average
// several times this; in a file of shorter ones, late repeats of an id are not dropped.
constexpr size_t SMALL_ENTRY_BYTES = 256;

void put32(uint8_t* out, const uint32_t value) {
  out[0] = static_cast<uint8_t>(value);
  out[1] = static_cast<uint8_t>(value >> 8);
  out[2] = static_cast<uint8_t>(value >> 16);
  out[3] = static_cast<uint8_t>(value >> 24);
}

uint32_t get32(const uint8_t* in) {
  return static_cast<uint32_t>(in[0]) | (static_cast<uint32_t>(in[1]) << 8) | (static_cast<uint32_t>(in[2]) << 16) |
         (static_cast<uint32_t>(in[3]) << 24);
}

void put64(uint8_t* out, const uint64_t value) {
  put32(out, static_cast<uint32_t>(value));
  put32(out + 4, static_cast<uint32_t>(value >> 32));
}

uint64_t get64(const uint8_t* in) { return get32(in) | (static_cast<uint64_t>(get32(in + 4)) << 32); }

void putFloat(uint8_t* out, const float value) {
  uint32_t bits = 0;
  memcpy(&bits, &value, sizeof(bits));
  put32(out, bits);
}

float getFloat(const uint8_t* in) {
  const uint32_t bits = get32(in);
  float value = 0;
  memcpy(&value, &bits, sizeof(value));
  return value;
}

bool reached(const float at, const float position) { return at != NO_POSITION && at <= position; }

bool writeHeader(Sink& sink, const SidecarStamp stamp) {
  uint8_t header[HEADER_BYTES] = {};
  memcpy(header, MAGIC, sizeof(MAGIC));
  header[4] = VERSION;
  put32(header + 8, stamp.size);
  put32(header + 12, stamp.modified);
  return sink.write(header, sizeof(header));
}

class IndexBuilder final : public EntryHandler {
 public:
  IndexBuilder(Sink& sink, uint64_t* seenIds, const size_t seenCapacity)
      : sink(sink), seenIds(seenIds), seenCapacity(seenCapacity) {}

  bool failed() const { return writeFailed; }

  void entryStart(const uint32_t entryOffset) override {
    offset = entryOffset;
    hasId = false;
    hasName = false;
    first = NO_POSITION;
    nameLen = 0;
    keyCount = 0;
  }

  void entryId(const std::string_view id) override {
    hasId = true;
    idHash = hashKey(id);
  }

  void entryName(const std::string_view text) override {
    hasName = true;
    nameLen = std::min(text.size(), MAX_NAME_BYTES);
    // A cut name must not end inside a character.
    while (nameLen > 0 && nameLen < text.size() && (static_cast<uint8_t>(text[nameLen]) & 0xC0) == 0x80) --nameLen;
    memcpy(name, text.data(), nameLen);

    addKey(text, NO_POSITION);
    size_t start = 0;
    while (start < text.size()) {
      const size_t end = text.find_first_of(" \t\n\v\f\r", start);
      const size_t stop = end == std::string_view::npos ? text.size() : end;
      if (stop > start) addKey(text.substr(start, stop - start), NO_POSITION);
      start = stop + 1;
    }
  }

  void alias(const std::string_view text, const float at) override {
    const std::string key = normalizeKey(text);
    addNormalized(key, at);
    // "the Finn" also answers "Finn".
    const std::string_view bare = withoutArticle(key);
    if (!bare.empty()) addKey(bare, at);
  }

  void summary(const float at, std::string_view) override {
    if (first == NO_POSITION || at < first) first = at;
  }

  void relationship(float, std::string_view, std::string_view) override {}
  void appearance(float, std::string_view) override {}

  void entryEnd() override {
    if (!hasId || !hasName) return;
    // The first entry with an id is the one the others refer to; a repeat is dropped.
    if (std::find(seenIds, seenIds + seenCount, idHash) != seenIds + seenCount) return;
    if (seenCount < seenCapacity) seenIds[seenCount++] = idHash;

    uint8_t record[18];
    record[0] = TAG_ENTRY;
    put32(record + 1, offset);
    putFloat(record + 5, first);
    put64(record + 9, idHash);
    record[17] = static_cast<uint8_t>(nameLen);
    write(record, sizeof(record));
    write(reinterpret_cast<const uint8_t*>(name), nameLen);
    for (size_t i = 0; i < keyCount; ++i) {
      uint8_t keyRecord[13];
      keyRecord[0] = TAG_KEY;
      put64(keyRecord + 1, keys[i].hash);
      putFloat(keyRecord + 9, keys[i].at);
      write(keyRecord, sizeof(keyRecord));
    }
  }

 private:
  struct KeyRecord {
    uint64_t hash;
    float at;
  };

  void addKey(const std::string_view text, const float at) { addNormalized(normalizeKey(text), at); }

  void addNormalized(const std::string_view key, const float at) {
    if (key.empty()) return;
    const uint64_t hash = hashKey(key);
    for (size_t i = 0; i < keyCount; ++i) {
      if (keys[i].hash != hash) continue;
      // The same word twice: the earlier position counts, none at all beats any.
      if (keys[i].at != NO_POSITION && (at == NO_POSITION || at < keys[i].at)) keys[i].at = at;
      return;
    }
    if (keyCount < MAX_ENTRY_KEYS) keys[keyCount++] = {hash, at};
  }

  void write(const uint8_t* data, const size_t length) {
    if (length > 0 && !writeFailed && !sink.write(data, length)) writeFailed = true;
  }

  Sink& sink;
  uint64_t* seenIds;
  const size_t seenCapacity;
  size_t seenCount = 0;
  bool writeFailed = false;

  uint32_t offset = 0;
  bool hasId = false;
  bool hasName = false;
  uint64_t idHash = 0;
  float first = NO_POSITION;
  char name[MAX_NAME_BYTES] = {};
  size_t nameLen = 0;
  KeyRecord keys[MAX_ENTRY_KEYS] = {};
  size_t keyCount = 0;
};

// Reads an index record by record. About 800 bytes: allocate it on the heap.
class IndexScanner {
 public:
  enum class Record : uint8_t { Entry, Key, End };

  explicit IndexScanner(Source& source) : source(source) {}

  // Moves to the first record; false when the source is not an index of this version.
  bool open(SidecarStamp& stamp) {
    used = 0;
    pos = 0;
    uint8_t header[HEADER_BYTES];
    if (!source.seek(0) || !take(header, sizeof(header))) return false;
    if (memcmp(header, MAGIC, sizeof(MAGIC)) != 0 || header[4] != VERSION) return false;
    stamp.size = get32(header + 8);
    stamp.modified = get32(header + 12);
    return true;
  }

  // The end of the file and a damaged record both end the scan.
  Record next() {
    uint8_t tag = 0;
    if (!take(&tag, 1)) return Record::End;
    if (tag == TAG_KEY) {
      uint8_t record[12];
      if (!take(record, sizeof(record))) return Record::End;
      keyHash = get64(record);
      keyAt = getFloat(record + 8);
      return Record::Key;
    }
    if (tag != TAG_ENTRY) return Record::End;
    uint8_t record[17];
    if (!take(record, sizeof(record))) return Record::End;
    offset = get32(record);
    first = getFloat(record + 4);
    idHash = get64(record + 8);
    nameLen = record[16];
    if (!take(reinterpret_cast<uint8_t*>(nameBytes), nameLen)) return Record::End;
    return Record::Entry;
  }

  // Fields of the last Entry record.
  uint32_t offset = 0;
  float first = NO_POSITION;
  uint64_t idHash = 0;
  std::string_view name() const { return {nameBytes, nameLen}; }

  // Fields of the last Key record.
  uint64_t keyHash = 0;
  float keyAt = NO_POSITION;

 private:
  bool take(uint8_t* out, size_t length) {
    while (length > 0) {
      if (pos == used) {
        const int count = source.read(buffer, sizeof(buffer));
        if (count <= 0) return false;
        used = static_cast<size_t>(count);
        pos = 0;
      }
      const size_t chunk = std::min(length, used - pos);
      memcpy(out, buffer + pos, chunk);
      pos += chunk;
      out += chunk;
      length -= chunk;
    }
    return true;
  }

  Source& source;
  uint8_t buffer[512] = {};
  size_t used = 0;
  size_t pos = 0;
  char nameBytes[MAX_NAME_BYTES] = {};
  size_t nameLen = 0;
};

struct Hit {
  uint32_t offset;
  std::string name;
};

// Entries known at `position` that `key` opens there, in sidecar order.
void findHits(IndexScanner& scanner, const std::string_view key, const float position, std::vector<Hit>& hits) {
  const uint64_t hash = hashKey(key);
  bool entryOpen = false;
  for (;;) {
    const auto record = scanner.next();
    if (record == IndexScanner::Record::End) return;
    if (record == IndexScanner::Record::Entry) {
      entryOpen = reached(scanner.first, position);
      continue;
    }
    if (!entryOpen || scanner.keyHash != hash) continue;
    if (scanner.keyAt != NO_POSITION && scanner.keyAt > position) continue;
    hits.push_back({scanner.offset, std::string(scanner.name())});
    if (hits.size() == MAX_HITS) return;
    entryOpen = false;
  }
}

// One entry as the reader may see it at `position`.
class EntryView final : public EntryHandler {
 public:
  struct Relation {
    uint64_t with;
    float at;
    std::string text;
    std::string name;
  };

  explicit EntryView(const float position) : position(position) { relations.reserve(32); }

  void entryStart(uint32_t) override {}
  void entryId(std::string_view) override {}
  void entryName(std::string_view) override {}
  void alias(std::string_view, float) override {}

  void summary(const float at, const std::string_view text) override {
    if (!latest(at, summaryAt)) return;
    summaryAt = at;
    summaryText.assign(text);
  }

  void relationship(const float at, const std::string_view with, const std::string_view text) override {
    // Lines keep the order in which the other entries first occur, shown or not.
    const uint64_t hash = hashKey(with);
    auto found = std::find_if(relations.begin(), relations.end(), [hash](const Relation& r) { return r.with == hash; });
    if (found == relations.end()) {
      if (relations.size() == MAX_RELATIONS) return;
      relations.push_back({hash, NO_POSITION, {}, {}});
      found = relations.end() - 1;
    }
    if (!latest(at, found->at)) return;
    if (relationBytes - found->text.size() + text.size() > MAX_RELATION_TEXT_BYTES) return;
    relationBytes += text.size() - found->text.size();
    found->at = at;
    found->text.assign(text);
  }

  void appearance(const float at, const std::string_view where) override {
    if (!latest(at, lastSeenAt)) return;
    lastSeenAt = at;
    lastSeen.assign(where);
  }

  void entryEnd() override {}

  // Gives every shown relationship the name of its entry, if the reader has met it.
  void nameRelations(IndexScanner& scanner) {
    for (;;) {
      const auto record = scanner.next();
      if (record == IndexScanner::Record::End) return;
      if (record != IndexScanner::Record::Entry || !reached(scanner.first, position)) continue;
      for (auto& relation : relations) {
        if (relation.with == scanner.idHash && relation.at != NO_POSITION) relation.name.assign(scanner.name());
      }
    }
  }

  void appendHtml(std::string& html, const CardLabels& labels) const {
    if (summaryAt != NO_POSITION) {
      html.append("<p>");
      appendHtmlEscaped(html, summaryText);
      html.append("</p>");
    }
    bool heading = false;
    for (const auto& relation : relations) {
      if (relation.name.empty()) continue;
      if (html.size() > MAX_CARD_BYTES) break;
      if (!heading) {
        html.append("<h4>");
        appendHtmlEscaped(html, labels.relationships);
        html.append("</h4>");
        heading = true;
      }
      html.append("<p><b>");
      appendHtmlEscaped(html, relation.name);
      html.append("</b> \xE2\x80\x94 ");
      appendHtmlEscaped(html, relation.text);
      html.append("</p>");
    }
    if (lastSeenAt != NO_POSITION) {
      html.append("<p><b>");
      appendHtmlEscaped(html, labels.lastSeen);
      html.append("</b> ");
      appendHtmlEscaped(html, lastSeen);
      html.append("</p>");
    }
  }

 private:
  // True when a fact at `at` is visible and not older than the one kept from `best`.
  bool latest(const float at, const float best) const { return at <= position && (best == NO_POSITION || at >= best); }

  const float position;
  float summaryAt = NO_POSITION;
  std::string summaryText;
  float lastSeenAt = NO_POSITION;
  std::string lastSeen;
  std::vector<Relation> relations;
  size_t relationBytes = 0;
};

}  // namespace

Status buildIndex(Source& sidecar, Sink& index, const SidecarStamp stamp) {
  const size_t seenCapacity = stamp.size / SMALL_ENTRY_BYTES + 16;
  auto seenIds = makeUniqueNoThrow<uint64_t[]>(seenCapacity);
  if (!seenIds) return Status::LowMemory;
  auto builder = makeUniqueNoThrow<IndexBuilder>(index, seenIds.get(), seenCapacity);
  if (!builder) return Status::LowMemory;
  auto reader = makeUniqueNoThrow<SidecarReader>(*builder, false);
  if (!reader) return Status::LowMemory;

  if (!writeHeader(index, stamp)) return Status::IoError;
  const Status status = reader->readAll(sidecar);
  if (status != Status::Ok) return status;
  return builder->failed() ? Status::IoError : Status::Ok;
}

bool writeEmptyIndex(Sink& index, const SidecarStamp stamp) { return writeHeader(index, stamp); }

bool indexIsCurrent(Source& index, const SidecarStamp stamp) {
  auto scanner = makeUniqueNoThrow<IndexScanner>(index);
  SidecarStamp built;
  return scanner && scanner->open(built) && built.size == stamp.size && built.modified == stamp.modified;
}

bool indexHasWord(Source& index, const std::string_view word) {
  const std::string key = normalizeKey(word);
  auto scanner = makeUniqueNoThrow<IndexScanner>(index);
  SidecarStamp stamp;
  if (key.empty() || !scanner || !scanner->open(stamp)) return false;
  std::vector<Hit> hits;
  hits.reserve(MAX_HITS);
  findHits(*scanner, key, 100.0f, hits);
  return !hits.empty();
}

Status buildCard(Source& sidecar, Source& index, const std::string_view word, const float position,
                 const CardLabels& labels, Card& card) {
  const std::string key = normalizeKey(word);
  if (key.empty()) return Status::NotFound;
  auto scanner = makeUniqueNoThrow<IndexScanner>(index);
  if (!scanner) return Status::LowMemory;
  SidecarStamp stamp;
  if (!scanner->open(stamp)) return Status::IoError;

  std::vector<Hit> hits;
  hits.reserve(MAX_HITS);
  findHits(*scanner, key, position, hits);
  if (hits.empty()) return Status::NotFound;

  card.html.clear();
  card.html.reserve(2048);
  for (const auto& hit : hits) {
    if (card.html.size() > MAX_CARD_BYTES) break;
    auto view = makeUniqueNoThrow<EntryView>(position);
    if (!view) return Status::LowMemory;
    {
      auto reader = makeUniqueNoThrow<SidecarReader>(*view, true);
      if (!reader) return Status::LowMemory;
      const Status status = reader->readEntry(sidecar, hit.offset);
      if (status != Status::Ok) return status;
    }
    if (!scanner->open(stamp)) return Status::IoError;
    view->nameRelations(*scanner);

    if (hits.size() > 1) {
      card.html.append("<h4>");
      appendHtmlEscaped(card.html, hit.name);
      card.html.append("</h4>");
    }
    view->appendHtml(card.html, labels);
  }
  if (labels.footer && labels.footer[0] != '\0') {
    card.html.append("<p><i>");
    appendHtmlEscaped(card.html, labels.footer);
    card.html.append("</i></p>");
  }
  card.title = hits.size() == 1 ? hits.front().name : std::string(word);
  return Status::Ok;
}

}  // namespace xray
