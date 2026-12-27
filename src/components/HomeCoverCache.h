#pragma once

#include <Bitmap.h>
#include <FreeInkUICore.h>
#include <HalStorage.h>
#include <Memory.h>

#include <array>
#include <string>

class GfxRenderer;

// Screen-lifetime thumbnail decoding and PSRAM region snapshots.
class HomeCoverCache {
 public:
  static constexpr size_t MAX_COVERS = 9;
  explicit HomeCoverCache(GfxRenderer& renderer) : renderer(renderer) {}
  void begin();
  void prepare();
  void invalidate();
  void invalidate(size_t index);
  bool paint(freeink::ui::Rect rect, size_t index, const std::string& path);
  // For a caller that draws a slot itself: restore() puts a kept slot back and
  // says whether it did; store() keeps what the caller has just drawn there.
  bool restore(freeink::ui::Rect rect, size_t index);
  void store(freeink::ui::Rect rect, size_t index);

 private:
  struct CachedCover {
    freeink::ui::Rect rect{};
    size_t offset = 0;
    size_t bytes = 0;
    bool valid = false;
  };
  HeapByteBuffer coverCache;
  std::array<CachedCover, MAX_COVERS> cachedCovers{};
  size_t coverCacheCapacity = 0;
  size_t coverCacheUsed = 0;
  int coverCacheOrientation = -1;
  bool coverCacheInverted = false;

  HalFile coverFile;
  Bitmap coverBitmap{coverFile};
  GfxRenderer& renderer;
};
