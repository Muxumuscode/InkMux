#include <gtest/gtest.h>

#include <cmath>
#include <initializer_list>
#include <string>
#include <vector>

#include "tts/Resampler.h"
#include "tts/SpeechText.h"

namespace {

using tts::SpeechChunker;
using tts::SpeechTextBuilder;
using tts::UNKNOWN_SOURCE_OFFSET;

std::vector<std::string> pieces(SpeechChunker& chunker, const bool flush) {
  std::vector<std::string> out;
  std::string piece;
  while (chunker.next(piece, flush)) out.push_back(piece);
  return out;
}

TEST(SpeechTextBuilder, JoinsBySourceGaps) {
  SpeechTextBuilder builder;
  builder.addWord("Hello", 0, 5, false, false);
  builder.addWord("world.", 6, 12, false, false);
  builder.addWord("\"Hi\"", 12, 16, false, false);  // no gap: no space
  EXPECT_EQ(builder.take(), "Hello world.\"Hi\"");
}

TEST(SpeechTextBuilder, DropsDiscretionaryHyphenAndJoinsWord) {
  SpeechTextBuilder builder;
  builder.addWord("won-", 0, 3, false, true);
  builder.addWord("derful", 3, 9, false, false);
  EXPECT_EQ(builder.take(), "wonderful");
}

TEST(SpeechTextBuilder, KeepsLiteralHyphen) {
  SpeechTextBuilder builder;
  builder.addWord("well-", 0, 5, false, false);
  builder.addWord("known", 5, 10, false, false);
  EXPECT_EQ(builder.take(), "well-known");
}

TEST(SpeechTextBuilder, UnknownOffsetsUseSpacesExceptAfterHyphenation) {
  SpeechTextBuilder builder;
  builder.addWord("A", UNKNOWN_SOURCE_OFFSET, UNKNOWN_SOURCE_OFFSET, false, false);
  builder.addWord("won-", UNKNOWN_SOURCE_OFFSET, UNKNOWN_SOURCE_OFFSET, false, true);
  builder.addWord("der", UNKNOWN_SOURCE_OFFSET, UNKNOWN_SOURCE_OFFSET, false, false);
  EXPECT_EQ(builder.take(), "A wonder");
}

TEST(SpeechTextBuilder, ParagraphStartIsNewlineAndIndentIsDropped) {
  SpeechTextBuilder builder;
  builder.addWord("End.", 0, 4, false, false);
  builder.addWord("\xE2\x80\x83Next", 10, 14, true, false);
  EXPECT_EQ(builder.take(), "End.\nNext");
}

TEST(SpeechTextBuilder, JoinStateCarriesAcrossTake) {
  SpeechTextBuilder builder;
  builder.addWord("Hello", 0, 5, false, false);
  builder.addWord("won-", 6, 9, false, true);
  EXPECT_EQ(builder.take(), "Hello won");
  builder.addWord("derful", 9, 15, false, false);  // next page
  builder.addWord("day", 16, 19, false, false);
  EXPECT_EQ(builder.take(), "derful day");
}

TEST(SpeechTextBuilder, PlacesEachWordInAllTheTextBuilt) {
  SpeechTextBuilder builder;
  std::string all;
  EXPECT_EQ(builder.addWord("Hello", 0, 5, false, false), 0u);
  EXPECT_EQ(builder.addWord("won-", 6, 9, false, true), 6u);
  EXPECT_EQ(builder.addWord("\xC2\xA0", 9, 10, false, false), SpeechTextBuilder::NO_TEXT);
  all += builder.take();
  EXPECT_EQ(builder.length(), 9u);
  // Next page: the broken word goes on with no separator, a paragraph adds one byte.
  EXPECT_EQ(builder.addWord("derful", 9, 15, false, false), 9u);
  EXPECT_EQ(builder.addWord("Day.", 20, 24, true, false), 16u);
  all += builder.take();
  EXPECT_EQ(all, "Hello wonderful\nDay.");
  EXPECT_EQ(all.substr(16, 4), "Day.");
  EXPECT_EQ(builder.length(), all.size());
}

TEST(SpeechTextBuilder, PlacerGivesTheSamePlacesAndKeepsNoText) {
  SpeechTextBuilder builder;
  builder.addWord("One", 0, 3, false, false);
  builder.addWord("hy-", 4, 6, false, true);
  builder.take();
  SpeechTextBuilder placer = builder.placer();
  const uint32_t a = builder.addWord("phen", 6, 10, false, false);
  const uint32_t b = builder.addWord("two", 11, 14, false, false);
  EXPECT_EQ(placer.addWord("phen", 6, 10, false, false), a);
  EXPECT_EQ(placer.addWord("two", 11, 14, false, false), b);
  EXPECT_EQ(placer.length(), builder.length());
  EXPECT_TRUE(placer.take().empty());
  EXPECT_EQ(builder.take(), "phen two");
}

TEST(SpeechTextBuilder, NewSectionJoinsNothingAndKeepsCounting) {
  SpeechTextBuilder builder;
  builder.addWord("End.", 10, 14, false, false);
  EXPECT_EQ(builder.take(), "End.");
  builder.startSection();
  EXPECT_EQ(builder.addWord("Next", 0, 4, true, false), 4u);
  EXPECT_EQ(builder.take(), "Next");
  EXPECT_EQ(builder.length(), 8u);
}

namespace {
// A paragraph that starts with a drop cap: the letter, then the words.
std::string withInitial(const char* letter, std::initializer_list<const char*> words) {
  SpeechTextBuilder builder;
  builder.addInitial(letter);
  uint32_t at = 100;
  bool first = true;
  for (const char* word : words) {
    const auto length = static_cast<uint32_t>(std::string_view(word).size());
    builder.addWord(word, at, at + length, first, false);
    at += length + 1;
    first = false;
  }
  return builder.take();
}
}  // namespace

TEST(SpeechTextBuilder, InitialLetterJoinsTheRestOfItsWord) {
  EXPECT_EQ(withInitial("F", {"or", "thousands"}), "For thousands");
  EXPECT_EQ(withInitial("I", {"t", "was"}), "It was");
  EXPECT_EQ(withInitial("A", {"fter", "that"}), "After that");
  EXPECT_EQ(withInitial("A", {"unt", "Polly"}), "Aunt Polly");
  EXPECT_EQ(withInitial("I", {"nto", "the"}), "Into the");
  EXPECT_EQ(withInitial("I", {"\xE2\x80\x99m", "here"}), "I\xE2\x80\x99m here");
  EXPECT_EQ(withInitial("\xE2\x80\x9CI", {"s", "it?"}), "\xE2\x80\x9CIs it?");
  EXPECT_EQ(withInitial("A", {"LL", "THE"}), "ALL THE");
  // Rests that look like words of their own.
  EXPECT_EQ(withInitial("A", {"re", "you"}), "Are you");
  EXPECT_EQ(withInitial("A", {"RE", "YOU"}), "ARE YOU");
  EXPECT_EQ(withInitial("A", {"ny", "man"}), "Any man");
  EXPECT_EQ(withInitial("A", {"nother", "day"}), "Another day");
  EXPECT_EQ(withInitial("A", {"lice", "was"}), "Alice was");
  EXPECT_EQ(withInitial("I", {"ce", "covered"}), "Ice covered");
  EXPECT_EQ(withInitial("I", {"magine,", "then"}), "Imagine, then");
}

TEST(SpeechTextBuilder, InitialLetterThatIsAWordStaysApart) {
  EXPECT_EQ(withInitial("I", {"was", "there"}), "I was there");
  EXPECT_EQ(withInitial("I", {"am"}), "I am");
  EXPECT_EQ(withInitial("A", {"man", "came"}), "A man came");
  EXPECT_EQ(withInitial("A", {"young", "man"}), "A young man");
  EXPECT_EQ(withInitial("A", {"Christmas", "Carol"}), "A Christmas Carol");
}

TEST(SpeechTextBuilder, InitialLetterStartsAParagraphAndIsCounted) {
  SpeechTextBuilder builder;
  builder.addWord("End.", 10, 14, false, false);
  SpeechTextBuilder placer = builder.placer();
  builder.addInitial("T");
  const uint32_t at = builder.addWord("he", 20, 22, true, false);
  EXPECT_EQ(builder.take(), "End.\nThe");
  EXPECT_EQ(at, 6u);
  placer.addInitial("T");
  EXPECT_EQ(placer.addWord("he", 20, 22, true, false), 6u);
  EXPECT_EQ(placer.length(), builder.length());
}

TEST(SpeechChunker, ReportsWhereEachPieceSitsInTheAppendedText) {
  SpeechChunker chunker(160);
  const std::string first = "  One. Two";
  const std::string second = " three!\n\nFour";
  const std::string all = first + second;
  std::string piece;
  chunker.append(first);
  ASSERT_TRUE(chunker.next(piece, false));
  EXPECT_EQ(all.substr(chunker.pieceStart(), chunker.pieceEnd() - chunker.pieceStart()), "One.");
  EXPECT_FALSE(chunker.next(piece, false));  // "Two" waits for more text
  chunker.append(second);
  ASSERT_TRUE(chunker.next(piece, false));
  EXPECT_EQ(piece, "Two three!");
  EXPECT_EQ(all.substr(chunker.pieceStart(), chunker.pieceEnd() - chunker.pieceStart()), piece);
  ASSERT_TRUE(chunker.next(piece, true));
  EXPECT_EQ(piece, "Four");
  EXPECT_EQ(all.substr(chunker.pieceStart(), chunker.pieceEnd() - chunker.pieceStart()), piece);
  EXPECT_EQ(chunker.pieceEnd(), all.size());
}

TEST(SpeechChunker, PiecePlacesHoldWhenALongSentenceIsCut) {
  SpeechChunker chunker(24);
  const std::string all = "alpha beta gamma, delta epsilon zeta eta theta.";
  chunker.append(all);
  std::string piece;
  std::string joined;
  while (chunker.next(piece, true)) {
    EXPECT_EQ(all.substr(chunker.pieceStart(), chunker.pieceEnd() - chunker.pieceStart()), piece);
    joined += piece;
  }
  EXPECT_EQ(chunker.pieceEnd(), all.size());
  EXPECT_FALSE(joined.empty());
}

TEST(SpeechChunker, SplitsSentencesIncludingOneEndingTheText) {
  SpeechChunker chunker(160);
  chunker.append("One. Two!  Three?");
  EXPECT_EQ(pieces(chunker, false), (std::vector<std::string>{"One.", "Two!", "Three?"}));
}

TEST(SpeechChunker, KeepsUnfinishedSentenceUntilFlush) {
  SpeechChunker chunker(160);
  chunker.append("One. Two three");
  EXPECT_EQ(pieces(chunker, false), (std::vector<std::string>{"One."}));
  EXPECT_EQ(pieces(chunker, true), (std::vector<std::string>{"Two three"}));
}

TEST(SpeechChunker, CarriesSentenceAcrossPages) {
  SpeechChunker chunker(160);
  chunker.append("He said hel");
  EXPECT_TRUE(pieces(chunker, false).empty());
  chunker.append("lo there. Next");
  EXPECT_EQ(pieces(chunker, false), (std::vector<std::string>{"He said hello there."}));
}

TEST(SpeechChunker, FullStopBeforeLowerCaseOrDigitDoesNotEnd) {
  SpeechChunker chunker(160);
  chunker.append("Use e.g. this one. Pi is 3.14 today. Yes");
  EXPECT_EQ(pieces(chunker, false), (std::vector<std::string>{"Use e.g. this one.", "Pi is 3.14 today."}));
}

TEST(SpeechChunker, ClosingQuotesStayWithTheirSentence) {
  SpeechChunker chunker(160);
  chunker.append(
      "\"Stop!\" she said. \xE2\x80\x9C"
      "Fine.\xE2\x80\x9D Then");
  EXPECT_EQ(pieces(chunker, false), (std::vector<std::string>{"\"Stop!\" she said.",
                                                              "\xE2\x80\x9C"
                                                              "Fine.\xE2\x80\x9D"}));
}

TEST(SpeechChunker, ParagraphBreakEndsAPiece) {
  SpeechChunker chunker(160);
  chunker.append("Chapter One\nIt was");
  EXPECT_EQ(pieces(chunker, false), (std::vector<std::string>{"Chapter One"}));
  EXPECT_EQ(pieces(chunker, true), (std::vector<std::string>{"It was"}));
}

TEST(SpeechChunker, LongSentenceBreaksAtClauseThenSpace) {
  SpeechChunker chunker(20);
  chunker.append("alpha beta, gamma delta epsilon zeta.");
  const auto out = pieces(chunker, true);
  ASSERT_GE(out.size(), 2u);
  EXPECT_EQ(out[0], "alpha beta,");
  for (const auto& piece : out) EXPECT_LE(piece.size(), 20u);
}

TEST(SpeechChunker, OverlongWordIsCutAtCharacterStart) {
  SpeechChunker chunker(5);
  chunker.append("ab\xC3\xA9\xC3\xA9\xC3\xA9");  // "abééé": 8 bytes, no breaks
  const auto out = pieces(chunker, true);
  ASSERT_EQ(out.size(), 2u);
  EXPECT_EQ(out[0], "ab\xC3\xA9");  // 4 bytes: the 5th would split é
  EXPECT_EQ(out[1], "\xC3\xA9\xC3\xA9");
}

std::vector<int16_t> resample(const std::vector<float>& in) {
  tts::Resampler24To16 resampler;
  std::vector<int16_t> out(tts::Resampler24To16::maxOutput(in.size()));
  out.resize(resampler.process(in.data(), in.size(), out.data()));
  return out;
}

double rms(const std::vector<int16_t>& samples, const size_t skip) {
  double sum = 0;
  for (size_t i = skip; i < samples.size(); ++i) sum += static_cast<double>(samples[i]) * samples[i];
  return std::sqrt(sum / static_cast<double>(samples.size() - skip));
}

std::vector<float> sine(const double hz, const size_t count) {
  std::vector<float> out(count);
  for (size_t i = 0; i < count; ++i) out[i] = static_cast<float>(0.5 * std::sin(2 * M_PI * hz * i / 24000.0));
  return out;
}

TEST(Resampler24To16, MakesTwoOutputsPerThreeInputs) {
  EXPECT_EQ(resample(std::vector<float>(300, 0.0f)).size(), 200u);
  EXPECT_EQ(resample(std::vector<float>(299, 0.0f)).size(), 198u);
}

TEST(Resampler24To16, KeepsDcLevel) {
  const auto out = resample(std::vector<float>(3000, 0.5f));
  EXPECT_NEAR(out.back(), 16384, 40);
}

TEST(Resampler24To16, PassesSpeechBandAndRejectsAliases) {
  const double inputRms = 0.5 / std::sqrt(2.0) * 32767;
  EXPECT_NEAR(rms(resample(sine(1000, 24000)), 100), inputRms, inputRms * 0.02);
  // 10 kHz would fold to 6 kHz at 16 kHz; it must be filtered out.
  EXPECT_LT(rms(resample(sine(10000, 24000)), 100), inputRms * 0.01);
}

}  // namespace
