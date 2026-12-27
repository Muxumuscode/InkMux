// Host tests for lib/XRay: word matching, the sidecar index, the card a reader gets at
// a given position, and the word count that places the reader in the book.

#include <gtest/gtest.h>

#include <cstring>
#include <string>
#include <vector>

#include "XRayIndex.h"
#include "XRayText.h"
#include "XRayWordCounter.h"

namespace {

class MemorySource final : public xray::Source {
 public:
  explicit MemorySource(const std::string& bytes) : bytes(bytes) {}
  int read(uint8_t* buffer, size_t length) override {
    const size_t count = std::min(length, bytes.size() - position);
    memcpy(buffer, bytes.data() + position, count);
    position += count;
    return static_cast<int>(count);
  }
  bool seek(uint32_t target) override {
    if (target > bytes.size()) return false;
    position = target;
    return true;
  }

 private:
  const std::string& bytes;
  size_t position = 0;
};

class MemorySink final : public xray::Sink {
 public:
  bool write(const uint8_t* data, size_t length) override {
    bytes.append(reinterpret_cast<const char*>(data), length);
    return true;
  }
  std::string bytes;
};

const xray::SidecarStamp STAMP{1000, 2000};
const xray::CardLabels LABELS{"Relationships", "Last seen:", nullptr};

const char* const BOOK = R"({
  "format": "kobalt-xray/1",
  "book": { "title": "Test", "characters": "not the list" },
  "characters": [
    {
      "id": "turner", "name": "Turner",
      "aliases": ["the mercenary", { "text": "Mitchell's extractor", "at": 40 }],
      "summary": [
        { "at": 2, "text": "A mercenary <on> leave & tired." },
        { "at": 30, "text": "Hired by Conroy." },
        { "at": 30, "text": "Hired by Conroy to extract Mitchell." }
      ],
      "relationships": [
        { "at": 30, "with": "conroy", "text": "Hires him" },
        { "at": 10, "with": "allison", "text": "Lover in Mexico" },
        { "at": 60, "with": "conroy", "text": "Betrayed him" },
        { "at": 35, "with": "nobody", "text": "Points at no entry" }
      ],
      "appearances": [ { "at": 5, "where": "Ch. 1" }, { "at": 33, "where": "Ch. 4" } ]
    },
    {
      "id": "conroy", "name": "Conroy",
      "summary": [ { "text": "No position.", "at": "soon" }, { "text": "Turner's fixer.", "at": 28 } ]
    },
    {
      "id": "allison", "name": "Allison",
      "summary": [ { "at": 50, "text": "Met on the beach." } ]
    },
    {
      "id": "yen", "name": "New Yen", "aliases": ["New Yen", "The Finn"],
      "summary": [ { "at": 0, "text": "The currency." } ]
    },
    { "id": "turner", "name": "Impostor", "summary": [ { "at": 0, "text": "A repeated id." } ] },
    { "id": "ghost", "name": "Ghost", "summary": [] },
    { "id": 7, "name": "Numbered", "summary": [ { "at": 0, "text": "Not an entry." } ] },
    {
      "id": "rudy", "name": "Rudy Turner",
      "summary": [ { "at": 45, "text": "The brother." } ]
    }
  ]
})";

std::string indexOf(const std::string& sidecar) {
  MemorySource source(sidecar);
  MemorySink sink;
  EXPECT_EQ(xray::buildIndex(source, sink, STAMP), xray::Status::Ok);
  return sink.bytes;
}

struct Answer {
  xray::Status status;
  xray::Card card;
};

Answer ask(const std::string& sidecar, const std::string& index, const std::string& word, float position) {
  MemorySource sidecarSource(sidecar);
  MemorySource indexSource(index);
  Answer answer;
  answer.status = xray::buildCard(sidecarSource, indexSource, word, position, LABELS, answer.card);
  return answer;
}

uint32_t wordsIn(const std::string& markup, size_t chunk = 7) {
  xray::WordCounter counter;
  for (size_t i = 0; i < markup.size(); i += chunk) {
    counter.feed(reinterpret_cast<const uint8_t*>(markup.data()) + i, std::min(chunk, markup.size() - i));
  }
  return counter.words();
}

