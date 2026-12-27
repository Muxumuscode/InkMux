#pragma once

#include <EpdFontFamily.h>
#include <HalDisplay.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>

#include <algorithm>
#include <cmath>

namespace BidiUtils {
// Paragraph base direction for the Unicode BiDi algorithm (UAX#9).
// AUTO: scan text for first strong directional character (P2/P3 rules)
// LTR:  force left-to-right paragraph embedding level
// RTL:  force right-to-left paragraph embedding level
enum class BidiBaseDir : signed char { AUTO = -1, LTR = 0, RTL = 1 };
}  // namespace BidiUtils

class FontCacheManager;
class DropCapStrikeCache;
class SdCardFont;

#include <array>
#include <cassert>
#include <cstring>
#include <deque>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

#include "../ScreenCalibration/ScreenInsets.h"
#include "Bitmap.h"

// The build has a board with a UI scale (BoardProfile::uiScale other than 1).
// Without one the scale is the constant 1, so every `if (uiScaleActive())`
// branch below compiles away and the other boards' code is what it was.
#ifndef GFX_RENDERER_UI_SCALE
#if FREEINK_DEVICE_METALIO_EINK4_PLUS
#define GFX_RENDERER_UI_SCALE 1
#else
#define GFX_RENDERER_UI_SCALE 0
#endif
#endif

// UI faces scaled at runtime (insertUiFont -> ScaledFont). They hang off the
// scalable-font glyph hooks in EpdFontData; every other build keeps
// insertUiFont() == insertFont().
#ifndef GFX_RENDERER_SCALED_UI_FONTS
#if CROSSINK_SCALABLE_FONTS && GFX_RENDERER_UI_SCALE
#define GFX_RENDERER_SCALED_UI_FONTS 1
#else
#define GFX_RENDERER_SCALED_UI_FONTS 0
#endif
#endif
#if GFX_RENDERER_SCALED_UI_FONTS
#include "ScaledFont.h"
#endif
#if CROSSPOINT_GRAY_UI
#include <Memory.h>
#endif

namespace glyphBitmap {
struct Frame;
}

// GfxRenderer::drawMask() exists (lets adapters test for it). Only on the
// gray-UI board, the one it has been checked on; every other board keeps the
// per-pixel bitmap path it had.
#if CROSSPOINT_GRAY_UI
#define GFX_RENDERER_HAS_DRAW_MASK 1
#endif

#if defined(CROSSINK_MEMORY_TEST) || (defined(ENABLE_SERIAL_LOG) && defined(LOG_LEVEL) && LOG_LEVEL >= 2)
#define CROSSINK_GFX_BUFFER_DIAGNOSTICS
#endif

// Color representation: uint8_t mapped to 4x4 Bayer matrix dithering levels
// 0 = transparent, 1-16 = gray levels (white to black)
enum Color : uint8_t { Clear = 0x00, White = 0x01, LightGray = 0x05, DarkGray = 0x0A, Black = 0x10 };

class GfxRenderer {
#ifdef SIMULATOR
  friend struct UpstreamFeatureSmokeTest;
#endif
 public:
#ifdef CROSSINK_GFX_BUFFER_DIAGNOSTICS
  struct BwBufferSnapshotStats {
    uint32_t storeAttempts = 0;
    uint32_t storeFailures = 0;
    uint32_t restoreAttempts = 0;
    uint32_t restoreFailures = 0;
    uint32_t lastStoreMicros = 0;
    uint32_t lastRestoreMicros = 0;
    uint32_t lastStoredBytes = 0;
    uint32_t lastRestoredBytes = 0;
  };
#endif

#ifdef CROSSINK_MEMORY_TEST
  using BwBufferAllocateForTest = uint8_t* (*)(size_t);
  using BwBufferFreeForTest = void (*)(void*);
  static void setBwBufferAllocatorForTest(BwBufferAllocateForTest allocate, BwBufferFreeForTest release);
#endif

  enum RenderMode { BW, GRAYSCALE_LSB, GRAYSCALE_MSB };

  // Logical screen orientation from the perspective of callers
  enum Orientation {
    Portrait,                  // 480x800 logical coordinates (current default)
    LandscapeClockwise,        // 800x480 logical coordinates, rotated 180° (swap top/bottom)
    PortraitInverted,          // 480x800 logical coordinates, inverted
    LandscapeCounterClockwise  // 800x480 logical coordinates, native panel orientation
  };

#if CROSSPOINT_HIRES_UI_ICONS
  // A square 1-bit icon (`sourceSize` pixels a side) and the same artwork at
  // `hiResSize`, in the same bit layout. An icon matches a row when it has the
  // source's size and bytes.
  struct HiResIcon {
    const uint8_t* source;
    const uint8_t* hiRes;
    uint8_t sourceSize;
    uint8_t hiResSize;
  };
#endif

 private:
#if GFX_RENDERER_UI_SCALE
  float uiScale_ = 1.0f;
  // Fixed by begin(): the board has a UI scale other than 1.
  bool uiScaled_ = false;
  bool uiScaled() const { return uiScaled_; }
  // True while the calling task is inside a PhysicalScope. Kept per task (the
  // upstream renderer keeps one flag for all): the render task draws under a
  // PhysicalScope while the main loop asks for sizes and maps taps, and a
  // shared flag would hand each the other's units.
  static inline thread_local bool physicalScope_ = false;
  // Public draw and measure calls take and return logical units while this is
  // true; it is never true on a board without a UI scale.
  bool uiScaleActive() const { return uiScaled_ && !physicalScope_; }
#else
  static constexpr float uiScale_ = 1.0f;
  static constexpr bool uiScaled() { return false; }
  static constexpr bool uiScaleActive() { return false; }
#endif
#if CROSSPOINT_HIRES_UI_ICONS
  const HiResIcon* hiResIcons_ = nullptr;
  size_t hiResIconCount_ = 0;
  const HiResIcon* hiResIcon(const uint8_t* bits, int size) const;
#endif
  int sp(const int v) const { return static_cast<int>(lroundf(static_cast<float>(v) * uiScale_)); }
  int lp(const int v) const { return static_cast<int>(lroundf(static_cast<float>(v) / uiScale_)); }
  // Line widths never scale below one physical pixel.
  int spw(const int v) const { return v <= 0 ? v : std::max(1, sp(v)); }
  void spRect(int& x, int& y, int& w, int& h) const {
    const int x1 = sp(x + w), y1 = sp(y + h);
    x = sp(x);
    y = sp(y);
    w = x1 - x;
    h = y1 - y;
  }
  // drawLegacyIcon at outWidth x outHeight physical pixels, smoothly scaled
  // from the width x height source.
  void drawIconScaled(const uint8_t bitmap[], int x, int y, int width, int height, int outWidth, int outHeight,
                      bool black) const;
#if CROSSPOINT_GRAY_UI
  // One physical pixel of a scaled mask at `coverage` / 256: inked from half
  // coverage, and during a gray frame recorded at its real level.
  void plotCoverage(int x, int y, bool black, int coverage) const;
#endif
  void drawImageScaled(const uint8_t bitmap[], int x, int y, int width, int height, int outWidth, int outHeight,
                       bool inverted) const;

