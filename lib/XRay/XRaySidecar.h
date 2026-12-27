#pragma once

#include <StreamingJsonParser.h>

#include <cstdint>
#include <string>
#include <string_view>

#include "XRayIo.h"

namespace xray {

inline constexpr std::string_view SIDECAR_FORMAT = "kobalt-xray/1";

// Stands for "no position of its own" where a percentage of the book is expected.
inline constexpr float NO_POSITION = -1.0f;

// Receives the parts of each entry of a sidecar, in file order. Only items the format
// accepts arrive: "at" is a number from 0 to 100 and every text is a JSON string.
class EntryHandler {
 public:
  virtual ~EntryHandler() = default;
  // `offset` is where the entry's object starts in the sidecar.
  virtual void entryStart(uint32_t offset) = 0;
  virtual void entryId(std::string_view id) = 0;
  virtual void entryName(std::string_view name) = 0;
  // `at` is NO_POSITION for an alias that is known as soon as the entry is.
  virtual void alias(std::string_view text, float at) = 0;
  virtual void summary(float at, std::string_view text) = 0;
  virtual void relationship(float at, std::string_view with, std::string_view text) = 0;
  virtual void appearance(float at, std::string_view where) = 0;
  virtual void entryEnd() = 0;
};

// Streams a "kobalt-xray/1" sidecar through a handler without holding the document.
// About 3 KB with its buffers: allocate it on the heap.
class SidecarReader {
 public:
  // With keepTexts false the summary, relationship and appearance texts arrive empty.
  SidecarReader(EntryHandler& handler, bool keepTexts);
  SidecarReader(const SidecarReader&) = delete;
  SidecarReader& operator=(const SidecarReader&) = delete;

  // Every entry of the file, read from the source's current position (its start).
  Status readAll(Source& source);
  // Only the entry whose object starts at `offset`.
  Status readEntry(Source& source, uint32_t offset);

 private:
  enum class Node : uint8_t {
    Other,
    Root,
    Characters,
    Entry,
    Aliases,
    AliasItem,
    Summaries,
    SummaryItem,
    Relationships,
    RelationshipItem,
    Appearances,
    AppearanceItem,
  };
  enum class Key : uint8_t {
    None,
    Format,
    Characters,
    Id,
    Name,
    Aliases,
    Summary,
    Relationships,
    Appearances,
    At,
    Text,
    With,
    Where
  };

  // The object of one alias, summary, relationship or appearance while it is read.
  struct Item {
    float at = NO_POSITION;
    bool hasText = false;
    bool hasWith = false;
    std::string text;
    std::string with;
  };

  static constexpr uint8_t MAX_TRACKED_DEPTH = 8;

  static void onKey(void* ctx, const char* key, size_t len);
  static void onString(void* ctx, const char* value, size_t len);
  static void onStringPrefix(void* ctx, const char* value, size_t len);
  static void onNumber(void* ctx, const char* value, size_t len);
  static void onBool(void* ctx, bool value);
  static void onNull(void* ctx);
  static void onObjectStart(void* ctx);
  static void onObjectEnd(void* ctx);
  static void onArrayStart(void* ctx);
  static void onArrayEnd(void* ctx);

  void reset(bool entryOnly);
  Status pump(Source& source, uint32_t offset);
  Node top() const;
  void push(bool isObject);
  void pop();
  void stringValue(std::string_view value, bool truncated);

  EntryHandler& handler;
  const bool keepTexts;
  StreamingJsonParser parser;
  Node stack[MAX_TRACKED_DEPTH] = {};
  uint8_t depth = 0;
  Key key = Key::None;
  Item item;
  uint32_t currentOffset = 0;
  bool entryOnly = false;
  bool entryDone = false;
  bool formatSeen = false;
  bool formatOk = false;
  uint8_t buffer[512] = {};
};

}  // namespace xray
