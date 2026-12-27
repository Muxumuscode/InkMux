#pragma once
#include <Memory.h>

#include <cstddef>
#include <cstdint>

namespace ReaderUtils {

// A page of the open book, drawn while the reader is on the page before it,
// so a turn to it has no drawing to wait for: the black-and-white frame and
// the two anti-aliasing planes, each a whole panel buffer in PSRAM.
//
// It holds the page's text, ruled lines and publisher page marks. What depends
// on the moment of the turn (the status bar, clipping marks, toasts) is drawn
// over it when it is used, into the framebuffer: the buffers stay as drawn.
//
// Once the three buffers are drawn they go to the panel driver, which works
// out its own frame from them ahead of the turn as well (frameAhead).
struct PreparedPage {
  HeapByteBuffer bw;
  HeapByteBuffer lsb;
  HeapByteBuffer msb;
  size_t bytes = 0;
  // The buffers hold the page named below, drawn with the font and margins below.
  bool ready = false;
  int spine = -1;
  int page = -1;
  // The chapter's layout when the page was drawn (Section::layoutSignature()).
  uint32_t layoutSignature = 0;
  int fontId = 0;
  int marginTop = 0;
  int marginRight = 0;
  int marginBottom = 0;
  int marginLeft = 0;
  // The panel driver holds a frame worked out from these buffers as they are
  // (GfxRenderer::prepareNextFrame), so showing the page has only the status
  // bar's pixels left to work out. False again as soon as the buffers may
  // change.
  bool frameAhead = false;
  // The driver was asked for that and said no, for a reason that will not go
  // away while this page waits: it is not asked on every idle tick.
  bool frameAheadRefused = false;

  // Three buffers of `planeBytes`, kept from then on. False without room for them.
  bool allocate(const size_t planeBytes) {
    if (bytes == planeBytes && bw && lsb && msb) return true;
    release();
    if (!psramHeapAvailable()) return false;
    constexpr size_t PSRAM_RESERVE = 512 * 1024;
    const auto psram = byteHeapSnapshot(MemoryPool::Psram);
    if (psram.free < 3 * planeBytes + PSRAM_RESERVE || psram.largest < planeBytes) return false;
    bw = makePsramByteBufferNoThrow(planeBytes);
    if (bw) lsb = makePsramByteBufferNoThrow(planeBytes);
    if (lsb) msb = makePsramByteBufferNoThrow(planeBytes);
    if (!bw || !lsb || !msb) {
      release();
      return false;
    }
    bytes = planeBytes;
    return true;
  }

  void discard() {
    ready = false;
    frameAhead = false;
    frameAheadRefused = false;
  }

  void release() {
    bw.reset();
    lsb.reset();
    msb.reset();
    bytes = 0;
    discard();
  }

  bool holds(const int wantedSpine, const int wantedPage) const {
    return ready && spine == wantedSpine && page == wantedPage;
  }

  // The buffers were drawn with this layout, font and margins, into buffers of this size.
  bool drawnAs(const uint32_t signature, const int font, const int top, const int right, const int bottom,
               const int left, const size_t planeBytes) const {
    return layoutSignature == signature && fontId == font && marginTop == top && marginRight == right &&
           marginBottom == bottom && marginLeft == left && bytes == planeBytes;
  }
};

// The pages the reader keeps drawn: the next one, and the buffers of the page
// being read and of the page before it, which were the next page one and two
// turns ago and are kept instead of being drawn over. A turn back to the page
// just left, and the turn forward again after it, find their page here.
//
// Only the next page is ever drawn for this; nothing is drawn for a turn back.
// The driver's frame (PreparedPage::frameAhead) exists for the next page alone.
struct PreparedPages {
  static constexpr size_t COUNT = 3;
  PreparedPage sets[COUNT];
  // A page that was looked at and cannot be prepared (it has pictures or no
  // text), so the idle step does not load it again on every tick.
  int skipSpine = -1;
  int skipPage = -1;

  PreparedPage* find(const int spine, const int page) {
    for (auto& set : sets) {
      // cppcheck-suppress useStlAlgorithm ; three items read better as a loop
      if (set.holds(spine, page)) return &set;
    }
    return nullptr;
  }

  void discardAll() {
    for (auto& set : sets) set.discard();
  }

  // The panel shows another frame than the one the driver's frame was worked
  // out against: no set has a frame ahead any more, and each may be asked again.
  void forgetFramesAhead() {
    for (auto& set : sets) {
      set.frameAhead = false;
      set.frameAheadRefused = false;
    }
  }

  // Buffers to draw the page after `currentPage` into, holding nothing;
  // nullptr without room for any. A set that holds nothing comes
  // first, then one whose page is no longer next to the reader, then a new
  // one. Without room for a new one the page before goes, then the page
  // being read: the next page matters more than a turn back.
  PreparedPage* claimForNextPage(const size_t planeBytes, const int spine, const int currentPage) {
    const auto allocated = [&](const PreparedPage& set) { return set.bytes == planeBytes && set.bw; };
    PreparedPage* chosen = nullptr;
    for (auto& set : sets) {
      if (allocated(set) && !set.ready) chosen = &set;
    }
    if (!chosen) {
      for (auto& set : sets) {
        if (allocated(set) && !set.holds(spine, currentPage) && !set.holds(spine, currentPage - 1)) chosen = &set;
      }
    }
    if (!chosen) {
      for (auto& set : sets) {
        if (allocated(set)) continue;
        if (set.allocate(planeBytes)) chosen = &set;
        break;  // without room for this one there is none for the next either
      }
    }
    if (!chosen) chosen = find(spine, currentPage - 1);
    if (!chosen) chosen = find(spine, currentPage);
    if (chosen) chosen->discard();
    return chosen;
  }
};

}  // namespace ReaderUtils