  ScreenInsets viewableInsets;
  static constexpr size_t BW_BUFFER_CHUNK_SIZE = 8000;  // 8KB chunks to allow for non-contiguous memory

#if defined(FREEINK_DEVICE_X4PRO) && FREEINK_DEVICE_X4PRO && !defined(SIMULATOR)
  bool darkImageFrameActive_ = false;
#endif
  HalDisplay& display;
  RenderMode renderMode;
  uint8_t textDarkness_ = 0;
  mutable bool absoluteGrayPlanes = false;
  bool scaledGlyphGrayscaleBase_ = false;
#if !CROSSINK_SCALABLE_FONTS
  DropCapStrikeCache* dropCapStrikes_ = nullptr;
#endif
  Orientation orientation;
  bool fadingFix;
  uint8_t* frameBuffer = nullptr;
  uint32_t frameBufferLoans = 0;
  uint16_t panelWidth = HalDisplay::DISPLAY_WIDTH;
  uint16_t panelHeight = HalDisplay::DISPLAY_HEIGHT;
  uint16_t panelWidthBytes = HalDisplay::DISPLAY_WIDTH_BYTES;
  uint32_t frameBufferSize = HalDisplay::BUFFER_SIZE;
  std::vector<uint8_t*> bwBufferChunks;
#ifdef CROSSINK_GFX_BUFFER_DIAGNOSTICS
  BwBufferSnapshotStats bwBufferSnapshotStats_;
#endif
  std::map<int, EpdFontFamily> fontMap;
#if GFX_RENDERER_SCALED_UI_FONTS
  std::vector<std::unique_ptr<ScaledFont>> scaledFaces_;  // faces built by insertUiFont()
#endif
  struct BitmapTextSize {
    int sourceId;
    int sourcePoints = 1;
    int points = 1;

    bool enlarged() const { return points > sourcePoints; }
    int scale(int value) const {
      if (!enlarged()) return value;
      return (value * points + (value >= 0 ? sourcePoints / 2 : -sourcePoints / 2)) / sourcePoints;
    }
  };
#if !CROSSINK_SCALABLE_FONTS
  // Eight built-in reader faces and up to three active SD sizes, with room
  // for temporary fonts. Slots own no font data and are used only at runtime.
  static constexpr int BITMAP_SIZE_ID_BASE = 0x7FFD0000;
  std::array<int, 16> bitmapSizeSources_{};
  BitmapTextSize bitmapTextSize(int fontId) const;
#else
  static constexpr BitmapTextSize bitmapTextSize(int fontId) { return {fontId}; }
#endif
  void* bookFontContext_ = nullptr;
  int (*bookFontResolver_)(void*, uint32_t, uint8_t, int) = nullptr;
  uint32_t (*bookFontUsage_)(void*) = nullptr;
  uint32_t (*bookFontLoaded_)(void*) = nullptr;
  uint32_t (*bookFontSignature_)(void*, uint32_t) = nullptr;
  bool (*bookFontRestore_)(void*, uint32_t, uint32_t, uint32_t) = nullptr;
  // Shared bitmap row buffers. Every read/write must be inside BitmapScratchLock;
  // ensureBitmapScratchBuffers() asserts that contract before exposing them.
  mutable SemaphoreHandle_t bitmapScratchMutex_ = nullptr;
  mutable uint8_t* bitmapScratchOutputRow_ = nullptr;
  mutable size_t bitmapScratchOutputRowSize_ = 0;
  mutable uint8_t* bitmapScratchRowBytes_ = nullptr;
  mutable size_t bitmapScratchRowBytesSize_ = 0;

  // Tiled grayscale strip target. When active, drawPixel()/clearScreen()
  // operate on a caller-owned scratch holding one horizontal band of physical
  // rows [_stripY0, _stripY0 + _stripRows) instead of the shared framebuffer.
  mutable uint8_t* _stripBuf = nullptr;
#if defined(BOARD_HAS_PSRAM) || (defined(FREEINK_FB_PSRAM) && FREEINK_FB_PSRAM) || defined(CROSSINK_MEMORY_TEST)
  mutable uint8_t* grayPairMsb_ = nullptr;
#endif
  mutable int _stripY0 = 0;
  mutable int _stripRows = 0;
  mutable bool _stripActive = false;
#if CROSSPOINT_GRAY_UI
  // Gray frame (see beginGrayFrame): one byte per panel pixel, row-major.
  // GRAY_FOLLOWS_FB means the pixel is whatever the framebuffer says; any
  // other value is its ink, 0 = white .. 15 = black.
  static constexpr uint8_t GRAY_FOLLOWS_FB = 0xFF;
  // Flat levels for the two dither colors: their ink shares, 1 in 4 and 1 in 2.
  static constexpr uint8_t GRAY_LIGHT_INK = 4;
  static constexpr uint8_t GRAY_DARK_INK = 8;
  // The two edge levels shown without CROSSPOINT_GRAY_UI_FULL_TONE. On the
  // Metalio E-Ink4-Plus the display maps these inks to the waveform levels its
  // overlay grayscale uses for a book page's light and dark gray.
  static constexpr uint8_t GRAY_EDGE_LIGHT_INK = 9;
  static constexpr uint8_t GRAY_EDGE_DARK_INK = 12;
  // Both live in PSRAM from the first gray frame on (about 1.2 MB at 1216x684).
  mutable HeapByteBuffer grayInk_;
  mutable HeapByteBuffer grayImage_;  // the packed 16-level image handed to the display
  mutable bool grayFrameActive_ = false;
  mutable bool grayLevelsApplied_ = false;  // the panel has been given kGrayUiLevels
  // Show the framebuffer and the recorded levels as one 16-level image.
  bool displayGrayFrame(HalDisplay::RefreshMode refreshMode) const;
  // Record the 8-bit gray copy stored after a thumbnail's 1-bit bitmap, if any.
  void recordBitmapGray(const Bitmap& bitmap, int x, int y, float scale, bool isScaled, int cropPixX,
                        int cropPixY) const;
  // Ink of panel pixel (px, py) as drawn so far.
  uint8_t grayUnder(int px, int py) const;
  // Blend ink `target` over logical pixel (x, y) at coverage / 256.
  void grayBlend(int x, int y, int target, int coverage) const;
  void recordGlyphInk(const uint8_t* bitmap, int width, int height, const glyphBitmap::Frame& physical, bool twoBit,
                      bool state, int left, int top, int right, int bottom) const;
  // Set panel pixels [phyX0, phyX1] x [phyY0, phyY1] to `ink`; with preserve,
  // only where that is darker than what is there.
  void grayFill(int phyX0, int phyY0, int phyX1, int phyY1, uint8_t ink, bool preserve) const;
  // Soften the outer edge of a quarter disc of `radius` (and the inner edge of
  // a ring from `innerRadius`, 0 = disc) just drawn in `ink` around (cx, cy).
  void grayArcEdge(int radius, int innerRadius, int cx, int cy, int xDir, int yDir, int ink) const;
#endif
  mutable uint64_t textCullGeneration_ = 0;
  mutable uint32_t textBoundsLookupFailures_ = 0;
  mutable int* textBounds_ = nullptr;  // two physical row bounds, owned by the line render