TEST(XRayText, NormalizesPressedWords) {
  EXPECT_EQ(xray::normalizeKey("Turner"), "turner");
  EXPECT_EQ(xray::normalizeKey("  \"Turner,\" "), "turner");
  EXPECT_EQ(xray::normalizeKey("Turner's"), "turner");
  EXPECT_EQ(xray::normalizeKey("\xE2\x80\x9CTurner\xE2\x80\x99s\xE2\x80\x9D"), "turner");
  EXPECT_EQ(xray::normalizeKey("\xE2\x80\x94Turner\xE2\x80\xA6"), "turner");
  EXPECT_EQ(xray::normalizeKey("\xC2\xBFQui\xC3\xA9n?"), "qui\xC3\xA9n");
  EXPECT_EQ(xray::normalizeKey("Bobby   \n Newmark"), "bobby newmark");
  EXPECT_EQ(xray::normalizeKey("\xC3\x81NGELES"), "\xC3\xA1ngeles");
  EXPECT_EQ(xray::normalizeKey("\xC5\xBDI\xC5\xBDKA"), "\xC5\xBEi\xC5\xBEka");
  EXPECT_EQ(xray::normalizeKey("'s"), "s");
  EXPECT_EQ(xray::normalizeKey("..."), "");
  EXPECT_EQ(xray::normalizeKey(""), "");
}

TEST(XRayText, NoBreakSpaceKeepsANameInOneKey) {
  EXPECT_EQ(xray::normalizeKey("New\xC2\xA0Yen"), "new\xC2\xA0yen");
  EXPECT_NE(xray::hashKey(xray::normalizeKey("New\xC2\xA0Yen")), xray::hashKey(xray::normalizeKey("New Yen")));
}

TEST(XRayText, ArticleIsOptionalInAliases) {
  EXPECT_EQ(xray::withoutArticle("the finn"), "finn");
  EXPECT_EQ(xray::withoutArticle("theodore"), "");
  EXPECT_EQ(xray::withoutArticle("the "), "");
}

TEST(XRayIndex, RecognizesItsSidecar) {
  const std::string sidecar = BOOK;
  const std::string index = indexOf(sidecar);
  MemorySource source(index);
  EXPECT_TRUE(xray::indexIsCurrent(source, STAMP));
  EXPECT_FALSE(xray::indexIsCurrent(source, {STAMP.size + 1, STAMP.modified}));
  EXPECT_FALSE(xray::indexIsCurrent(source, {STAMP.size, STAMP.modified + 1}));
  const std::string garbage = "not an index at all";
  MemorySource bad(garbage);
  EXPECT_FALSE(xray::indexIsCurrent(bad, STAMP));
}

TEST(XRayIndex, RejectsOtherFormatsAndBrokenFiles) {
  const std::string other = R"({"format": "kobalt-xray/2", "characters": []})";
  const std::string missing = R"({"characters": []})";
  const std::string truncated = std::string(BOOK).substr(0, 400);
  for (const auto* sidecar : {&other, &missing}) {
    MemorySource source(*sidecar);
    MemorySink sink;
    EXPECT_EQ(xray::buildIndex(source, sink, STAMP), xray::Status::WrongFormat);
  }
  MemorySource source(truncated);
  MemorySink sink;
  EXPECT_EQ(xray::buildIndex(source, sink, STAMP), xray::Status::Malformed);
}

TEST(XRayIndex, EmptyIndexAnswersNothing) {
  MemorySink sink;
  ASSERT_TRUE(xray::writeEmptyIndex(sink, STAMP));
  MemorySource source(sink.bytes);
  EXPECT_TRUE(xray::indexIsCurrent(source, STAMP));
  EXPECT_FALSE(xray::indexHasWord(source, "Turner"));
}

TEST(XRayIndex, KnowsWordsBeforeThePositionIsKnown) {
  const std::string sidecar = BOOK;
  const std::string index = indexOf(sidecar);
  MemorySource source(index);
  EXPECT_TRUE(xray::indexHasWord(source, "Turner"));
  EXPECT_TRUE(xray::indexHasWord(source, "TURNER'S"));
  EXPECT_TRUE(xray::indexHasWord(source, "mercenary"));
  EXPECT_TRUE(xray::indexHasWord(source, "Finn"));
  EXPECT_FALSE(xray::indexHasWord(source, "beach"));
  EXPECT_FALSE(xray::indexHasWord(source, "Ghost")) << "an entry without a summary is never known";
  EXPECT_FALSE(xray::indexHasWord(source, "Numbered")) << "an entry needs a string id";
  EXPECT_FALSE(xray::indexHasWord(source, "Impostor")) << "a repeated id keeps the first entry";
}

TEST(XRayCard, EntryIsUnknownBeforeItsFirstSummary) {
  const std::string sidecar = BOOK;
  const std::string index = indexOf(sidecar);
  EXPECT_EQ(ask(sidecar, index, "Turner", 1.99f).status, xray::Status::NotFound);
  const Answer answer = ask(sidecar, index, "Turner", 2.0f);
  ASSERT_EQ(answer.status, xray::Status::Ok);
  EXPECT_EQ(answer.card.title, "Turner");
  EXPECT_EQ(answer.card.html, "<p>A mercenary &lt;on&gt; leave &amp; tired.</p>");
}

