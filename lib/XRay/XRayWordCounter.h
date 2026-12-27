#pragma once

#include <cstddef>
#include <cstdint>

namespace xray {

// Counts the words of one XHTML file as it streams past, the way the sidecar builder
// does (plain_text() in make_sidecar.py): the text of <body>, without <script> and
// <style> elements, where only a block element, a line break or white space ends a
// word. Sidecar percentages are shares of the book's words, so the reading position
// must be counted the same way, down to what the builder does with comments.
//
// The builder makes passes over the whole file; this makes one. Where a pass depends on
// what comes later (a tag is only a tag if a ">" follows, a script is only removed if
// its closing tag follows), the text is counted as it comes and the count is put back
// when the later part arrives.
class WordCounter {
 public:
  void feed(const uint8_t* data, size_t length);
  uint32_t words() const { return bodyClosed ? closedCount : markup.count; }

 private:
  // Turns text with tags and entities into a word count. Knows nothing of <body>,
  // <script> or <style>. Small and plain, so that it can be copied and put back.
  struct Markup {
    // Text: also inside a tag that is not a block, until its ">" shows it was a tag.
    // TagName and BlockRest read a tag met in the text. Such a tag that is not a block
    // may hold block tags, as a comment does: NestedName and NestedRest read those.
    enum class State : uint8_t { Text, Entity, TagName, BlockRest, NestedName, NestedRest };

    void step(uint8_t byte);
    void character(uint32_t cp);
    bool nameByte(char c);

    uint32_t count = 0;
    State state = State::Text;
    bool inWord = false;

    // Inside "<...": the count and word state to put back at the ">", and whether
    // anything has followed the "<" yet ("<>" is not a tag).
    bool inTag = false;
    bool tagEmpty = false;
    bool tagInWord = false;
    uint32_t tagCount = 0;

    // Pending UTF-8 sequence.
    uint32_t codepoint = 0;
    uint8_t continuation = 0;

    // Name of the tag or entity being read, tags in lower case. Empty when too long.
    char name[12] = {};
    uint8_t nameLen = 0;
    bool nameSeen = false;
    bool closingTag = false;
  };

  void step(uint8_t byte);

  // A <script> or <style> element whose opening tag has been read. It is removed only
  // if its closing tag follows, so the text goes on being counted and `before`, the
  // markup as it was ahead of the element, is put back when the closing tag arrives.
  struct Skip {
    Markup before;
    uint32_t opened = 0;
    bool open = false;
    uint8_t closeAt = 0;
  };

  Markup markup;
  // `markup` as it was before the last "<".
  Markup beforeTag;

  // <body ...>: the first one starts the count; the last </body> ends it.
  bool bodySeen = false;
  bool bodyOpening = false;
  bool bodyClosed = false;
  uint32_t closedCount = 0;
  uint8_t bodyOpenAt = 0;
  uint8_t bodyCloseAt = 0;

  // One of each can be open at a time: the first closing tag ends the first opening one.
  // skipNamed and skipOpening hold 1 + the index of the element whose opening tag is
  // being read, right after its name and up to its ">".
  Skip skips[2];
  uint32_t skipsOpened = 0;
  uint8_t skipNamed = 0;
  uint8_t skipOpening = 0;
  uint8_t skipOpenAt[2] = {};
};

}  // namespace xray
