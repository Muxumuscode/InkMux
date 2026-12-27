#pragma once
// From Zentalio (mikstraz/Zentalio, src/tts, MIT).

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

namespace tts {

constexpr uint32_t UNKNOWN_SOURCE_OFFSET = UINT32_MAX;

// Joins laid-out words into plain text the way clippings do: a gap between
// source offsets is a space, a paragraph start is a newline, and a rendered
// discretionary hyphen is dropped. The join state carries across take(), so a
// word broken over two pages is read as one word.
class SpeechTextBuilder {
 public:
  // No text: addWord()'s answer for a word that is only white space.
  static constexpr uint32_t NO_TEXT = UINT32_MAX;

  // Returns where the word's first byte sits in all the text built so far, taken
  // or not, or NO_TEXT.
  uint32_t addWord(std::string_view word, uint32_t sourceStart, uint32_t sourceEnd, bool paragraphStart,
                   bool discretionaryHyphen);
  // A paragraph's initial letter that the page holds apart from its word (a
  // drop cap, with any leading punctuation). The next word joins it unless
  // the letter reads as a word by itself.
  void addInitial(std::string_view letter);
  // Moves out the text added since the last call.
  std::string take();
  // Bytes built so far, taken or not.
  uint32_t length() const { return length_; }
  // A builder that goes on from here but keeps no text: it only places words.
  SpeechTextBuilder placer() const;
  // New chapter: the next word joins nothing before it. Places go on counting.
  void startSection() {
    lastEnd_ = UNKNOWN_SOURCE_OFFSET;
    hasWords_ = false;
    lastHyphenated_ = false;
    initial_ = 0;
  }

 private:
  std::string text_;
  uint32_t length_ = 0;
  uint32_t lastEnd_ = UNKNOWN_SOURCE_OFFSET;
  bool hasWords_ = false;
  bool lastHyphenated_ = false;
  bool keepsText_ = true;
  char initial_ = 0;  // last byte of an initial letter the next word follows, or 0
};

// Cuts text into pieces the engine can speak in bounded memory: at sentence
// ends and paragraph breaks, or else at the last clause or word break that
// keeps a piece within maxChars bytes.
class SpeechChunker {
 public:
  explicit SpeechChunker(size_t maxChars) : maxChars_(maxChars) {}

  void append(std::string_view text) { pending_.append(text); }
  // Next piece. Without flush, an unfinished last sentence waits for more text.
  bool next(std::string& out, bool flush);
  // Where the piece next() last returned sits in all the text appended so far:
  // its first byte, and the byte after its last one.
  uint32_t pieceStart() const { return pieceStart_; }
  uint32_t pieceEnd() const { return pieceEnd_; }

 private:
  size_t boundaryWithin(size_t limit) const;
  size_t breakWithin(size_t limit) const;

  std::string pending_;
  size_t maxChars_;
  // Bytes of appended text that have left pending_.
  uint32_t consumed_ = 0;
  uint32_t pieceStart_ = 0;
  uint32_t pieceEnd_ = 0;
};

}  // namespace tts
