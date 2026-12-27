#include "XRayText.h"

namespace xray {

namespace {

// U+2019 followed by "s".
constexpr std::string_view CURLY_POSSESSIVE = "\xE2\x80\x99s";

bool isAsciiSpace(const uint32_t cp) { return cp == ' ' || (cp >= '\t' && cp <= '\r'); }

// Soft hyphen and zero-width characters: in the text of a book, never part of a name.
bool isInvisible(const uint32_t cp) { return cp == 0xAD || (cp >= 0x200B && cp <= 0x200D) || cp == 0xFEFF; }

// Decodes the codepoint at text[pos] and sets `size` to its byte length. A malformed
// byte is returned as itself so that it still takes part in the key.
uint32_t decodeAt(const std::string_view text, const size_t pos, size_t& size) {
  const auto lead = static_cast<uint8_t>(text[pos]);
  size = 1;
  if (lead < 0x80) return lead;
  size_t extra = 0;
  uint32_t cp = 0;
  if ((lead & 0xE0) == 0xC0) {
    extra = 1;
    cp = lead & 0x1F;
  } else if ((lead & 0xF0) == 0xE0) {
    extra = 2;
    cp = lead & 0x0F;
  } else if ((lead & 0xF8) == 0xF0) {
    extra = 3;
    cp = lead & 0x07;
  } else {
    return lead;
  }
  if (pos + extra >= text.size()) return lead;
  for (size_t i = 1; i <= extra; ++i) {
    const auto next = static_cast<uint8_t>(text[pos + i]);
    if ((next & 0xC0) != 0x80) return lead;
    cp = (cp << 6) | (next & 0x3F);
  }
  size = extra + 1;
  return cp;
}

void appendCodepoint(std::string& out, const uint32_t cp) {
  if (cp < 0x80) {
    out.push_back(static_cast<char>(cp));
  } else if (cp < 0x800) {
    out.push_back(static_cast<char>(0xC0 | (cp >> 6)));
    out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
  } else if (cp < 0x10000) {
    out.push_back(static_cast<char>(0xE0 | (cp >> 12)));
    out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
    out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
  } else {
    out.push_back(static_cast<char>(0xF0 | (cp >> 18)));
    out.push_back(static_cast<char>(0x80 | ((cp >> 12) & 0x3F)));
    out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
    out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
  }
}

// Lowercase partner of an uppercase Latin, Greek or Cyrillic letter.
uint32_t lowerCodepoint(const uint32_t cp) {
  if (cp >= 'A' && cp <= 'Z') return cp + 0x20;
  if (cp < 0xC0) return cp;
  if (cp <= 0xDE) return cp == 0xD7 ? cp : cp + 0x20;  // Latin-1 (skips the multiplication sign)
  if (cp < 0x100) return cp;
  if (cp <= 0x17F) {
    if (cp == 0x130 || cp == 0x131 || cp == 0x138 || cp == 0x149 || cp == 0x17F) return cp;
    if (cp == 0x178) return 0xFF;
    // Latin Extended-A pairs: uppercase on even codepoints, except the two odd-aligned runs.
    const bool oddAligned = (cp >= 0x139 && cp <= 0x148) || (cp >= 0x179 && cp <= 0x17E);
    return (cp % 2 == (oddAligned ? 1u : 0u)) ? cp + 1 : cp;
  }
  if (cp >= 0x391 && cp <= 0x3A9) return cp == 0x3A2 ? cp : cp + 0x20;  // Greek
  if (cp >= 0x410 && cp <= 0x42F) return cp + 0x20;                     // Cyrillic
  if (cp >= 0x400 && cp <= 0x40F) return cp + 0x50;
  return cp;
}

// Characters that surround a word in running text without being part of it.
bool isEdge(const uint32_t cp) {
  if (cp <= ' ') return true;
  if (cp < 0x80) {
    return (cp >= '!' && cp <= '/') || (cp >= ':' && cp <= '@') || (cp >= '[' && cp <= '`') || (cp >= '{' && cp <= '~');
  }
  return cp == 0xA0 || cp == 0xA1 || cp == 0xAB || cp == 0xBB ||
         cp == 0xBF                                        // no-break space, inverted marks, guillemets
         || (cp >= 0x2010 && cp <= 0x2015)                 // hyphens and dashes
         || (cp >= 0x2018 && cp <= 0x201F)                 // curly quotes
         || cp == 0x2026 || cp == 0x2039 || cp == 0x203A;  // ellipsis, single guillemets
}

std::string_view trimEdges(std::string_view text) {
  while (!text.empty()) {
    size_t size = 0;
    if (!isEdge(decodeAt(text, 0, size))) break;
    text.remove_prefix(size);
  }
  while (!text.empty()) {
    size_t start = text.size() - 1;
    while (start > 0 && (static_cast<uint8_t>(text[start]) & 0xC0) == 0x80) --start;
    size_t size = 0;
    if (!isEdge(decodeAt(text, start, size))) break;
    text.remove_suffix(text.size() - start);
  }
  return text;
}

}  // namespace

std::string normalizeKey(const std::string_view text) {
  std::string lowered;
  lowered.reserve(text.size());
  bool pendingSpace = false;
  for (size_t pos = 0; pos < text.size();) {
    size_t size = 0;
    const uint32_t cp = decodeAt(text, pos, size);
    pos += size;
    if (isInvisible(cp)) continue;
    if (isAsciiSpace(cp)) {
      pendingSpace = !lowered.empty();
      continue;
    }
    if (pendingSpace) lowered.push_back(' ');
    pendingSpace = false;
    appendCodepoint(lowered, lowerCodepoint(cp));
  }

  std::string_view key = trimEdges(lowered);
  // "turner's" and "turner’s" are looked up as "turner".
  for (const std::string_view possessive : {std::string_view("'s"), CURLY_POSSESSIVE}) {
    if (key.size() > possessive.size() && key.ends_with(possessive)) {
      key.remove_suffix(possessive.size());
      break;
    }
  }
  return std::string(key);
}

std::string_view trimWord(const std::string_view word) { return trimEdges(word); }

uint64_t hashKey(const std::string_view key) {
  // FNV-1a, 64 bits.
  uint64_t hash = 0xCBF29CE484222325ull;
  for (const char c : key) {
    hash ^= static_cast<uint8_t>(c);
    hash *= 0x100000001B3ull;
  }
  return hash;
}

std::string_view withoutArticle(const std::string_view key) {
  constexpr std::string_view article = "the ";
  if (key.size() <= article.size() || !key.starts_with(article)) return {};
  return key.substr(article.size());
}

void appendHtmlEscaped(std::string& out, const std::string_view text) {
  for (const char c : text) {
    switch (c) {
      case '&':
        out.append("&amp;");
        break;
      case '<':
        out.append("&lt;");
        break;
      case '>':
        out.append("&gt;");
        break;
      case '"':
        out.append("&quot;");
        break;
      default:
        out.push_back(c);
        break;
    }
  }
}

}  // namespace xray
