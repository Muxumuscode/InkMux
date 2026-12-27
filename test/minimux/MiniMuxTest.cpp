#include <gtest/gtest.h>

#include <algorithm>
#include <string>
#include <vector>

#include "MiniMux.h"

using namespace minimux;

namespace {
int fakeWidth(const std::string& s) { return static_cast<int>(s.size()) * 10; }  // 10 px per byte
}  // namespace

TEST(MiniMuxClip, ShortTextIsKeptWhole) { EXPECT_EQ(clipPassage("hello world", 100), "hello world"); }

TEST(MiniMuxClip, KeepsTheEndNotTheStart) {
  std::string text = std::string(500, 'a') + " THE END";
  std::string out = clipPassage(text, 100);
  EXPECT_LE(out.size(), 100u);
  EXPECT_EQ(out.substr(out.size() - 7), "THE END");
}

TEST(MiniMuxClip, OpensAtAWordBoundary) {
  std::string out = clipPassage("0123456789 alpha beta gamma delta", 24);
  EXPECT_EQ(out.find("alpha") == 0 || out.find("beta") == 0 || out.find("gamma") == 0 || out.find("delta") == 0, true)
      << out;
}

TEST(MiniMuxClip, NeverStartsInsideAUtf8Character) {
  std::string text(50, 'x');
  text += "\xC3\xA9\xC3\xA9\xC3\xA9\xC3\xA9";  // eight bytes of "e acute"
  for (size_t n = 1; n <= text.size(); n++) {
    std::string out = clipPassage(text, n);
    ASSERT_FALSE(!out.empty() && (static_cast<unsigned char>(out[0]) & 0xC0) == 0x80) << "n=" << n;
    EXPECT_LE(out.size(), n);
  }
}

TEST(MiniMuxJson, EscapesSpecialsAndKeepsUtf8) {
  std::string out;
  appendJsonString(out, std::string("a\"b\\c\nd\t\x01 \xC3\xA1\xE2\x82\xAC"));
  EXPECT_EQ(out, "\"a\\\"b\\\\c\\nd\\t\\u0001 \xC3\xA1\xE2\x82\xAC\"");
}

TEST(MiniMuxJson, InvalidUtf8BecomesReplacement) {
  std::string out;
  appendJsonString(out, std::string("ok\xFF\xC3", 4));
  EXPECT_EQ(out, "\"ok\xEF\xBF\xBD\xEF\xBF\xBD\"");
}

TEST(MiniMuxBase64, KnownVectors) {
  auto enc = [](const std::string& s) {
    std::string o;
    base64Encode(reinterpret_cast<const uint8_t*>(s.data()), s.size(), o);
    return o;
  };
  EXPECT_EQ(enc(""), "");
  EXPECT_EQ(enc("f"), "Zg==");
  EXPECT_EQ(enc("fo"), "Zm8=");
  EXPECT_EQ(enc("foo"), "Zm9v");
  EXPECT_EQ(enc("foobar"), "Zm9vYmFy");
}

TEST(MiniMuxRequest, TypedQuestionWithReading) {
  ReadingContext r;
  r.title = "Dune";
  r.author = "Frank Herbert";
  r.chapter = "Chapter 3";
  r.progress = 42;
  r.passage = "Paul looked at \"the sand\".";
  Question q;
  q.text = "who is Chani?";
  std::string j = buildAskJson(q, &r);
  EXPECT_EQ(j,
            "{\"text\":\"who is Chani?\",\"reading\":{\"title\":\"Dune\",\"author\":\"Frank "
            "Herbert\",\"chapter\":\"Chapter 3\","
            "\"progress\":42,\"text\":\"Paul looked at \\\"the sand\\\".\",\"lang\":\"en\"}}");
}

