// From Zentalio (mikstraz/Zentalio, src/tts, MIT).
#include "SpeechText.h"

#include <algorithm>
#include <initializer_list>
#include <iterator>

namespace tts {
namespace {

bool isSpace(const char c) { return c == ' ' || c == '\n' || c == '\r' || c == '\t'; }

bool isLower(const char c) { return c >= 'a' && c <= 'z'; }

// Byte length of the UTF-8 sequence at text[i] if it is one of `marks`.
size_t matchAny(std::string_view text, const size_t i, std::initializer_list<std::string_view> marks) {
  for (const auto mark : marks) {
    // cppcheck-suppress useStlAlgorithm ; the length is the answer, not the mark
    if (text.substr(i, mark.size()) == mark) return mark.size();
  }
  return 0;
}

size_t sentenceEndAt(std::string_view text, const size_t i) {
  return matchAny(text, i, {".", "!", "?", "\xE2\x80\xA6" /* … */});
}

size_t closerAt(std::string_view text, const size_t i) {
  return matchAny(text, i, {"\"", "'", ")", "]", "\xE2\x80\x99" /* ’ */, "\xE2\x80\x9D" /* ” */, "\xC2\xBB" /* » */});
}

size_t clauseBreakAt(std::string_view text, const size_t i) {
  return matchAny(text, i, {",", ";", ":", "\xE2\x80\x94" /* — */, "\xE2\x80\x93" /* – */});
}

// Removes leading whitespace, a no-break space or an em-space indent.
std::string_view cleanWord(std::string_view word) {
  for (;;) {
    if (!word.empty() && isSpace(word.front())) {
      word.remove_prefix(1);
    } else if (word.substr(0, 2) == "\xC2\xA0") {
      word.remove_prefix(2);
    } else if (word.substr(0, 3) == "\xE2\x80\x83") {
      word.remove_prefix(3);
    } else {
      return word;
    }
  }
}

bool isLetter(const char c) { return isLower(c) || (c >= 'A' && c <= 'Z'); }

char lowered(const char c) { return (c >= 'A' && c <= 'Z') ? static_cast<char>(c - 'A' + 'a') : c; }

bool isVowel(const char c) {
  const char l = lowered(c);
  return l == 'a' || l == 'e' || l == 'i' || l == 'o' || l == 'u';
}

// The rest of a common word that the rule below would take for a word of its
// own: "A" + "re", "I" + "ce". Pairs that sound the same joined or apart
// ("Along" and "A long") are not listed.
bool restOfCommonWord(const char initial, std::string_view rest) {
  static constexpr std::string_view AFTER_A[] = {"re",    "ny",      "nyone",  "nything", "nybody",
                                                 "nyway", "nywhere", "nother", "mong",    "bove",
                                                 "ble",   "pril",    "lice",   "my",      "lex"};
  static constexpr std::string_view AFTER_I[] = {"ce",   "cy",     "ron",   "rony",   "dea", "deas", "magine",
                                                 "taly", "talian", "sland", "slands", "tem", "tems", "vory",
                                                 "rish", "reland", "gnore", "sabel",  "van", "ris"};
  char lower[10];
  if (rest.size() > sizeof(lower)) return false;
  for (size_t i = 0; i < rest.size(); ++i) lower[i] = lowered(rest[i]);
  const std::string_view wanted(lower, rest.size());
  const auto isWanted = [wanted](const std::string_view word) { return word == wanted; };
  if (initial == 'A') return std::any_of(std::begin(AFTER_A), std::end(AFTER_A), isWanted);
  return std::any_of(std::begin(AFTER_I), std::end(AFTER_I), isWanted);
}

// Whether an initial letter is a word by itself and not the first letter of
// `next`. The page does not keep which it was, so this goes by English: only
// "A" and "I" are words, and only before something that can start a word
// ("A man", "I was"), not before the rest of "After", "It", "Aunt" or "I'm".
bool initialStandsAlone(const char initial, std::string_view next) {
  if (initial != 'A' && initial != 'I') return false;
  size_t letters = 0;
  bool hasVowel = false;
  while (letters < next.size() && isLetter(next[letters])) {
    hasVowel = hasVowel || isVowel(next[letters]) || lowered(next[letters]) == 'y';
    ++letters;
  }
  if (letters < 2 || !hasVowel) return false;
  if (restOfCommonWord(initial, next.substr(0, letters))) return false;
  if (isVowel(next[0])) return initial == 'I';  // "I am"; "A" is "An" before a vowel
  if (isVowel(next[1]) || lowered(next[1]) == 'y') return true;
  // Two consonants: a word only where English words begin with them.
  const char pair[2] = {lowered(next[0]), lowered(next[1])};
  return matchAny(std::string_view(pair, 2), 0,
                  {"bl", "br", "ch", "cl", "cr", "dr", "dw", "fl", "fr", "gh", "gl", "gn", "gr", "kn", "ph", "pl", "pr",
                   "rh", "sc", "sh", "sk", "sl", "sm", "sn", "sp", "sq", "st", "sw", "th", "tr", "tw", "wh", "wr"}) !=
         0;
}

}  // namespace

uint32_t SpeechTextBuilder::addWord(std::string_view word, const uint32_t sourceStart, const uint32_t sourceEnd,
                                    const bool paragraphStart, const bool discretionaryHyphen) {
  word = cleanWord(word);
  if (word.empty()) return NO_TEXT;

  char separator = 0;
  if (initial_ != 0) {
    if (initialStandsAlone(initial_, word)) separator = ' ';
    initial_ = 0;
  } else if (hasWords_) {
    const bool sourceKnown = lastEnd_ != UNKNOWN_SOURCE_OFFSET && sourceStart != UNKNOWN_SOURCE_OFFSET;
    if (paragraphStart) {
      separator = '\n';
    } else if (sourceKnown ? sourceStart > lastEnd_ : !lastHyphenated_) {
      separator = ' ';
    }
  }
  if (discretionaryHyphen && word.back() == '-') word.remove_suffix(1);
  if (keepsText_) {
    if (separator) text_.push_back(separator);
    text_.append(word);
  }
  if (separator) ++length_;
  const uint32_t at = length_;
  length_ += static_cast<uint32_t>(word.size());
  hasWords_ = true;
  lastEnd_ = sourceEnd;
  lastHyphenated_ = discretionaryHyphen;
  return at;
}

void SpeechTextBuilder::addInitial(std::string_view letter) {
  letter = cleanWord(letter);
  if (addWord(letter, UNKNOWN_SOURCE_OFFSET, UNKNOWN_SOURCE_OFFSET, /*paragraphStart=*/true, false) == NO_TEXT) return;
  initial_ = letter.back();
}

std::string SpeechTextBuilder::take() {
  std::string out;
  out.swap(text_);
  return out;
}

SpeechTextBuilder SpeechTextBuilder::placer() const {
  SpeechTextBuilder copy;
  copy.length_ = length_;
  copy.lastEnd_ = lastEnd_;
  copy.hasWords_ = hasWords_;
  copy.lastHyphenated_ = lastHyphenated_;
  copy.initial_ = initial_;
  copy.keepsText_ = false;
  return copy;
}

// End of the first sentence or paragraph that finishes within `limit` bytes,
// or 0. A full stop followed by a lower-case word (e.g. "etc. and") does not
// end a sentence; one at the very end of the text does.
size_t SpeechChunker::boundaryWithin(const size_t limit) const {
  const std::string_view text(pending_);
  for (size_t i = 0; i < text.size() && i < limit; ++i) {
    if (text[i] == '\n') return i + 1;
    size_t end = sentenceEndAt(text, i);
    if (end == 0) continue;
    end += i;
    while (end < text.size()) {
      const size_t more = sentenceEndAt(text, end) + closerAt(text, end);
      if (more == 0) break;
      end += more;
    }
    if (end > limit) return 0;
    if (end == text.size()) return end;
    if (!isSpace(text[end])) {
      i = end - 1;
      continue;
    }
    size_t following = end;
    while (following < text.size() && isSpace(text[following])) ++following;
    if (following < text.size() && isLower(text[following])) {
      i = end - 1;
      continue;
    }
    return end;
  }
  return 0;
}

// Last clause break, else last space, that keeps the piece within `limit`.
size_t SpeechChunker::breakWithin(const size_t limit) const {
  const std::string_view text(pending_);
  size_t clause = 0;
  size_t space = 0;
  for (size_t i = 0; i < text.size() && i < limit; ++i) {
    if (const size_t len = clauseBreakAt(text, i); len != 0 && i + len <= limit) clause = i + len;
    if (isSpace(text[i])) space = i;
  }
  if (clause != 0) return clause;
  if (space != 0) return space;
  // One word longer than the limit: cut at a UTF-8 character start.
  size_t cut = limit;
  while (cut > 1 && (static_cast<uint8_t>(text[cut]) & 0xC0) == 0x80) --cut;
  return cut;
}

bool SpeechChunker::next(std::string& out, const bool flush) {
  size_t start = 0;
  while (start < pending_.size() && isSpace(pending_[start])) ++start;
  pending_.erase(0, start);
  consumed_ += static_cast<uint32_t>(start);
  if (pending_.empty()) return false;

  size_t end = boundaryWithin(maxChars_);
  if (end == 0) {
    if (pending_.size() > maxChars_) {
      end = breakWithin(maxChars_);
    } else if (flush) {
      end = pending_.size();
    } else {
      return false;
    }
  }
  out.assign(pending_, 0, end);
  while (!out.empty() && isSpace(out.back())) out.pop_back();
  pending_.erase(0, end);
  pieceStart_ = consumed_;
  pieceEnd_ = consumed_ + static_cast<uint32_t>(out.size());
  consumed_ += static_cast<uint32_t>(end);
  return true;
}

}  // namespace tts