  // Optional logical-space clip used while a TextBlock is rendered inside a
  // table cell. Glyph bitmaps and background fills both pass through this
  // guard, so an emergency oversized codepoint cannot paint into a neighbour.
  mutable bool textClipActive_ = false;
  mutable int textClipLeft_ = 0;
  mutable int textClipTop_ = 0;
  mutable int textClipRight_ = 0;   // half-open
  mutable int textClipBottom_ = 0;  // half-open

  class BitmapScratchLock {
    const GfxRenderer& renderer_;
    bool locked_ = false;

   public:
    explicit BitmapScratchLock(const GfxRenderer& renderer);
    BitmapScratchLock(const BitmapScratchLock&) = delete;
    BitmapScratchLock& operator=(const BitmapScratchLock&) = delete;
    ~BitmapScratchLock();

    bool isLocked() const { return locked_; }
  };

  // Mutable because ensureSdCardFontReady() is const (called from layout code
  // that holds a const GfxRenderer&) but triggers SD card reads and heap
  // allocation inside the SdCardFont objects. Same pragmatic compromise as
  // fontCacheManager_ below.
  mutable std::map<int, SdCardFont*> sdCardFonts_;

  // Mutable because drawText() is const but needs to delegate scan-mode
  // recording to the (non-const) FontCacheManager. Same pragmatic compromise
  // as before, concentrated in a single pointer instead of four fields.
  mutable FontCacheManager* fontCacheManager_ = nullptr;

  // Explicit filename-only font ids, with built-in glyphs as the primary face.
  std::map<int, int> filenameFontMap_;
#if CROSSINK_SCALABLE_FONTS
  void (*filenameFontPrepare_)(GfxRenderer&, int, const char*, uint32_t, EpdFontFamily::Style) = nullptr;
  GfxRenderer* filenameFontOwner_ = nullptr;
#endif
  void prepareFilenameText(int fontId, const char* text, EpdFontFamily::Style style, uint32_t cp = 0) const;

  void renderChar(const EpdFontFamily& fontFamily, uint32_t cp, int* x, int* y, bool pixelState,
                  EpdFontFamily::Style style) const;
  void freeBwBufferChunks();
  void freeBitmapScratchBuffers();
  bool ensureBitmapScratchBuffers(size_t outputRowSize, size_t rowBytesSize) const;
  bool bitmapScratchLockHeldByCurrentTask() const;
  void drawLegacyIcon(const uint8_t bitmap[], int x, int y, int width, int height, bool black) const;
  template <Color color>
  void drawPixelDither(int x, int y) const;
  template <Color color>
  void fillArc(int maxRadius, int cx, int cy, int xDir, int yDir) const;
  // Byte-aligned, orientation-specialized rectangle fill. Rotates the rect's
  // two opposing corners into physical-framebuffer space once, then walks each
  // physical row with head-mask / middle memset / tail-mask byte writes — no
  // per-pixel rotation, no per-pixel RMW.
  template <Color color>
  void fillRectImpl(int x, int y, int width, int height) const;

 public:
  explicit GfxRenderer(HalDisplay& halDisplay)
      : display(halDisplay),
        renderMode(BW),
        orientation(Portrait),
        fadingFix(false),
        bitmapScratchMutex_(xSemaphoreCreateMutex()) {
    assert(bitmapScratchMutex_ != nullptr);
  }
  GfxRenderer(const GfxRenderer&) = delete;
  GfxRenderer& operator=(const GfxRenderer&) = delete;
  GfxRenderer(GfxRenderer&&) = delete;
  GfxRenderer& operator=(GfxRenderer&&) = delete;
  ~GfxRenderer() {
    freeBwBufferChunks();
    freeBitmapScratchBuffers();
  }

  static constexpr int VIEWABLE_MARGIN_TOP = ScreenInsets{}.edges[0];
  static constexpr int VIEWABLE_MARGIN_RIGHT = ScreenInsets{}.edges[1];
  static constexpr int VIEWABLE_MARGIN_BOTTOM = ScreenInsets{}.edges[2];
  static constexpr int VIEWABLE_MARGIN_LEFT = ScreenInsets{}.edges[3];