TEST(MiniMuxRequest, PresetNeedsNoTypedText) {
  ReadingContext r;
  r.title = "T";
  r.passage = "p";
  r.spanish = true;
  Question q;
  q.preset = Preset::GoingOn;
  std::string j = buildAskJson(q, &r);
  EXPECT_EQ(j.find("\"text\":\"\""), std::string::npos);
  EXPECT_NE(j.find("\"preset\":\"going_on\""), std::string::npos);
  EXPECT_NE(j.find("\"lang\":\"es\""), std::string::npos);
  EXPECT_EQ(j.find("\"progress\""), std::string::npos);  // unknown progress is left out
  EXPECT_EQ(j.rfind("{\"reading\":", 0), 0u);
}

TEST(MiniMuxRequest, SpokenQuestionCarriesBase64Audio) {
  ReadingContext r;
  r.title = "T";
  r.passage = "p";
  Question q;
  q.wav = {'f', 'o', 'o'};
  std::string j = buildAskJson(q, &r);
  EXPECT_NE(j.find("\"audio\":\"Zm9v\""), std::string::npos);
}

TEST(MiniMuxRequest, PlainQuestionHasNoReading) {
  Question q;
  q.text = "hi";
  EXPECT_EQ(buildAskJson(q, nullptr), "{\"text\":\"hi\"}");
}

TEST(MiniMuxAnswer, ReadsTextAndSkipsOtherKeys) {
  Answer a = parseAnswer(
      "{\"text\":\"Line one.\\nSay \\\"hi\\\" \\u00e1 "
      "\\ud83d\\ude00\",\"heard\":{\"x\":[1,2,{\"text\":\"no\"}]},\"cost\":0.001}",
      200);
  ASSERT_TRUE(a.ok);
  EXPECT_EQ(a.text, "Line one.\nSay \"hi\" \xC3\xA1 \xF0\x9F\x98\x80");
}

TEST(MiniMuxAnswer, ErrorAndBadStatus) {
  Answer e = parseAnswer("{\"error\":\"I have used up today's questions.\"}", 429);
  EXPECT_FALSE(e.ok);
  EXPECT_EQ(e.text, "I have used up today's questions.");
  Answer s = parseAnswer("{\"text\":\"ok\"}", 502);  // a text with a bad status is not an answer
  EXPECT_FALSE(s.ok);
}

TEST(MiniMuxAnswer, GarbageIsHandled) {
  for (const char* bad : {"", "not json", "{\"text\":", "{\"text\":\"unterminated", "[1,2]", "{\"a\":{\"b\":"}) {
    Answer a = parseAnswer(bad, 200);
    EXPECT_FALSE(a.ok) << bad;
    EXPECT_FALSE(a.text.empty()) << bad;
  }
}

TEST(MiniMuxPaging, WrapsWordsAndKeepsParagraphs) {
  auto lines = wrapLines("one two three\nfour five", 80, fakeWidth);  // 8 bytes per line
  ASSERT_EQ(lines.size(), 4u);
  EXPECT_EQ(lines[0], "one two");
  EXPECT_EQ(lines[1], "three");
  EXPECT_EQ(lines[2], "four");
  EXPECT_EQ(lines[3], "five");
}

TEST(MiniMuxPaging, ALongWordGetsItsOwnLine) {
  auto lines = wrapLines("a supercalifragilistic b", 50, fakeWidth);
  ASSERT_EQ(lines.size(), 3u);
  EXPECT_EQ(lines[1], "supercalifragilistic");
}

TEST(MiniMuxPaging, PaginateSplitsEvenly) {
  std::vector<std::string> lines{"a", "b", "c", "d", "e"};
  auto pages = paginate(lines, 2);
  ASSERT_EQ(pages.size(), 3u);
  EXPECT_EQ(pages[2].size(), 1u);
  EXPECT_TRUE(paginate(lines, 0).empty());
  EXPECT_TRUE(paginate({}, 3).empty());
}

