#include "MiniMux.h"

#include <algorithm>
#include <cstdio>

namespace minimux {

const char* presetId(Preset p) {
  switch (p) {
    case Preset::GoingOn:
      return "going_on";
    case Preset::Explain:
      return "explain";
    case Preset::Characters:
      return "characters";
    default:
      return "";
  }
}

namespace {
bool isContinuation(unsigned char c) { return (c & 0xC0) == 0x80; }

// Length of the valid UTF-8 sequence starting at s[i], or 0 when invalid.
size_t utf8Len(std::string_view s, size_t i) {
  unsigned char c = static_cast<unsigned char>(s[i]);
  size_t n = c < 0x80                   ? 1
             : (c >= 0xC2 && c <= 0xDF) ? 2
             : (c >= 0xE0 && c <= 0xEF) ? 3
             : (c >= 0xF0 && c <= 0xF4) ? 4
                                        : 0;
  if (n == 0 || i + n > s.size()) return 0;
  for (size_t k = 1; k < n; k++)
    if (!isContinuation(static_cast<unsigned char>(s[i + k]))) return 0;
  return n;
}

void appendUtf8(std::string& out, uint32_t cp) {
  if (cp < 0x80)
    out += static_cast<char>(cp);
  else if (cp < 0x800) {
    out += static_cast<char>(0xC0 | (cp >> 6));
    out += static_cast<char>(0x80 | (cp & 0x3F));
  } else if (cp < 0x10000) {
    out += static_cast<char>(0xE0 | (cp >> 12));
    out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
    out += static_cast<char>(0x80 | (cp & 0x3F));
  } else {
    out += static_cast<char>(0xF0 | (cp >> 18));
    out += static_cast<char>(0x80 | ((cp >> 12) & 0x3F));
    out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
    out += static_cast<char>(0x80 | (cp & 0x3F));
  }
}
}  // namespace

std::string clipPassage(std::string_view text, size_t maxBytes) {
  if (text.size() <= maxBytes) return std::string(text);
  size_t start = text.size() - maxBytes;
  while (start < text.size() && isContinuation(static_cast<unsigned char>(text[start])))
    start++;  // not inside a character
  // prefer the next word boundary (within 200 bytes) so the passage does not open mid-word
  size_t limit = std::min(text.size(), start + 200);
  for (size_t i = start; i < limit; i++) {
    if (text[i] == ' ' || text[i] == '\n') {
      start = i + 1;
      break;
    }
  }
  return std::string(text.substr(start));
}

void appendJsonString(std::string& out, std::string_view s) {
  out += '"';
  for (size_t i = 0; i < s.size();) {
    unsigned char c = static_cast<unsigned char>(s[i]);
    if (c == '"') {
      out += "\\\"";
      i++;
    } else if (c == '\\') {
      out += "\\\\";
      i++;
    } else if (c == '\n') {
      out += "\\n";
      i++;
    } else if (c == '\r') {
      out += "\\r";
      i++;
    } else if (c == '\t') {
      out += "\\t";
      i++;
    } else if (c < 0x20 || c == 0x7F) {
      char b[8];
      std::snprintf(b, sizeof b, "\\u%04x", c);
      out += b;
      i++;
    } else if (c < 0x80) {
      out += static_cast<char>(c);
      i++;
    } else {
      size_t n = utf8Len(s, i);
      if (n == 0) {
        out += "\xEF\xBF\xBD";
        i++;
      } else {
        out.append(s.substr(i, n));
        i += n;
      }
    }
  }
  out += '"';
}

void base64Encode(const uint8_t* data, size_t len, std::string& out) {
  static const char* t = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
  out.reserve(out.size() + (len + 2) / 3 * 4);
  size_t i = 0;
  for (; i + 2 < len; i += 3) {
    uint32_t v = (data[i] << 16) | (data[i + 1] << 8) | data[i + 2];
    out += t[v >> 18];
    out += t[(v >> 12) & 63];
    out += t[(v >> 6) & 63];
    out += t[v & 63];
  }
  if (i + 1 == len) {
    uint32_t v = data[i] << 16;
    out += t[v >> 18];
    out += t[(v >> 12) & 63];
    out += "==";
  } else if (i + 2 == len) {
    uint32_t v = (data[i] << 16) | (data[i + 1] << 8);
    out += t[v >> 18];
    out += t[(v >> 12) & 63];
    out += t[(v >> 6) & 63];
    out += '=';
  }
}

std::string buildAskJson(const Question& q, const ReadingContext* r) {
  std::string out;
  out.reserve(256 + (r ? r->passage.size() + r->passage.size() / 8 : 0) + q.wav.size() * 4 / 3);
  out += '{';
  bool first = true;
  auto key = [&](const char* k) {
    if (!first) out += ',';
    first = false;
    out += '"';
    out += k;
    out += "\":";
  };
  if (!q.text.empty()) {
    key("text");
    appendJsonString(out, q.text);
  }
  if (!q.wav.empty()) {
    key("audio");
    out += '"';
    base64Encode(q.wav.data(), q.wav.size(), out);
    out += '"';
  }
  if (r) {
    key("reading");
    out += '{';
    out += "\"title\":";
    appendJsonString(out, r->title);
    out += ",\"author\":";
    appendJsonString(out, r->author);
    out += ",\"chapter\":";
    appendJsonString(out, r->chapter);
    if (r->progress >= 0 && r->progress <= 100) {
      out += ",\"progress\":";
      out += std::to_string(r->progress);
    }
    out += ",\"text\":";
    appendJsonString(out, r->passage);
    const char* p = presetId(q.preset != Preset::None ? q.preset : r->preset);
    if (*p) {
      out += ",\"preset\":\"";
      out += p;
      out += '"';
    }
    out += ",\"lang\":\"";
    out += r->spanish ? "es" : "en";
    out += "\"}";
  }
  out += '}';
  return out;
}

namespace {
struct Cursor {
  std::string_view s;
  size_t i = 0;
  void ws() {
    while (i < s.size() && (s[i] == ' ' || s[i] == '\n' || s[i] == '\r' || s[i] == '\t')) i++;
  }
  bool eat(char c) {
    ws();
    if (i < s.size() && s[i] == c) {
      i++;
      return true;
    }
    return false;
  }
};

int hex4(std::string_view s, size_t i) {
  if (i + 4 > s.size()) return -1;
  int v = 0;
  for (size_t k = 0; k < 4; k++) {
    char c = s[i + k];
    v <<= 4;
    if (c >= '0' && c <= '9')
      v |= c - '0';
    else if (c >= 'a' && c <= 'f')
      v |= c - 'a' + 10;
    else if (c >= 'A' && c <= 'F')
      v |= c - 'A' + 10;
    else
      return -1;
  }
  return v;
}

bool readString(Cursor& c, std::string* out) {
  if (!c.eat('"')) return false;
  while (c.i < c.s.size()) {
    char ch = c.s[c.i++];
    if (ch == '"') return true;
    if (ch != '\\') {
      if (out) *out += ch;
      continue;
    }
    if (c.i >= c.s.size()) return false;
    char e = c.s[c.i++];
    switch (e) {
      case 'n':
        if (out) *out += '\n';
        break;
      case 't':
        if (out) *out += '\t';
        break;
      case 'r':
        if (out) *out += '\r';
        break;
      case 'b':
      case 'f':
        if (out) *out += ' ';
        break;
      case 'u': {
        int v = hex4(c.s, c.i);
        if (v < 0) return false;
        c.i += 4;
        uint32_t cp = static_cast<uint32_t>(v);
        if (cp >= 0xD800 && cp <= 0xDBFF && c.i + 6 <= c.s.size() && c.s[c.i] == '\\' && c.s[c.i + 1] == 'u') {
          int lo = hex4(c.s, c.i + 2);
          if (lo >= 0xDC00 && lo <= 0xDFFF) {
            cp = 0x10000 + ((cp - 0xD800) << 10) + (static_cast<uint32_t>(lo) - 0xDC00);
            c.i += 6;
          }
        }
        if (out) appendUtf8(*out, cp);
        break;
      }
      default:
        if (out) *out += e;
        break;  // \" \\ \/
    }
  }
  return false;
}

// Skips any JSON value (strings, numbers, literals, nested objects and arrays).
bool skipValue(Cursor& c) {
  c.ws();
  if (c.i >= c.s.size()) return false;
  char ch = c.s[c.i];
  if (ch == '"') return readString(c, nullptr);
  if (ch == '{' || ch == '[') {
    int depth = 0;
    while (c.i < c.s.size()) {
      char x = c.s[c.i];
      if (x == '"') {
        if (!readString(c, nullptr)) return false;
        continue;
      }
      c.i++;
      if (x == '{' || x == '[')
        depth++;
      else if (x == '}' || x == ']') {
        if (--depth == 0) return true;
      }
    }
    return false;
  }
  while (c.i < c.s.size() && c.s[c.i] != ',' && c.s[c.i] != '}' && c.s[c.i] != ']') c.i++;
  return true;
}
}  // namespace

Answer parseAnswer(std::string_view json, int httpStatus) {
  Answer a;
  a.status = httpStatus;
  Cursor c{json};
  std::string text, error;
  bool hasText = false, hasError = false;
  if (!c.eat('{')) {
    a.text = "The brain sent something I could not read.";
    return a;
  }
  while (!c.eat('}')) {
    std::string key;
    if (!readString(c, &key) || !c.eat(':')) {
      a.text = "The brain sent something I could not read.";
      return a;
    }
    if ((key == "text" || key == "error")) {
      c.ws();
      std::string v;
      if (c.i < c.s.size() && c.s[c.i] == '"') {
        if (!readString(c, &v)) {
          a.text = "The brain sent something I could not read.";
          return a;
        }
        if (key == "text") {
          text = v;
          hasText = true;
        } else {
          error = v;
          hasError = true;
        }
      } else if (!skipValue(c)) {
        a.text = "The brain sent something I could not read.";
        return a;
      }
    } else if (!skipValue(c)) {
      a.text = "The brain sent something I could not read.";
      return a;
    }
    c.eat(',');
  }
  if (hasText && !text.empty() && !hasError && (httpStatus == 0 || (httpStatus >= 200 && httpStatus < 300))) {
    a.ok = true;
    a.text = text;
    return a;
  }
  a.text = hasError && !error.empty() ? error : "Mini could not answer. Try again in a minute.";
  return a;
}

std::vector<std::string> wrapLines(std::string_view text, int maxWidth,
                                   const std::function<int(const std::string&)>& measure) {
  std::vector<std::string> lines;
  std::string line;
  auto flush = [&] {
    lines.push_back(line);
    line.clear();
  };
  size_t i = 0;
  while (i <= text.size()) {
    if (i == text.size() || text[i] == '\n') {  // end of a paragraph
      if (!line.empty() || i < text.size()) flush();
      i++;
      continue;
    }
    size_t j = i;
    while (j < text.size() && text[j] != ' ' && text[j] != '\n') j++;
    std::string word(text.substr(i, j - i));
    i = j;
    while (i < text.size() && text[i] == ' ') i++;
    if (word.empty()) continue;
    std::string trial = line.empty() ? word : line + " " + word;
    if (line.empty() || measure(trial) <= maxWidth) {
      line = trial;
      continue;
    }
    flush();
    line = word;
  }
  if (!line.empty()) flush();
  while (!lines.empty() && lines.back().empty()) lines.pop_back();
  return lines;
}

std::vector<std::vector<std::string>> paginate(const std::vector<std::string>& lines, size_t perPage) {
  std::vector<std::vector<std::string>> pages;
  if (perPage == 0) return pages;
  for (size_t i = 0; i < lines.size(); i += perPage)
    pages.emplace_back(lines.begin() + static_cast<std::ptrdiff_t>(i),
                       lines.begin() + static_cast<std::ptrdiff_t>(std::min(lines.size(), i + perPage)));
  return pages;
}

std::array<uint8_t, 44> wavHeader(const uint32_t rate, const uint32_t dataBytes) {
  std::array<uint8_t, 44> h{};
  const auto tag = [&](const size_t at, const char* text) {
    for (size_t i = 0; i < 4; ++i) h[at + i] = static_cast<uint8_t>(text[i]);
  };
  const auto number = [&](const size_t at, const uint32_t v, const size_t bytes) {
    for (size_t i = 0; i < bytes; ++i) h[at + i] = static_cast<uint8_t>(v >> (8 * i));
  };
  tag(0, "RIFF");
  number(4, 36 + dataBytes, 4);
  tag(8, "WAVE");
  tag(12, "fmt ");
  number(16, 16, 4);
  number(20, 1, 2);  // PCM
  number(22, 1, 2);  // mono
  number(24, rate, 4);
  number(28, rate * 2, 4);
  number(32, 2, 2);
  number(34, 16, 2);
  tag(36, "data");
  number(40, dataBytes, 4);
  return h;
}

void SpeechResampler::feed(const uint8_t* data, const size_t len, std::vector<int16_t>& out) {
  out.reserve(out.size() + len / 2 + 1);
  for (size_t i = 0; i < len; ++i) {
    if (!half_) {
      low_ = data[i];
      half_ = true;
      continue;
    }
    half_ = false;
    const int raw = static_cast<int16_t>(static_cast<uint16_t>(low_ | (data[i] << 8)));
    if (inRate_ == kVoiceRate) {
      out.push_back(static_cast<int16_t>(raw));
      continue;
    }
    if (!primed_) {
      primed_ = true;
      z1_ = z2_ = previous_ = raw;
    }
    const int current = (raw + 2 * z1_ + z2_) / 4;
    z2_ = z1_;
    z1_ = raw;
    // Output samples that fall between the previous and the current input sample.
    while (phase_ < kVoiceRate) {
      const int64_t step = static_cast<int64_t>(current - previous_) * phase_ / static_cast<int64_t>(kVoiceRate);
      out.push_back(static_cast<int16_t>(previous_ + step));
      phase_ += inRate_;
    }
    phase_ -= kVoiceRate;
    previous_ = current;
  }
}

std::vector<std::string> speechChunks(const std::string_view text, const size_t maxBytes) {
  std::string clean;
  clean.reserve(text.size());
  for (const char c : text) {
    if (c == ' ' || c == '\n' || c == '\t' || c == '\r') {
      if (!clean.empty() && clean.back() != ' ') clean += ' ';
    } else if (static_cast<unsigned char>(c) > ' ') {
      clean += c;
    }
  }
  while (!clean.empty() && clean.back() == ' ') clean.pop_back();

  std::vector<std::string> chunks;
  size_t start = 0;
  while (maxBytes > 0 && start < clean.size()) {
    size_t end = clean.size();
    if (end - start > maxBytes) {
      const size_t limit = start + maxBytes;  // clean[limit] may be the space after the piece
      size_t sentence = 0, word = 0;
      for (size_t i = start + 1; i <= limit; ++i) {
        if (clean[i] != ' ') continue;
        word = i;
        const char before = clean[i - 1];
        if (before == '.' || before == '!' || before == '?' || before == ':' || before == ';') sentence = i;
      }
      if (sentence > start) {
        end = sentence;
      } else if (word > start) {
        end = word;
      } else {
        end = limit;
        while (end > start + 1 && (static_cast<unsigned char>(clean[end]) & 0xC0) == 0x80) --end;
      }
    }
    chunks.push_back(clean.substr(start, end - start));
    start = end;
    while (start < clean.size() && clean[start] == ' ') ++start;
  }
  return chunks;
}

}  // namespace minimux
