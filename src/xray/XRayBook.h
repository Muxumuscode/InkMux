#pragma once

#include <cstdint>
#include <memory>
#include <string>

class Epub;

// X-Ray: cards about a book's characters and terms that show only what the reader has
// read so far. The data is a "kobalt-xray/1" sidecar beside the book; see docs/xray.md.
namespace xray {

// The last page the reader has seen, within one spine item.
struct ReadingSpot {
  int spineIndex = 0;
  int page = 0;       // from 0
  int pageCount = 0;  // best-known page count of the spine item
  // False while the spine item is still being laid out and pageCount is an estimate.
  bool pageCountExact = true;
};

// True when "<book without its last extension>.xray.json" exists beside the book.
bool bookHasSidecar(const std::string& bookPath);

// Keeps the sidecar beside a book that moved from one path to another. A sidecar that
// cannot follow is left where it is.
void moveSidecar(const std::string& fromBookPath, const std::string& toBookPath);

// The book whose sidecar answers lookups and where its reader is. The EPUB reader sets it
// while one of its lookup screens is open, the same way a dictionary override lasts for
// one lookup flow; lookups started anywhere else find no book and go to the dictionary.
void setActiveBook(std::shared_ptr<const Epub> epub, const ReadingSpot& spot);
void clearActiveBook();
bool hasActiveBook();

// A card stored the way a one-entry StarDict dictionary is ("<basePath>.dict" holding
// HTML, with its ".ifo"), so the definition screen shows it like any other entry.
struct CardFile {
  std::string basePath;
  std::string title;
  uint32_t size = 0;
};

// The card's ".ifo": enough of a StarDict header for the definition screen to read the
// whole ".dict" as one HTML entry.
inline constexpr char CARD_IFO[] =
    "StarDict's dict ifo file\nversion=2.4.2\nbookname=X-Ray\nwordcount=1\nidxfilesize=0\nsametypesequence=h\n";

// True for the base path of a card written by lookUp().
bool isCardPath(const std::string& dictionaryBasePath);

enum class LookupResult : uint8_t { Card, NoCard, Failed };

// Called at most once per lookup, before work that takes seconds: the first lookup in a
// book indexes the sidecar and the first card counts the book's words. Both are kept in
// the book cache.
using SlowWorkFn = void (*)(void* context);

// Looks `word` up in the active book's sidecar and, on Card, writes the card as it stands
// at the reader's page. Reads the SD card on the calling task.
LookupResult lookUp(const std::string& word, SlowWorkFn slowWork, void* context, CardFile& card);

}  // namespace xray