  // Setup
  void begin();  // must be called right after display.begin()
  void insertFont(int fontId, EpdFontFamily font);
  // Registers a UI font drawn at the board's UI scale: under a scale other than
  // 1 its glyphs are scaled from `font` at runtime, so text keeps its size
  // relative to the scaled layout. Call after begin(). The family's shared
  // symbol face is scaled with it; filename fallbacks are attached afterwards
  // (setFilenameFallback) and must be opened at the scaled size by the caller.
  void insertUiFont(int fontId, const EpdFontFamily& font);
  // BoardProfile::uiScale of the running board; 1 in builds without a scaled
  // board (GFX_RENDERER_UI_SCALE 0, which includes the simulator and the host
  // tests, whose BoardConfig has no such field to read).
  static float boardUiScale();
  // Clears both the flash-font map and any SD-font registration for fontId.
  // Coupled to avoid dangling SdCardFont* in sdCardFonts_ when callers free
  // the underlying SdCardFont and forget the SD-side unregister.
  void removeFont(int fontId);
  void setPublisherGlyphFallback(int fontId, int fallbackId);
  void setFontCacheManager(FontCacheManager* m) { fontCacheManager_ = m; }
  FontCacheManager* getFontCacheManager() const { return fontCacheManager_; }
  bool isFontCacheScanning() const;
  const std::map<int, EpdFontFamily>& getFontMap() const { return fontMap; }
  bool hasComplexShapingSource(int fontId) const {
    const auto font = fontMap.find(fontId);
    if (font == fontMap.end()) return false;
    for (auto style :
         {EpdFontFamily::REGULAR, EpdFontFamily::BOLD, EpdFontFamily::ITALIC, EpdFontFamily::BOLD_ITALIC}) {
      const auto* data = font->second.shapingData(style);
      if (data && data->shapeHandler) return true;
    }
    return false;
  }
  void registerSdCardFont(int fontId, SdCardFont* font) {
    ruledFontCached_ = false;
    sdCardFonts_[fontId] = font;
  }
  void unregisterSdCardFont(int fontId) { removeFont(fontId); }
  void clearSdCardFonts() {
    ruledFontCached_ = false;
    sdCardFonts_.clear();
  }
  const std::map<int, SdCardFont*>& getSdCardFonts() const { return sdCardFonts_; }
  bool isSdCardFont(int fontId) const { return sdCardFonts_.count(bitmapTextSize(fontId).sourceId) > 0; }
  // Shared UI families fill missing characters; legacy metadata aliases use
  // the same composites. Clear all borrowed pointers before releasing faces.
  int filenameFontId(int primaryFontId) const;
  bool setFilenameFallback(int primaryFontId, int compositeFontId, const EpdFont* regular, const EpdFont* bold);
  void clearFilenameFallbacks();
#if CROSSINK_SCALABLE_FONTS
  void setFilenameFallbackPreparation(void (*prepare)(GfxRenderer&, int, const char*, uint32_t, EpdFontFamily::Style)) {
    filenameFontOwner_ = this;
    filenameFontPrepare_ = prepare;
  }
#endif
  // Ensure SD card font glyph data is loaded for the given text. Called from layout code
  // (which holds a const GfxRenderer&) before measuring word widths. Safe to call on non-SD fonts (no-op).
  // styleMask: bitmask of styles to prepare (bit 0=regular, 1=bold, 2=italic, 3=bold-italic).
  void ensureSdCardFontReady(int fontId, const char* utf8Text, uint8_t styleMask = 0x0F) const;
  void ensureSdCardFontReady(int fontId, const std::deque<std::string>& words, bool includeHyphen,
                             uint8_t styleMask = 0x0F) const;
  void ensureSdCardFontReady(int fontId, const uint32_t* codepoints, uint32_t cpCount, bool includeSpace,
                             bool includeHyphen, uint8_t styleMask = 0x0F) const;
  // Adds shaped RTL presentation forms to one bounded style bucket. The caller
  // owns the reusable scratch strings so clipping can batch pages without a
  // temporary heap allocation for every word.
  bool collectSdCardFontShapedRtlCodepoints(const char* utf8Text, uint32_t* codepoints, uint16_t& cpCount,
                                            uint16_t capacity, std::string& tokenScratch,
                                            std::string& visualScratch) const;
  // Safe between scan/draw operations, when no caller holds a glyph pointer.
  // Leaves live shapers and layout advances alone; reports actual eviction.
  bool releaseSdCardFontBitmapsForLowMemory(int fontId) const;
  bool releaseSdCardFontForLowMemory(int fontId, bool preserveAdvanceTable = false) const;

  // Orientation control (affects logical width/height and coordinate transforms)
  void setOrientation(const Orientation o) { orientation = o; }
  Orientation getOrientation() const { return orientation; }

  // Fading fix control
  void setFadingFix(const bool enabled) { fadingFix = enabled; }

  // Screen ops
  int getScreenWidth() const;
  int getScreenHeight() const;
  // Always returns logical UI units, independent of any PhysicalScope.
  void tapToLogical(float nx, float ny, int& outX, int& outY) const;
  void displayBuffer(HalDisplay::RefreshMode refreshMode = HalDisplay::FAST_REFRESH, bool turnOffScreen = false) const;
  // Non-blocking refresh: starts the waveform and returns so CPU work (e.g.
  // grayscale strip rendering) can overlap the panel's refresh time. The
  // framebuffer must stay untouched until waitRefreshComplete(). Falls back to
  // a blocking refresh when fadingFix is enabled or the panel lacks deferral
  // support. See HalDisplay::displayBufferAsync for the baseline contract.
  void displayBufferAsync(HalDisplay::RefreshMode refreshMode = HalDisplay::FAST_REFRESH) const;
  void waitRefreshComplete() const;
  // True when displayBufferAsync() genuinely overlaps: panel defers and
  // fadingFix isn't forcing the blocking path. Callers can skip overlap
  // scaffolding (e.g. whole-plane grayscale buffers) when false.
  bool supportsAsyncRefresh() const;
  bool supportsAsyncGrayscaleBase() const;
  bool supportsDeferredGrayscaleBase() const;
  bool displayGrayscaleBaseAsync(HalDisplay::RefreshMode fallback) const;
  void copyGrayscalePlanes(const uint8_t* lsb, const uint8_t* msb) const;
  // Repaint a logical rectangle. Grayscale pages require a driver that can preserve the rest of the image.
  bool canUpdateGrayscaleWindow() const;
  bool displayWindow(int x, int y, int width, int height, bool preserveGrayscale) const;
  bool supportsBoundedMonochromeWindow() const;
  void invertScreen() const;
  void invertRect(int x, int y, int width, int height) const;
  void clearScreen(uint8_t color = 0xFF) const;
  // The insets rotated to the current orientation, in the caller's units.
  void getOrientedViewableTRBL(int* outTop, int* outRight, int* outBottom, int* outLeft) const;
  // ScreenInsets are stored in the UI's (logical) units on every board: themes
  // and the calibration screen add them to layout coordinates as they are.
  const ScreenInsets& getViewableInsets() const { return viewableInsets; }
  void setViewableInsets(const ScreenInsets& insets) {
    if (insets.valid()) viewableInsets = insets;
  }

  void beginStripTarget(uint8_t* scratch, int stripY0, int stripRows) const;
#if defined(BOARD_HAS_PSRAM) || (defined(FREEINK_FB_PSRAM) && FREEINK_FB_PSRAM) || defined(CROSSINK_MEMORY_TEST)
  // Overlay masks only. Images and absolute gray use ordinary strip targets.
  void beginGrayPairTarget(uint8_t* lsb, uint8_t* msb) const;
  bool isGrayPairTargetActive() const { return grayPairMsb_ != nullptr; }
  void drawGrayPairFontPixel(int x, int y, uint8_t coverage) const;
#endif
  void endStripTarget() const;
  bool glyphIntersectsStrip(int x0, int y0, int x1, int y1) const;
  // One immutable page replay, under the renderer's RenderLock. Bounds must not
  // survive font/layout changes or the next page turn. No heap allocation.
  class TextCullingScope {
    const GfxRenderer& renderer_;

   public:
    explicit TextCullingScope(const GfxRenderer& renderer, bool enabled = true);
    ~TextCullingScope();
    TextCullingScope(const TextCullingScope&) = delete;
    TextCullingScope& operator=(const TextCullingScope&) = delete;
  };
  // An AA overlay expects all nonzero edge coverage to have a matching
  // foreground pixel in the B/W base. Standalone monochrome draws instead
  // use the original half-coverage threshold.
  class ScaledGlyphAntialiasScope {
    GfxRenderer& renderer_;
    const bool previous_;

