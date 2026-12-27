#include "XRaySidecar.h"

#include <cstdlib>
#include <cstring>

namespace xray {

namespace {

// U+2026, appended to a text the parser had to cut.
constexpr std::string_view ELLIPSIS = "\xE2\x80\xA6";

// A percentage of the book, or NO_POSITION when the number is not one.
float parsePosition(const char* value, const size_t len) {
  char text[32];
  if (len == 0 || len >= sizeof(text)) return NO_POSITION;
  memcpy(text, value, len);
  text[len] = '\0';
  char* end = nullptr;
  const float number = strtof(text, &end);
  if (end != text + len || !(number >= 0.0f && number <= 100.0f)) return NO_POSITION;
  return number;
}

}  // namespace

SidecarReader::SidecarReader(EntryHandler& handler, const bool keepTexts)
    : handler(handler),
      keepTexts(keepTexts),
      parser(JsonCallbacks{this, onKey, onString, onNumber, onBool, onNull, onObjectStart, onObjectEnd, onArrayStart,
                           onArrayEnd, onStringPrefix}) {}

void SidecarReader::reset(const bool entry) {
  parser.reset();
  entryOnly = entry;
  entryDone = false;
  formatSeen = false;
  formatOk = false;
  key = Key::None;
  depth = 0;
  if (entry) {
    // An entry read on its own sits where it does in the whole file.
    stack[0] = Node::Root;
    stack[1] = Node::Characters;
    depth = 2;
  }
}

Status SidecarReader::readAll(Source& source) {
  reset(false);
  const Status status = pump(source, 0);
  if (status != Status::Ok) return status;
  if (depth != 0) return Status::Malformed;
  return formatSeen && formatOk ? Status::Ok : Status::WrongFormat;
}

Status SidecarReader::readEntry(Source& source, const uint32_t offset) {
  if (!source.seek(offset)) return Status::IoError;
  reset(true);
  const Status status = pump(source, offset);
  if (status != Status::Ok) return status;
  return entryDone ? Status::Ok : Status::Malformed;
}

Status SidecarReader::pump(Source& source, uint32_t offset) {
  for (;;) {
    const int count = source.read(buffer, sizeof(buffer));
    if (count < 0) return Status::IoError;
    if (count == 0) return Status::Ok;
    for (int i = 0; i < count; ++i) {
      // One byte at a time, so a callback knows which byte it answers.
      currentOffset = offset + static_cast<uint32_t>(i);
      parser.feed(reinterpret_cast<const char*>(buffer) + i, 1);
      if (parser.hasError()) return Status::Malformed;
      if (entryDone) return Status::Ok;
    }
    offset += static_cast<uint32_t>(count);
  }
}

SidecarReader::Node SidecarReader::top() const {
  if (depth == 0 || depth > MAX_TRACKED_DEPTH) return Node::Other;
  return stack[depth - 1];
}

void SidecarReader::push(const bool isObject) {
  Node node = Node::Other;
  if (depth == 0) {
    if (isObject) node = Node::Root;
  } else {
    switch (top()) {
      case Node::Root:
        if (!isObject && key == Key::Characters) node = Node::Characters;
        break;
      case Node::Characters:
        if (isObject) node = Node::Entry;
        break;
      case Node::Entry:
        if (isObject) break;
        if (key == Key::Aliases) node = Node::Aliases;
        if (key == Key::Summary) node = Node::Summaries;
        if (key == Key::Relationships) node = Node::Relationships;
        if (key == Key::Appearances) node = Node::Appearances;
        break;
      case Node::Aliases:
        if (isObject) node = Node::AliasItem;
        break;
      case Node::Summaries:
        if (isObject) node = Node::SummaryItem;
        break;
      case Node::Relationships:
        if (isObject) node = Node::RelationshipItem;
        break;
      case Node::Appearances:
        if (isObject) node = Node::AppearanceItem;
        break;
      default:
        break;
    }
  }
  if (depth < MAX_TRACKED_DEPTH) stack[depth] = node;
  if (depth < UINT8_MAX) ++depth;
  key = Key::None;

  if (node == Node::Entry) {
    handler.entryStart(currentOffset);
  } else if (node == Node::AliasItem || node == Node::SummaryItem || node == Node::RelationshipItem ||
             node == Node::AppearanceItem) {
    item.at = NO_POSITION;
    item.hasText = false;
    item.hasWith = false;
    item.text.clear();
    item.with.clear();
  }
}

void SidecarReader::pop() {
  const bool placed = item.at != NO_POSITION;
  switch (top()) {
    case Node::AliasItem:
      if (placed && item.hasText) handler.alias(item.text, item.at);
      break;
    case Node::SummaryItem:
      if (placed && item.hasText) handler.summary(item.at, item.text);
      break;
    case Node::RelationshipItem:
      if (placed && item.hasText && item.hasWith) handler.relationship(item.at, item.with, item.text);
      break;
    case Node::AppearanceItem:
      if (placed && item.hasText) handler.appearance(item.at, item.text);
      break;
    case Node::Entry:
      handler.entryEnd();
      entryDone = entryOnly;
      break;
    default:
      break;
  }
  if (depth > 0) --depth;
  key = Key::None;
}

void SidecarReader::stringValue(const std::string_view value, const bool truncated) {
  const Key valueKey = key;
  key = Key::None;
  switch (top()) {
    case Node::Root:
      if (valueKey == Key::Format) {
        formatSeen = true;
        formatOk = !truncated && value == SIDECAR_FORMAT;
      }
      return;
    case Node::Entry:
      if (valueKey == Key::Id) handler.entryId(value);
      if (valueKey == Key::Name) handler.entryName(value);
      return;
    case Node::Aliases:
      handler.alias(value, NO_POSITION);
      return;
    case Node::AliasItem:
      if (valueKey != Key::Text) return;
      item.text.assign(value);
      item.hasText = true;
      return;
    case Node::RelationshipItem:
      if (valueKey == Key::With) {
        item.with.assign(value);
        item.hasWith = true;
        return;
      }
      break;
    case Node::SummaryItem:
      break;
    case Node::AppearanceItem:
      if (valueKey == Key::Where) {
        item.hasText = true;
        if (keepTexts) item.text.assign(value);
      }
      return;
    default:
      return;
  }
  // The text of a summary or a relationship.
  if (valueKey != Key::Text) return;
  item.hasText = true;
  if (!keepTexts) return;
  item.text.assign(value);
  if (truncated) item.text.append(ELLIPSIS);
}

void SidecarReader::onKey(void* ctx, const char* name, const size_t len) {
  auto& self = *static_cast<SidecarReader*>(ctx);
  const std::string_view text(name, len);
  self.key = Key::None;
  switch (self.top()) {
    case Node::Root:
      if (text == "format") self.key = Key::Format;
      if (text == "characters") self.key = Key::Characters;
      break;
    case Node::Entry:
      if (text == "id") self.key = Key::Id;
      if (text == "name") self.key = Key::Name;
      if (text == "aliases") self.key = Key::Aliases;
      if (text == "summary") self.key = Key::Summary;
      if (text == "relationships") self.key = Key::Relationships;
      if (text == "appearances") self.key = Key::Appearances;
      break;
    case Node::AliasItem:
    case Node::SummaryItem:
    case Node::RelationshipItem:
    case Node::AppearanceItem:
      if (text == "at") self.key = Key::At;
      if (text == "text") self.key = Key::Text;
      if (text == "with") self.key = Key::With;
      if (text == "where") self.key = Key::Where;
      break;
    default:
      break;
  }
}

void SidecarReader::onString(void* ctx, const char* value, const size_t len) {
  static_cast<SidecarReader*>(ctx)->stringValue(std::string_view(value, len), false);
}

void SidecarReader::onStringPrefix(void* ctx, const char* value, size_t len) {
  // The cut may fall inside a character: drop the last one.
  while (len > 0 && (static_cast<uint8_t>(value[len - 1]) & 0xC0) == 0x80) --len;
  if (len > 0 && static_cast<uint8_t>(value[len - 1]) >= 0xC0) --len;
  static_cast<SidecarReader*>(ctx)->stringValue(std::string_view(value, len), true);
}

void SidecarReader::onNumber(void* ctx, const char* value, const size_t len) {
  auto& self = *static_cast<SidecarReader*>(ctx);
  const Node node = self.top();
  const bool inItem = node == Node::AliasItem || node == Node::SummaryItem || node == Node::RelationshipItem ||
                      node == Node::AppearanceItem;
  if (inItem && self.key == Key::At) self.item.at = parsePosition(value, len);
  self.key = Key::None;
}

void SidecarReader::onBool(void* ctx, bool) { static_cast<SidecarReader*>(ctx)->key = Key::None; }

void SidecarReader::onNull(void* ctx) { static_cast<SidecarReader*>(ctx)->key = Key::None; }

void SidecarReader::onObjectStart(void* ctx) { static_cast<SidecarReader*>(ctx)->push(true); }

void SidecarReader::onObjectEnd(void* ctx) { static_cast<SidecarReader*>(ctx)->pop(); }

void SidecarReader::onArrayStart(void* ctx) { static_cast<SidecarReader*>(ctx)->push(false); }

void SidecarReader::onArrayEnd(void* ctx) { static_cast<SidecarReader*>(ctx)->pop(); }

}  // namespace xray