TEST(XRayCard, ShowsOnlyWhatHasBeenRead) {
  const std::string sidecar = BOOK;
  const std::string index = indexOf(sidecar);
  // Conroy is known from 28 and hires Turner at 30; Allison is not met before 50.
  const Answer at34 = ask(sidecar, index, "turner", 34.0f);
  ASSERT_EQ(at34.status, xray::Status::Ok);
  EXPECT_EQ(at34.card.html,
            "<p>Hired by Conroy to extract Mitchell.</p>"
            "<h4>Relationships</h4>"
            "<p><b>Conroy</b> \xE2\x80\x94 Hires him</p>"
            "<p><b>Last seen:</b> Ch. 4</p>");

  // Lines keep the order in which the other entries first occur in the sidecar.
  const Answer at70 = ask(sidecar, index, "the mercenary", 70.0f);
  ASSERT_EQ(at70.status, xray::Status::Ok);
  EXPECT_EQ(at70.card.title, "Turner");
  EXPECT_EQ(at70.card.html,
            "<p>Hired by Conroy to extract Mitchell.</p>"
            "<h4>Relationships</h4>"
            "<p><b>Conroy</b> \xE2\x80\x94 Betrayed him</p>"
            "<p><b>Allison</b> \xE2\x80\x94 Lover in Mexico</p>"
            "<p><b>Last seen:</b> Ch. 4</p>");
}

TEST(XRayCard, AliasesFollowTheirOwnPosition) {
  const std::string sidecar = BOOK;
  const std::string index = indexOf(sidecar);
  EXPECT_EQ(ask(sidecar, index, "the mercenary", 5.0f).status, xray::Status::Ok);
  EXPECT_EQ(ask(sidecar, index, "Mercenary", 5.0f).status, xray::Status::Ok);
  EXPECT_EQ(ask(sidecar, index, "Mitchell's extractor", 39.0f).status, xray::Status::NotFound);
  EXPECT_EQ(ask(sidecar, index, "Mitchell's extractor", 40.0f).status, xray::Status::Ok);
}

TEST(XRayCard, NameWrittenWithNoBreakSpacesAnswersOnlyThroughItsAliases) {
  const std::string sidecar = BOOK;
  const std::string index = indexOf(sidecar);
  EXPECT_EQ(ask(sidecar, index, "New", 50.0f).status, xray::Status::NotFound);
  EXPECT_EQ(ask(sidecar, index, "Yen", 50.0f).status, xray::Status::NotFound);
  const Answer answer = ask(sidecar, index, "New Yen", 50.0f);
  ASSERT_EQ(answer.status, xray::Status::Ok);
  EXPECT_EQ(answer.card.title, "New\xC2\xA0Yen");
}

TEST(XRayCard, SeveralEntriesShareOneCard) {
  const std::string sidecar = BOOK;
  const std::string index = indexOf(sidecar);
  const Answer answer = ask(sidecar, index, "Turner's", 45.0f);
  ASSERT_EQ(answer.status, xray::Status::Ok);
  EXPECT_EQ(answer.card.title, "Turner's");
  EXPECT_EQ(answer.card.html,
            "<h4>Turner</h4>"
            "<p>Hired by Conroy to extract Mitchell.</p>"
            "<h4>Relationships</h4>"
            "<p><b>Conroy</b> \xE2\x80\x94 Hires him</p>"
            "<p><b>Last seen:</b> Ch. 4</p>"
            "<h4>Rudy Turner</h4>"
            "<p>The brother.</p>");
}

TEST(XRayCard, FooterEndsTheCard) {
  const std::string sidecar = BOOK;
  const std::string index = indexOf(sidecar);
  MemorySource sidecarSource(sidecar);
  MemorySource indexSource(index);
  xray::Card card;
  const xray::CardLabels labels{"Relationships", "Last seen:", "X-Ray <45%>"};
  ASSERT_EQ(xray::buildCard(sidecarSource, indexSource, "Rudy", 45.0f, labels, card), xray::Status::Ok);
  EXPECT_EQ(card.title, "Rudy Turner");
  EXPECT_EQ(card.html, "<p>The brother.</p><p><i>X-Ray &lt;45%&gt;</i></p>");
}

TEST(XRayCard, StaysBoundedForAHugeEntry) {
  std::string sidecar =
      R"({"format":"kobalt-xray/1","characters":[{"id":"hub","name":"Hub","summary":[{"at":0,"text":"s"}],"relationships":[)";
  std::string others;
  for (int i = 0; i < 90; ++i) {
    const std::string id = "e" + std::to_string(i);
    sidecar +=
        std::string(i ? "," : "") + R"({"at":1,"with":")" + id + R"(","text":")" + std::string(1500, 'r') + "\"}";
    others += R"(,{"id":")" + id + R"(","name":"N)" + std::to_string(i) + R"(","summary":[{"at":0,"text":"t"}]})";
  }
  sidecar += "]}" + others + "]}";
  const std::string index = indexOf(sidecar);
  const Answer answer = ask(sidecar, index, "Hub", 50.0f);
  ASSERT_EQ(answer.status, xray::Status::Ok);
  EXPECT_NE(answer.card.html.find("<b>N0</b>"), std::string::npos);
  EXPECT_LT(answer.card.html.size(), 16u * 1024u);
}