   public:
    explicit ScaledGlyphAntialiasScope(GfxRenderer& renderer, bool enabled)
        : renderer_(renderer), previous_(renderer.scaledGlyphGrayscaleBase_) {
      renderer_.scaledGlyphGrayscaleBase_ = enabled;
    }
    ~ScaledGlyphAntialiasScope() { renderer_.scaledGlyphGrayscaleBase_ = previous_; }
    ScaledGlyphAntialiasScope(const ScaledGlyphAntialiasScope&) = delete;
    ScaledGlyphAntialiasScope& operator=(const ScaledGlyphAntialiasScope&) = delete;
  };
#if !CROSSINK_SCALABLE_FONTS
  class DropCapStrikeScope {
    GfxRenderer& renderer_;
    DropCapStrikeCache* previous_;

   public:
    DropCapStrikeScope(GfxRenderer& renderer, DropCapStrikeCache& cache)
        : renderer_(renderer), previous_(renderer.dropCapStrikes_) {
      renderer_.dropCapStrikes_ = &cache;
    }
    ~DropCapStrikeScope() { renderer_.dropCapStrikes_ = previous_; }
    DropCapStrikeScope(const DropCapStrikeScope&) = delete;
    DropCapStrikeScope& operator=(const DropCapStrikeScope&) = delete;
  };
#endif
  uint64_t textCullGeneration() const { return _stripActive ? textCullGeneration_ : 0; }
  void beginTextBounds(int* bounds) const;
  void endTextBounds() const;
  void recordTextBounds(int x0, int y0, int x1, int y1) const;
  bool isStripTargetActive() const { return _stripActive; }
  uint8_t* getWriteTarget() const { return _stripActive ? _stripBuf : frameBuffer; }
  int getWriteOriginY() const { return _stripActive ? _stripY0 : 0; }
  int getWriteRows() const { return _stripActive ? _stripRows : panelHeight; }

  // Drawing
  bool isPixelBlack(int x, int y) const;
  bool hasBlackPixels(int x, int y, int width, int height) const;
  void drawPixel(int x, int y, bool state = true) const;
  // Unscaled glyphs share one clipped, orientation-aware rasterizer.
  void drawGlyphBitmap(const uint8_t* bitmap, int width, int height, const glyphBitmap::Frame& frame, bool twoBit,
                       RenderMode mode, bool state) const;
  void drawLine(int x1, int y1, int x2, int y2, bool state = true) const;
  void drawLine(int x1, int y1, int x2, int y2, int lineWidth, bool state) const;
  void drawArc(int maxRadius, int cx, int cy, int xDir, int yDir, int lineWidth, bool state) const;
  void drawRect(int x, int y, int width, int height, bool state = true) const;
  void drawRect(int x, int y, int width, int height, int lineWidth, bool state) const;
  void drawRoundedRect(int x, int y, int width, int height, int lineWidth, int cornerRadius, bool state) const;
  void drawRoundedRect(int x, int y, int width, int height, int lineWidth, int cornerRadius, bool roundTopLeft,
                       bool roundTopRight, bool roundBottomLeft, bool roundBottomRight, bool state) const;
  void maskRoundedRectOutsideCorners(int x, int y, int width, int height, int radius, Color color = Color::White) const;
  void fillRect(int x, int y, int width, int height, bool state = true) const;
  void fillRectDither(int x, int y, int width, int height, Color color) const;
  void fillRoundedRect(int x, int y, int width, int height, int cornerRadius, Color color) const;
  void fillRoundedRect(int x, int y, int width, int height, int cornerRadius, bool roundTopLeft, bool roundTopRight,
                       bool roundBottomLeft, bool roundBottomRight, Color color) const;
  void drawImage(const uint8_t bitmap[], int x, int y, int width, int height) const;
  void drawImageInverted(const uint8_t bitmap[], int x, int y, int width, int height) const;
  void drawIcon(const uint8_t bitmap[], int x, int y, int size) const;
  void drawIcon(const uint8_t bitmap[], int x, int y, int width, int height) const;
  void drawIconInverted(const uint8_t bitmap[], int x, int y, int size) const;
  void drawIconInverted(const uint8_t bitmap[], int x, int y, int width, int height) const;
#if CROSSPOINT_HIRES_UI_ICONS
  // Under a UI scale, the icon calls above and drawMask draw a square icon's
  // hi-res artwork when the table has it. The table must outlive the renderer.
  void setHiResIcons(const HiResIcon* icons, size_t count) {
    hiResIcons_ = icons;
    hiResIconCount_ = count;
  }
#endif
#if CROSSPOINT_GRAY_UI
  // Draw a 1-bit mask (row-major, MSB first, natural orientation) scaled to
  // width x height at (x, y). `inkIsZero` says which bit value is ink; black
  // false draws the ink white. Scaling is bilinear, so curves and diagonals
  // stay even at the board's UI scale.
  void drawMask(const uint8_t* bits, int srcWidth, int srcHeight, bool inkIsZero, int x, int y, int width, int height,
                bool black = true) const;
#endif
  // Board UI scale (BoardProfile::uiScale). While active, every public draw
  // and measure call takes and returns logical coordinates, multiplied by the
  // scale on the way to the panel; glyphs, icons and bitmaps are drawn at
  // physical resolution. 1.0 (every board but the dense ones) is the identity.
  // Always in panel pixels, scale or not: the strip target and text-bounds
  // rows, getDisplayWidth()/getDisplayHeight(), and glyph metrics read from
  // getFontMap().
  float uiScale() const { return uiScale_; }
  // Converts a rect in the caller's units to physical pixels (unchanged when
  // no UI scale is active).
  void physicalRect(int& x, int& y, int& width, int& height) const {
    if (uiScaleActive()) spRect(x, y, width, height);
  }
  // While alive, drawing calls made by this task take and return physical
  // pixels. Scaled public calls use it so their implementation is not scaled
  // again; callers use it for content that already is panel pixels: book
  // images, XTC pages, sleep and BMP images.
  struct PhysicalScope {
#if GFX_RENDERER_UI_SCALE
    bool previous;
    explicit PhysicalScope(const GfxRenderer&) : previous(physicalScope_) { physicalScope_ = true; }
    ~PhysicalScope() { physicalScope_ = previous; }
#else
    // Nothing to switch: the build has no UI scale.
    explicit PhysicalScope(const GfxRenderer&) {}
    ~PhysicalScope() {}
#endif
    PhysicalScope(const PhysicalScope&) = delete;
    PhysicalScope& operator=(const PhysicalScope&) = delete;
  };
  // The reverse, for a piece of interface drawn from inside a PhysicalScope: a
  // label over a picture. While alive, this task's calls take logical units
  // again where the board has a UI scale.
  struct LogicalScope {
#if GFX_RENDERER_UI_SCALE
    bool previous;
    explicit LogicalScope(const GfxRenderer&) : previous(physicalScope_) { physicalScope_ = false; }
    ~LogicalScope() { physicalScope_ = previous; }
#else
    explicit LogicalScope(const GfxRenderer&) {}
    ~LogicalScope() {}
#endif
    LogicalScope(const LogicalScope&) = delete;
    LogicalScope& operator=(const LogicalScope&) = delete;
  };
  // A rectangle of the 1-bit frame buffer, in physical pixels of the current
  // orientation, that displayGray16Bitmap() copies over the picture as black
  // and white.
  struct Gray16Overlay {
    int x = 0, y = 0, width = 0, height = 0;
  };
  // A bitmap's size in the caller's units: its pixels are physical, so under
  // UI scale it covers fewer logical units.
  int bitmapWidth(const Bitmap& bitmap) const { return uiScaleActive() ? lp(bitmap.getWidth()) : bitmap.getWidth(); }
  int bitmapHeight(const Bitmap& bitmap) const { return uiScaleActive() ? lp(bitmap.getHeight()) : bitmap.getHeight(); }
  // monochromeMask draws nonwhite pixels as black without changing the active
  // grayscale session; white pixels remain transparent.
  bool drawBitmap(const Bitmap& bitmap, int x, int y, int maxWidth, int maxHeight, float cropX = 0, float cropY = 0,
                  bool monochromeMask = false) const;
  bool drawBitmap1Bit(const Bitmap& bitmap, int x, int y, int maxWidth, int maxHeight) const;
#if defined(FREEINK_DEVICE_X4PRO) && FREEINK_DEVICE_X4PRO && !defined(SIMULATOR)
  // Keep the reader's logical black-on-white drawing convention while an
  // absolute image pass submits a physical dark frame to the display.
  class DarkImageFrameScope {
   public:
    explicit DarkImageFrameScope(GfxRenderer& renderer) : renderer(renderer) {}
    ~DarkImageFrameScope() { end(); }
    DarkImageFrameScope(const DarkImageFrameScope&) = delete;
    DarkImageFrameScope& operator=(const DarkImageFrameScope&) = delete;
    bool begin();
    void setPhysical(bool physical);
    void end();

