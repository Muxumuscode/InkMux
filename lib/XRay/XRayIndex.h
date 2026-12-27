#pragma once

#include <cstdint>
#include <string>
#include <string_view>

#include "XRayIo.h"

namespace xray {

// Identifies the sidecar an index was built from.
struct SidecarStamp {
  uint32_t size = 0;
  uint32_t modified = 0;
};

// Reads the whole sidecar and writes its index: for every entry where it starts in the
// sidecar, when it becomes known and its name, followed by the hashes of the words that
// open it. A lookup then reads the small index and only the entries it shows.
Status buildIndex(Source& sidecar, Sink& index, SidecarStamp stamp);

// An index without entries, kept for a sidecar that cannot be used so that it is not
// read again at every lookup.
bool writeEmptyIndex(Sink& index, SidecarStamp stamp);

// True when `index` was built from the sidecar with this stamp.
bool indexIsCurrent(Source& index, SidecarStamp stamp);

// True when some entry answers `word` at the end of the book. A cheap test to run before
// the reading position is known.
bool indexHasWord(Source& index, std::string_view word);

struct CardLabels {
  const char* relationships;
  const char* lastSeen;
  // Last line of the card; null or empty for none.
  const char* footer;
};

struct Card {
  std::string title;
  std::string html;
};

// The card for `word` as it stands for a reader at `position` percent of the book:
// the latest summary, the relationships with entries the reader has met and the last
// appearance. NotFound when no entry answers the word yet.
Status buildCard(Source& sidecar, Source& index, std::string_view word, float position, const CardLabels& labels,
                 Card& card);

}  // namespace xray