TEST(MiniMuxSource, EmptyQuestionIsEmpty) {
  Question q;
  EXPECT_TRUE(q.empty());
  q.preset = Preset::Explain;
  EXPECT_FALSE(q.empty());
}

TEST(MiniMuxVoice, WavHeaderDescribesTheSound) {
  const auto h = wavHeader(16000, 32000);
  EXPECT_EQ(std::string(h.begin(), h.begin() + 4), "RIFF");
  EXPECT_EQ(std::string(h.begin() + 8, h.begin() + 16), "WAVEfmt ");
  EXPECT_EQ(h[22], 1);
  EXPECT_EQ(h[24] | (h[25] << 8), 16000);
  EXPECT_EQ(h[34], 16);
  EXPECT_EQ(std::string(h.begin() + 36, h.begin() + 40), "data");
  EXPECT_EQ(h[40] | (h[41] << 8) | (h[42] << 16), 32000);
}

namespace {
std::vector<uint8_t> pcm(const std::vector<int16_t>& samples) {
  std::vector<uint8_t> out;
  for (const int16_t s : samples) {
    out.push_back(static_cast<uint8_t>(s & 0xFF));
    out.push_back(static_cast<uint8_t>((s >> 8) & 0xFF));
  }
  return out;
}
}  // namespace

TEST(MiniMuxVoice, ResamplesTwentyFourToSixteen) {
  const auto in = pcm(std::vector<int16_t>(24000, 1000));
  std::vector<int16_t> out;
  SpeechResampler r(24000);
  r.feed(in.data(), in.size(), out);
  EXPECT_NEAR(static_cast<double>(out.size()), 16000.0, 1.0);
  for (const int16_t s : out) ASSERT_EQ(s, 1000);
}

TEST(MiniMuxVoice, PiecesOfAnySizeGiveTheSameSound) {
  std::vector<int16_t> samples;
  for (int i = 0; i < 3000; ++i) samples.push_back(static_cast<int16_t>((i * 7919) % 60000 - 30000));
  const auto in = pcm(samples);
  std::vector<int16_t> whole, pieces;
  SpeechResampler a(24000), b(24000);
  a.feed(in.data(), in.size(), whole);
  for (size_t at = 0, n = 1; at < in.size(); at += n, n = n % 7 + 1)
    b.feed(in.data() + at, std::min(n, in.size() - at), pieces);
  EXPECT_EQ(whole, pieces);
}

TEST(MiniMuxVoice, SameRatePassesThrough) {
  const std::vector<int16_t> samples{1, -2, 32767, -32768};
  const auto in = pcm(samples);
  std::vector<int16_t> out;
  SpeechResampler r(16000);
  r.feed(in.data(), in.size(), out);
  EXPECT_EQ(out, samples);
}

TEST(MiniMuxVoice, ChunksEndAtSentencesAndKeepEveryWord) {
  const std::string text = "One two three. Four five six!\n\nSeven  eight nine? Ten eleven twelve thirteen fourteen.";
  const auto chunks = speechChunks(text, 32);
  ASSERT_GE(chunks.size(), 3u);
  EXPECT_EQ(chunks[0], "One two three. Four five six!");
  std::string joined;
  for (const auto& c : chunks) {
    EXPECT_LE(c.size(), 32u);
    if (!joined.empty()) joined += ' ';
    joined += c;
  }
  EXPECT_EQ(joined, "One two three. Four five six! Seven eight nine? Ten eleven twelve thirteen fourteen.");
}

TEST(MiniMuxVoice, ChunksNeverCutAUtf8Character) {
  std::string text;
  for (int i = 0; i < 40; ++i) text += "\xC3\xA9";
  std::string joined;
  for (const auto& c : speechChunks(text, 7)) {
    ASSERT_NE(static_cast<unsigned char>(c[0]) & 0xC0, 0x80);
    joined += c;
  }
  EXPECT_EQ(joined, text);
  EXPECT_TRUE(speechChunks(" \n ", 10).empty());
}