   private:
    GfxRenderer& renderer;
    bool active = false;
    bool physical = false;
  };
#endif
  // Counter-invert content images in the logical framebuffer so output-level
  // Dark Mode leaves their original polarity unchanged.
  void preserveImagePolarity(int x, int y, int width, int height) const;
  bool isDisplayInverted() const { return display.isInverted(); }
  enum class RefreshContent { Ui, Text, TwoToneText, Image };
  void setReaderRefresh(RefreshContent content) const;
  // One-shot: the next fast frame sweeps across the screen like a turning
  // page, right to left for a forward turn in the current orientation. Call it
  // right before the page's display call. Does nothing on a panel without a
  // wipe.
  void requestPageTurnWipe(bool forward) const;
  // A page drawn ahead (three whole panel buffers: the black-and-white frame
  // and the two anti-aliasing planes) handed to the panel driver, which works
  // out now what it otherwise works out between a page turn and the first
  // change on the screen. `forWipe`: the page will be shown with
  // requestPageTurnWipe(). `stop` is asked often and ends the work when it
  // returns true. True when the driver has the frame ready. Always false on a
  // panel driver without this.
  bool prepareNextFrame(const uint8_t* bw, const uint8_t* lsb, const uint8_t* msb, bool forWipe,
                        bool (*stop)(void* context), void* context) const;
  // Shows the frame buffer through the frame prepareNextFrame() prepared, in
  // place of displayGrayscaleBase(FAST_REFRESH), copyGrayscalePlanes() and
  // displayGrayBuffer(). The frame buffer may differ from the prepared frame
  // (a status bar drawn since); the planes are the prepared ones. False, with
  // nothing drawn, when there is no prepared frame to use.
  bool displayPreparedFrame() const;
  // A frame follows within a few tens of milliseconds: lets the panel driver
  // start what it needs before it can drive the panel.
  void expectFrame() const;
  bool supportsTextGrayscale() const;
  bool combinesGrayscaleBase() const;
  bool displayRetainedGrayscaleOverlay(int x, int y, int width, int height, bool restore = false) const;
  // Trapezoidal blit used by Flow/iPod-style carousels. Fits the bitmap into a
  // bounding box of width `w` and height `max(hL, hR)` whose top-left is (x, y).
  void drawPerspectiveBitmap(const Bitmap& bitmap, int x, int y, int w, int hL, int hR) const;
  void fillPolygon(const int* xPoints, const int* yPoints, int numPoints, bool state = true) const;
  // Snapshot / restore a screen-coordinate framebuffer region. The renderer
  // byte-aligns the panel-memory rectangle internally, so callers must pass the
  // same rectangle to restore the saved pixels.
  size_t readFramebufferRegion(uint16_t x, uint16_t y, uint16_t w, uint16_t h, uint8_t* dst, size_t dstCapacity) const;
  void writeFramebufferRegion(uint16_t x, uint16_t y, uint16_t w, uint16_t h, const uint8_t* src);

  // Text
  struct TextVerticalBounds {
    int top = 0;
    int bottom = 0;
    void include(int y, int height) {
      if (height <= 0) return;
      if (top == bottom) {
        top = y;
        bottom = y + height;
      } else {
        if (y < top) top = y;
        if (y + height > bottom) bottom = y + height;
      }
    }
  };

 private:
  // One entry for the last regular face. Font registration changes run with readers quiesced.
  mutable std::mutex ruledFontMutex_;
  mutable bool ruledFontCached_ = false;
  struct LetterInk {
    uint8_t encodedTop = 0;  // Zero is empty, 1..255 encodes -127..127.
    uint8_t height = 0;
  };
  mutable std::array<LetterInk, 95> latinLetters_{};
  void selectRuledFont(int fontId) const;
  mutable bool latinBodyValid_ = false;
  mutable int ruledFontId_ = 0;
  mutable TextVerticalBounds latinBody_{}, latinExtent_{};
  TextVerticalBounds lpBounds(TextVerticalBounds bounds) const;
  void drawOrMeasureText(int fontId, int x, int y, const char* text, bool black, EpdFontFamily::Style style,
                         BidiUtils::BidiBaseDir baseDir, int8_t spacing, TextVerticalBounds* bounds,
                         const char* display, LetterInk* letters = nullptr) const;