TEST(XRayCard, LongTextIsCutNotDropped) {
  const std::string text(5000, 'a');
  const std::string sidecar =
      R"({"format":"kobalt-xray/1","characters":[{"id":"a","name":"Long","summary":[{"at":0,"text":")" + text +
      R"("}]}]})";
  const std::string index = indexOf(sidecar);
  const Answer answer = ask(sidecar, index, "Long", 10.0f);
  ASSERT_EQ(answer.status, xray::Status::Ok);
  EXPECT_GT(answer.card.html.size(), 1000u);
  EXPECT_LT(answer.card.html.size(), text.size());
  EXPECT_NE(answer.card.html.find("\xE2\x80\xA6</p>"), std::string::npos);
}

TEST(XRayWordCounter, CountsTheBodyOnly) {
  EXPECT_EQ(wordsIn("<html><head><title>Not counted here</title></head><body><p>One two three.</p></body></html>"), 3u);
  EXPECT_EQ(wordsIn("no body: <b>every</b> word counts"), 5u);
  EXPECT_EQ(wordsIn("<body><p>in</p></body> after the body"), 1u);
}

TEST(XRayWordCounter, OnlyBlocksAndSpacesEndAWord) {
  EXPECT_EQ(wordsIn("<body><p><span>T</span>urner</p></body>"), 1u);
  EXPECT_EQ(wordsIn("<body><p>one</p><p>two</p></body>"), 2u);
  EXPECT_EQ(wordsIn("<body>one<br/>two<hr>three<IMG src='x'>four</body>"), 4u);
  EXPECT_EQ(wordsIn("<body><h2>Chapter</h2>One<em>s</em> and <pre_x>z</pre_x>eros</body>"), 4u);
}

TEST(XRayWordCounter, SkipsScriptsAndStyles) {
  EXPECT_EQ(wordsIn("<body>a<style>p { color: red }</style>b <script>var x = '<p>';</script> c</body>"), 3u);
  EXPECT_EQ(wordsIn("<body>a<script src='x'/>b c</body>"), 2u);
  // The builder removes from an opening tag to the next closing tag of the same name,
  // self-closed or not, and nothing when no closing tag follows.
  EXPECT_EQ(wordsIn("<body>a<style/>b<style>c</style>d</body>"), 2u);
  EXPECT_EQ(wordsIn("<body>a<script src='x'/>b <style>c d</style> e</body>"), 2u);
  EXPECT_EQ(wordsIn("<body>a <SCRIPT>if (a<b) x = '</p>';</Script> b</body>"), 2u);
}

// What the builder's passes make of a comment: block tags inside it go first, then
// everything from "<" to the next ">".
TEST(XRayWordCounter, CommentsAsTheBuilderReadsThem) {
  EXPECT_EQ(wordsIn("<body>a <!-- plain --> b</body>"), 2u);
  EXPECT_EQ(wordsIn("<body>a <!-- <p>old text</p> --> b</body>"), 2u);
  EXPECT_EQ(wordsIn("<body>a <!-- <b>x</b> y --> b</body>"), 5u);
  EXPECT_EQ(wordsIn("<body>a <!-- <script>s t</script> --> b</body>"), 2u);
  EXPECT_EQ(wordsIn("a <> b < c"), 5u);
  EXPECT_EQ(wordsIn("<body><p>in</p></body> tail <i>x</i></body> out"), 3u);
}

TEST(XRayWordCounter, EntitiesAndUnicodeSpaces) {
  EXPECT_EQ(wordsIn("<body>one&nbsp;two&#160;three&#xA0;four</body>"), 4u);
  EXPECT_EQ(wordsIn("<body>Tom &amp; Jerry, R&D, caf&eacute;s</body>"), 5u);
  EXPECT_EQ(wordsIn("<body>one\xC2\xA0two\xE2\x80\x83three\xE3\x80\x80"
                    "four\xE2\x80\x8B"
                    "still</body>"),
            4u);
  EXPECT_EQ(wordsIn("<body>d\xC3\xA0 \xC3\xA0 \xC3\xA0s</body>"), 3u);
}

TEST(XRayWordCounter, ChunkBoundariesDoNotMatter) {
  const std::string markup =
      "<html><head><style>x{}</style></head><body class='b'><p>Uno&nbsp;dos <i>tr</i>es</p><div>cuatro</div></body>";
  for (size_t chunk = 1; chunk <= markup.size(); ++chunk) EXPECT_EQ(wordsIn(markup, chunk), 4u) << chunk;
}

}  // namespace
