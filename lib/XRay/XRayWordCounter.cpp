#include "XRayWordCounter.h"

#include <cstdlib>
#include <string_view>

// The builder's passes, in its order:
//   1. keep what lies between the first "<body ...>" and the last "</body>";
//   2. replace every "<script ...> ... </script>" and "<style ...> ... </style>" with a space;
//   3. replace every block tag with a space;
//   4. remove every other "<...>";
//   5. decode entities and split on white space.
// WordCounter::step() does 1 and 2 on the raw bytes; Markup does 3 to 5.

namespace xray {

namespace {

// Opening and closing tags of the elements whose content is not text.
constexpr std::string_view SKIP_OPEN[] = {"<script", "<style"};
constexpr std::string_view SKIP_CLOSE[] = {"</script>", "</style>"};

// Elements that end a word. An inline element does not: "<b>T</b>urner" is one word.
constexpr std::string_view BLOCK_TAGS[] = {
    "p",     "div",    "li",     "ul",     "ol",         "dl",      "dt",      "dd",        "tr",
    "td",    "th",     "table",  "pre",    "hr",         "br",      "img",     "nav",       "body",
    "aside", "figure", "header", "footer", "blockquote", "section", "article", "figcaption"};

// Named references to white space that fit the name buffer.
constexpr std::string_view SPACE_ENTITIES[] = {"nbsp",  "ensp",   "emsp",   "thinsp",  "emsp13", "emsp14",
                                               "numsp", "puncsp", "hairsp", "NewLine", "Tab",    "ThinSpace"};

bool isBlockTag(const std::string_view tag) {
  if (tag.size() == 2 && tag[0] == 'h' && tag[1] >= '1' && tag[1] <= '6') return true;
  for (const auto block : BLOCK_TAGS) {
    if (tag == block) return true;
  }
  return false;
}

// White space as Python's str.split() sees it, plus the no-break space.
bool isSpace(const uint32_t cp) {
  return (cp >= 0x09 && cp <= 0x0D) || (cp >= 0x1C && cp <= 0x20) || cp == 0x85 || cp == 0xA0 || cp == 0x1680 ||
         (cp >= 0x2000 && cp <= 0x200A) || cp == 0x2028 || cp == 0x2029 || cp == 0x202F || cp == 0x205F || cp == 0x3000;
}

bool isNameChar(const char c) {
  return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_';
}

char lower(const char c) { return static_cast<char>(c >= 'A' && c <= 'Z' ? c + 0x20 : c); }

// Follows `pattern` through the bytes, one call per byte; true on its last byte. Every
// pattern here starts with its only "<", so a mismatch can only restart on that byte.
bool matches(uint8_t& at, const std::string_view pattern, const char c) {
  if (c == pattern[at]) {
    if (++at < pattern.size()) return false;
    at = 0;
    return true;
  }
  at = c == pattern[0] ? 1 : 0;
  return false;
}

}  // namespace

void WordCounter::Markup::character(const uint32_t cp) {
  tagEmpty = false;
  if (isSpace(cp)) {
    inWord = false;
  } else if (!inWord) {
    inWord = true;
    ++count;
  }
}

// Adds `c` to the tag name being read. False when the name ended before `c`.
bool WordCounter::Markup::nameByte(const char c) {
  if (c == '/' && !nameSeen && !closingTag) {
    closingTag = true;
    return true;
  }
  if (!isNameChar(c)) return false;
  nameSeen = true;
  if (nameLen < sizeof(name) - 1) {
    name[nameLen++] = lower(c);
    return true;
  }
  // Longer than any name this cares about.
  nameLen = 0;
  return false;
}

void WordCounter::Markup::step(const uint8_t byte) {
  const char c = static_cast<char>(byte);
  switch (state) {
    case State::TagName:
    case State::NestedName: {
      if (nameByte(c)) return;
      if (isBlockTag({name, nameLen})) {
        state = state == State::TagName ? State::BlockRest : State::NestedRest;
        step(byte);
        return;
      }
      if (state == State::TagName) {
        // Not a block. It is a tag if a ">" follows; until one does, it is text.
        inTag = true;
        tagCount = count;
        tagInWord = inWord;
      }
      const bool bare = !nameSeen && !closingTag;
      character('<');
      tagEmpty = state == State::TagName && bare;
      state = State::Text;
      step(byte);
      return;
    }

    case State::BlockRest:
    case State::NestedRest:
      if (c != '>') return;
      // A block tag is a space, also inside a tag.
      inWord = false;
      tagEmpty = false;
      state = State::Text;
      return;

    case State::Entity:
      if (c == ';' && nameLen > 0) {
        name[nameLen] = '\0';
        state = State::Text;
        const std::string_view entity(name, nameLen);
        if (entity.size() > 1 && entity[0] == '#') {
          const bool hex = entity[1] == 'x' || entity[1] == 'X';
          const auto cp = static_cast<uint32_t>(strtoul(name + (hex ? 2 : 1), nullptr, hex ? 16 : 10));
          // Python's html.unescape() drops these control characters and reads 0x80 to
          // 0x9F as Windows-1252 punctuation, never as a space.
          const bool dropped = (cp >= 0x01 && cp <= 0x08) || cp == 0x0B || (cp >= 0x0E && cp <= 0x1F) || cp == 0x7F;
          if (!dropped) character(cp >= 0x80 && cp <= 0x9F ? 'x' : cp);
          return;
        }
        for (const auto space : SPACE_ENTITIES) {
          if (entity == space) {
            character(' ');
            return;
          }
        }
        character('x');
        return;
      }
      if ((isNameChar(c) || c == '#') && nameLen < sizeof(name) - 1) {
        name[nameLen++] = c;
        return;
      }
      // A bare "&" and what followed it are ordinary text.
      state = State::Text;
      character('&');
      [[fallthrough]];

    case State::Text:
      if (c == '<') {
        state = inTag ? State::NestedName : State::TagName;
        nameLen = 0;
        nameSeen = false;
        closingTag = false;
        continuation = 0;
      } else if (c == '>' && inTag) {
        inTag = false;
        if (tagEmpty) {
          character('>');
        } else {
          count = tagCount;
          inWord = tagInWord;
        }
        continuation = 0;
      } else if (c == '&') {
        state = State::Entity;
        nameLen = 0;
        continuation = 0;
        tagEmpty = false;
      } else if (continuation > 0 && (byte & 0xC0) == 0x80) {
        codepoint = (codepoint << 6) | (byte & 0x3F);
        if (--continuation == 0) character(codepoint);
      } else if (byte >= 0xF0) {
        codepoint = byte & 0x07;
        continuation = 3;
      } else if (byte >= 0xE0) {
        codepoint = byte & 0x0F;
        continuation = 2;
      } else if (byte >= 0xC0) {
        codepoint = byte & 0x1F;
        continuation = 1;
      } else {
        // A stray continuation byte is some character, never a space.
        continuation = 0;
        character(byte < 0x80 ? byte : 'x');
      }
      return;
  }
}

void WordCounter::feed(const uint8_t* data, const size_t length) {
  for (size_t i = 0; i < length; ++i) step(data[i]);
}

void WordCounter::step(const uint8_t byte) {
  const char c = lower(static_cast<char>(byte));
  const bool readingSkipTag = skipNamed != 0 || skipOpening != 0;
  if (c == '<' && !readingSkipTag) beforeTag = markup;
  markup.step(byte);

  if (!bodySeen) {
    if (bodyOpening) {
      if (c != '>') return;
      // Only the body counts: forget <head> and start again.
      *this = WordCounter();
      bodySeen = true;
      return;
    }
    if (matches(bodyOpenAt, "<body", c)) bodyOpening = true;
  } else if (matches(bodyCloseAt, "</body>", c)) {
    // The body ends at the last of these; the count so far stands unless another comes.
    bodyClosed = true;
    closedCount = markup.count;
  }

  for (size_t kind = 0; kind < 2; ++kind) {
    Skip& skip = skips[kind];
    if (!skip.open || !matches(skip.closeAt, SKIP_CLOSE[kind], c)) continue;
    // The element is complete: it was never text, and leaves one space. An element of
    // the other kind that opened inside it went with it.
    Skip& other = skips[1 - kind];
    if (other.open && other.opened > skip.opened) other.open = false;
    markup = skip.before;
    markup.step(' ');
    skip.open = false;
  }

  if (readingSkipTag) {
    // After the name: "<scripts" is another element. Then the tag runs to its ">".
    if (skipNamed != 0 && !isNameChar(c)) skipOpening = skipNamed;
    skipNamed = 0;
    if (skipOpening == 0 || c != '>') return;
    Skip& skip = skips[skipOpening - 1];
    skipOpening = 0;
    if (skip.open) return;
    skip.open = true;
    skip.opened = ++skipsOpened;
    skip.closeAt = 0;
    skip.before = beforeTag;
    return;
  }
  for (size_t kind = 0; kind < 2; ++kind) {
    if (matches(skipOpenAt[kind], SKIP_OPEN[kind], c)) skipNamed = static_cast<uint8_t>(kind + 1);
  }
}

}  // namespace xray