 public:
  // Regular ascender-to-baseline band and ordinary ink extents, relative to the text origin.
  bool getLatinBodyBounds(int fontId, TextVerticalBounds& body, TextVerticalBounds& extent) const;
  // Visible glyph bounds relative to the y coordinate passed to drawText().
  TextVerticalBounds getTextVerticalBounds(int fontId, const char* text,
                                           EpdFontFamily::Style style = EpdFontFamily::REGULAR,
                                           BidiUtils::BidiBaseDir baseDir = BidiUtils::BidiBaseDir::AUTO,
                                           int8_t spacing = 0, const char* display = nullptr) const;
  int getTextWidth(int fontId, const char* text, EpdFontFamily::Style style = EpdFontFamily::REGULAR,
                   BidiUtils::BidiBaseDir baseDir = BidiUtils::BidiBaseDir::AUTO, int8_t characterSpacing = 0) const;
  void drawCenteredText(int fontId, int y, const char* text, bool black = true,
                        EpdFontFamily::Style style = EpdFontFamily::REGULAR,
                        BidiUtils::BidiBaseDir baseDir = BidiUtils::BidiBaseDir::AUTO) const;
  void drawText(int fontId, int x, int y, const char* text, bool black = true,
                EpdFontFamily::Style style = EpdFontFamily::REGULAR,
                BidiUtils::BidiBaseDir baseDir = BidiUtils::BidiBaseDir::AUTO, int8_t characterSpacing = 0,
                const char* display = nullptr) const;
  // Guard text/background pixels while a table cell is rendered. The guard is
  // intentionally single-level and scoped by the caller; nested use is a
  // programming error caught in debug builds.
  void beginTextClip(int x, int y, int width, int height) const;
  void endTextClip() const;
  int getSpaceWidth(int fontId, EpdFontFamily::Style style = EpdFontFamily::REGULAR) const;
  /// Returns the total inter-word advance: fp4::toPixel(spaceAdvance + kern(leftCp,' ') + kern(' ',rightCp)).
  /// Using a single snap avoids the +/-1 px rounding error that arises when space advance and kern are
  /// snapped separately and then added as integers.
  int getSpaceAdvance(int fontId, uint32_t leftCp, uint32_t rightCp, EpdFontFamily::Style style) const;
  /// Returns the kerning adjustment between two adjacent codepoints.
  int getKerning(int fontId, uint32_t leftCp, uint32_t rightCp, EpdFontFamily::Style style,
                 int8_t characterSpacing = 0) const;
  /// Returns the rendered advance of \p text. When \p followingCp is supplied,
  /// includes its kerning with the final glyph in the same fixed-point rounding
  /// step that drawText() uses, without drawing or consuming that codepoint.
  class ShapingMemoScope {
    bool enabled_;

   public:
    explicit ShapingMemoScope(bool enabled);
    ~ShapingMemoScope();
    ShapingMemoScope(const ShapingMemoScope&) = delete;
    ShapingMemoScope& operator=(const ShapingMemoScope&) = delete;
  };
  bool resolveForDisplay(int fontId, const char* text, EpdFontFamily::Style style, BidiUtils::BidiBaseDir dir,
                         std::string& out) const;
  int getTextAdvanceX(int fontId, const char* text, EpdFontFamily::Style style, uint32_t followingCp = 0,
                      int8_t characterSpacing = 0, const char* display = nullptr) const;
  bool getCodepointMetrics(int fontId, uint32_t cp, EpdFontFamily::Style style, int32_t& advanceFP, int& top) const;
  int drawScaledCodepoint(int fontId, uint32_t cp, EpdFontFamily::Style style, int x, int baselineY, int scale256,
                          bool pixelState = true) const;
  int getFontAscenderSize(int fontId) const;
  int getLineHeight(int fontId) const;
  // Zero means the font has no reader point-size registration.
  uint8_t getFontPointSize(int fontId) const;
  int getFontIdForSize(int fontId, uint8_t points) const;
  void setBookFontResolver(void* context, int (*resolve)(void*, uint32_t, uint8_t, int),
                           uint32_t (*usage)(void*) = nullptr, uint32_t (*loaded)(void*) = nullptr,
                           uint32_t (*signature)(void*, uint32_t) = nullptr,
                           bool (*restore)(void*, uint32_t, uint32_t, uint32_t) = nullptr) {
    bookFontContext_ = context;
    bookFontResolver_ = resolve;
    bookFontUsage_ = usage;
    bookFontLoaded_ = loaded;
    bookFontSignature_ = signature;
    bookFontRestore_ = restore;
  }
  uint32_t bookFontUsage() const { return bookFontUsage_ ? bookFontUsage_(bookFontContext_) : 0; }
  uint32_t bookFontLoaded() const { return bookFontLoaded_ ? bookFontLoaded_(bookFontContext_) : 0; }
  uint32_t bookFontSignature(uint32_t mask) const {
    return bookFontSignature_ ? bookFontSignature_(bookFontContext_, mask) : 0;
  }
  bool restoreBookFonts(uint32_t mask, uint32_t loaded, uint32_t signature) const {
    return bookFontRestore_ ? bookFontRestore_(bookFontContext_, mask, loaded, signature)
                            : mask == 0 && loaded == 0 && signature == 0;
  }
  int resolveBookFont(int readerFontId, uint32_t family, uint8_t points = 0) const {
    if (!points) points = getFontPointSize(readerFontId);
    const int fallbackId = getFontIdForSize(readerFontId, points);
    const int id = family && bookFontResolver_ ? bookFontResolver_(bookFontContext_, family, points, fallbackId) : 0;
    return id ? id : fallbackId;
  }
  std::string truncatedText(int fontId, const char* text, int maxWidth,
                            EpdFontFamily::Style style = EpdFontFamily::REGULAR) const;
  /// Word-wrap \p text into at most \p maxLines lines, each no wider than
  /// \p maxWidth pixels. Overflowing words and excess lines are UTF-8-safely
  /// truncated with an ellipsis (U+2026).
  std::vector<std::string> wrappedText(int fontId, const char* text, int maxWidth, int maxLines,
                                       EpdFontFamily::Style style = EpdFontFamily::REGULAR) const;

  // Helper for drawing rotated text (90 degrees clockwise, for side buttons)
  void drawTextRotated90CW(int fontId, int x, int y, const char* text, bool black = true,
                           EpdFontFamily::Style style = EpdFontFamily::REGULAR) const;
  int getTextHeight(int fontId) const;

#if CROSSPOINT_GRAY_UI
  // Gray frame: between begin and end, drawing goes to the framebuffer as
  // usual and each pixel's real level is recorded beside it: the coverage of
  // glyph, icon and corner edges, a flat level for the dither colors, and the
  // gray copy of cover thumbnails. displayBuffer() and displayBufferAsync()
  // then show the two together as a 16-level image instead of the B/W frame.
  // begin returns false when the panel takes no 16-level image or the buffers
  // cannot be allocated.
  bool beginGrayFrame() const;
  void endGrayFrame() const { grayFrameActive_ = false; }
  bool isGrayFrame() const { return grayFrameActive_; }
  // Show a still picture in the panel's 16 levels, placed as drawBitmap()
  // places it, in one clean frame of the panel's own table (smooth levels; a
  // still does not mind that they pass through black). The levels come from
  // the bitmap itself when it has 8 or more bits per pixel, else from the
  // 8-bit gray copy stored after it. False, with nothing shown, when there is
  // neither or the panel takes no 16-level image; the bitmap's read position
  // is then undefined (rewindToData() before drawing it another way).
  // `overlay`, when given, is a part of the frame buffer drawn over the
  // picture: black stays black, everything else is white.
  bool displayGray16Bitmap(const Bitmap& bitmap, int x, int y, int maxWidth, int maxHeight, float cropX = 0,
                           float cropY = 0, const Gray16Overlay* overlay = nullptr) const;
#else
  static bool isGrayFrame() { return false; }
#endif

  // Grayscale functions
  void setRenderMode(RenderMode mode);
  bool grayPlanesAreAbsolute() const { return absoluteGrayPlanes; }
  bool supportsAbsoluteGrayscale() const;
  bool displayAbsoluteGrayscaleBase(HalDisplay::RefreshMode fallback = HalDisplay::HALF_REFRESH) const;
  // Direct grayscale folds the B/W base into the grayscale pass
  // (GrayscaleBase::Combined) instead of pushing a separate base refresh first.
  // It encodes complete planes just like Absolute, and every panel driver that
  // reports Direct also reports Absolute, so Direct is only ever an upgrade.
  // The GrayscaleMode enum stays out of this header: the simulator's HalDisplay
  // does not define it.
  bool supportsDirectGrayscale() const;
  bool displayDirectGrayscaleBase(HalDisplay::RefreshMode fallback = HalDisplay::HALF_REFRESH) const;
  RenderMode getRenderMode() const { return renderMode; }
  uint8_t getTextDarkness() const { return textDarkness_; }

  // Scope reader-only drawing, including all grayscale replays. Restores on
  // every return path so menus and other activities keep their normal text.
  class TextDarknessScope {
   public:
    TextDarknessScope(GfxRenderer& renderer, uint8_t level) : renderer_(renderer), previous_(renderer.textDarkness_) {
      renderer_.textDarkness_ = level <= 2 ? level : 0;
    }
    ~TextDarknessScope() { renderer_.textDarkness_ = previous_; }
    TextDarknessScope(const TextDarknessScope&) = delete;
    TextDarknessScope& operator=(const TextDarknessScope&) = delete;

   private:
    GfxRenderer& renderer_;
    uint8_t previous_;
  };
  // Grayscale preconditioning settle pass (no-op on X4). The rect overload
  // takes the gray region in LOGICAL screen coordinates and rotates it to the
  // panel; the no-arg overload settles the full frame. Call after the BW base
  // frame is displayed and before the grayscale planes are written.
  void preconditionGrayscale() const;
  void preconditionGrayscale(int x, int y, int w, int h) const;
  // Display the framebuffer as the base frame for a grayscale overlay that
  // follows (X3: OEM differential base waveform; others: plain display with
  // `fallback`).
  void displayGrayscaleBase(HalDisplay::RefreshMode fallback = HalDisplay::HALF_REFRESH,
                            bool turnOffScreen = false) const;
  void copyGrayscaleLsbBuffers() const;
  void copyGrayscaleMsbBuffers() const;
  void displayGrayBuffer(bool turnOffScreen = false) const;
  void writeGrayscalePlaneStrip(bool lsbPlane, const uint8_t* scratch, int yStart, int numRows) const;
  bool shouldSkipImageBlanking() const;
  bool supportsStripGrayscale() const;
  bool storeBwBuffer();    // Returns true if buffer was stored successfully
  void restoreBwBuffer();  // Restore and free the stored buffer
#ifdef CROSSINK_GFX_BUFFER_DIAGNOSTICS
  const BwBufferSnapshotStats& getBwBufferSnapshotStats() const { return bwBufferSnapshotStats_; }
#endif
  void cleanupGrayscaleWithFrameBuffer() const;

  // Font helpers
  const uint8_t* getGlyphBitmap(const EpdFontFamily::GlyphData& resolved) const;

  // Lend the 48 KB framebuffer's bytes to a memory-hungry phase (chapter
  // builds) WITHOUT freeing the allocation, so it never moves and repeated
  // loans cannot fragment the heap. Between release and restore NOTHING may
  // draw or display — the panel keeps showing its last refreshed image. The
  // lent bytes are published via buildscratch::claim() for consumers like
  // InflateStream. restore returns the buffer white, so the caller must
  // redraw the full screen; it cannot fail (no allocation involved).
  void releaseFrameBufferForBuild();
  bool restoreFrameBufferAfterBuild();
  bool hasFrameBuffer() const { return frameBuffer != nullptr; }
  // RenderLock protects the counter. Every loan returns blank storage, so
  // incremental callers compare it to detect destruction of the visible page.
  uint32_t frameBufferLoanCount() const { return frameBufferLoans; }

  // RAII form of the loan above, for blocking build regions with early-return
  // error paths: restores on scope exit (or explicitly via end()). Display the
  // popup/screen the panel should hold BEFORE constructing one. Constructing
  // while the framebuffer is already lent yields an inert loan (nesting-safe).
  class FrameBufferLoan {
   public:
    explicit FrameBufferLoan(GfxRenderer& renderer);
    ~FrameBufferLoan() { end(); }
    void end();
    FrameBufferLoan(const FrameBufferLoan&) = delete;
    FrameBufferLoan& operator=(const FrameBufferLoan&) = delete;

   private:
    GfxRenderer& renderer_;
    bool active_ = false;
  };

  // Low level functions
  uint8_t* getFrameBuffer() const;
  size_t getBufferSize() const;
  uint16_t getDisplayWidth() const { return panelWidth; }
  uint16_t getDisplayHeight() const { return panelHeight; }
  uint16_t getDisplayWidthBytes() const { return panelWidthBytes; }

  // Region cache: take a logical (orientation-aware) rect, hit the framebuffer
  // bytes that the rect can have touched, and pump them in or out of a caller-
  // supplied buffer. Used by HomeActivity to snapshot just the cover tile
  // (~16 KB in Portrait) instead of cloning the entire 48 KB framebuffer.
  //
  // getRegionByteSize: required buffer length for the rect at current orientation.
  // copyRegionToBuffer / copyBufferToRegion: false if `bufSize` is smaller than that.
  size_t getRegionByteSize(int logicalX, int logicalY, int logicalW, int logicalH) const;
  bool copyRegionToBuffer(int logicalX, int logicalY, int logicalW, int logicalH, uint8_t* buf, size_t bufSize) const;
  bool copyBufferToRegion(int logicalX, int logicalY, int logicalW, int logicalH, const uint8_t* buf,
                          size_t bufSize) const;
};
