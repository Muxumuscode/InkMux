#pragma once
#include <Arduino.h>
#include <EInkDisplay.h>
#ifndef SIMULATOR
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#endif

// Gray UI: screens that ask for it are drawn as a 16-level image, with
// anti-aliased text, icons and corners and flat grays, on panels that take
// one. Compiled only where the board has one and the SDK provides the call.
#ifndef CROSSPOINT_GRAY_UI
#if defined(FREEINK_HAS_GRAY16) && FREEINK_DEVICE_METALIO_EINK4_PLUS
#define CROSSPOINT_GRAY_UI 1
#else
#define CROSSPOINT_GRAY_UI 0
#endif
#endif

// What a gray UI frame carries. 0 (the default here): only two edge levels, on
// glyph, icon and corner edges, with dithered fills and 1-bit covers. This is
// the mode CrossPoint's branch judged on the Metalio E-Ink4-Plus. 1: all 16
// levels, with flat gray fills and gray cover thumbnails. Its table gives an
// even, smooth ramp, but a smooth gray is reached by way of black, and with
// whole areas doing that CrossPoint found the screen changes bad on the
// device. CrossInk's metalio_eink4_plus environment sets 1 in platformio.ini:
// the gray covers were preferred on the reader it runs on.
#ifndef CROSSPOINT_GRAY_UI_FULL_TONE
#define CROSSPOINT_GRAY_UI_FULL_TONE 0
#endif
#if !CROSSPOINT_GRAY_UI
#undef CROSSPOINT_GRAY_UI_FULL_TONE
#define CROSSPOINT_GRAY_UI_FULL_TONE 0
#endif

// Hi-res UI icons: a board with a UI scale draws an icon from artwork made at
// twice its drawn size instead of enlarging the 1x icon. Compiled only for
// the board that ships that artwork (src/components/icons/hiResIcons.h).
#ifndef CROSSPOINT_HIRES_UI_ICONS
#if FREEINK_DEVICE_METALIO_EINK4_PLUS
#define CROSSPOINT_HIRES_UI_ICONS 1
#else
#define CROSSPOINT_HIRES_UI_ICONS 0
#endif
#endif

// Serial commands for calibrating 16-level drawing on the glass
// (src/util/Gray16Tuning.h). A development tool: off unless the build asks.
#ifndef CROSSPOINT_GRAY16_TUNING
#define CROSSPOINT_GRAY16_TUNING 0
#endif
#if !CROSSPOINT_GRAY_UI
#undef CROSSPOINT_GRAY16_TUNING
#define CROSSPOINT_GRAY16_TUNING 0
#endif

class HalDisplay {
 public:
  using GrayscaleMode = freeink::GrayscaleMode;
  using GrayscaleCapabilities = freeink::GrayscaleCapabilities;
  using GrayscaleBase = freeink::GrayscaleBase;
  GrayscaleCapabilities grayscaleCapabilities(GrayscaleMode mode = GrayscaleMode::Overlay) const;
  // Constructor with pin configuration
  HalDisplay();

  // Destructor
  ~HalDisplay();

  // Refresh modes
  enum RefreshMode {
    FULL_REFRESH,  // Full refresh with complete waveform
    HALF_REFRESH,  // Half refresh (1720ms) - balanced quality and speed
    FAST_REFRESH   // Fast refresh using custom LUT
  };

  bool displayGrayscaleBase(GrayscaleMode mode, RefreshMode fallback, bool turnOffScreen = false);

  // Pass seamless=true on any path where the panel already shows the
  // content it should after begin() returns (silent reboot's popup,
  // sleep-wake with a restored buffer). Skips the wakeup-gated
  // requestResync() and defuses the SDK's X3 _x3InitialFullSyncsRemaining
  // counter; otherwise the first two paints get promoted to FULL
  // (~770ms each on X3).
  void begin(bool seamless = false);
  // Starts hardware initialization on SDMMC S3 boards; begin() joins it before
  // applying wake policy. SPI boards keep their existing synchronous path.
  void startBegin();

  // Selected SDK driver identity; nullptr before display initialization.
  const char* getControllerName() const;
  const char* getPanelName() const;
#if FREEINK_DEVICE_EEGO_A4
  // Returns the saved median VCOM, or zero when the previous value was kept.
  uint8_t calibrateVcom();
#endif

  // Display dimensions
  static constexpr uint16_t DISPLAY_WIDTH = EInkDisplay::DISPLAY_WIDTH;
  static constexpr uint16_t DISPLAY_HEIGHT = EInkDisplay::DISPLAY_HEIGHT;
  static constexpr uint16_t DISPLAY_WIDTH_BYTES = DISPLAY_WIDTH / 8;
  static constexpr uint32_t BUFFER_SIZE = DISPLAY_WIDTH_BYTES * DISPLAY_HEIGHT;

  // Frame buffer operations
  void clearScreen(uint8_t color = 0xFF) const;
  void drawImage(const uint8_t* imageData, uint16_t x, uint16_t y, uint16_t w, uint16_t h,
                 bool fromProgmem = false) const;
  void drawImageTransparent(const uint8_t* imageData, uint16_t x, uint16_t y, uint16_t w, uint16_t h,
                            bool fromProgmem = false) const;

  void displayBuffer(RefreshMode mode = RefreshMode::FAST_REFRESH, bool turnOffScreen = false);
  void displayWindow(uint16_t x, uint16_t y, uint16_t width, uint16_t height, bool turnOffScreen);
  // True only on the pinned SDK driver that bounds the monochrome waveform's scan.
  bool supportsBoundedMonochromeWindow() const;
  bool canUpdateGrayscaleWindow() const;
  bool displayGrayscaleWindow(uint16_t x, uint16_t y, uint16_t width, uint16_t height);
  // Persistently invert panel output while leaving framebuffer drawing in its
  // normal logical colors.
  void setInverted(bool inverted);
  // Called under RenderLock around book-page presentation, including its AA pass.
  void setReaderRefresh(bool reading);
  // Short-lived eligibility, not a request to reset the driver or skip resync.
  bool hasPlainUiBaselineForReaderEntry();
  void setOverlayFullTone(bool fullTone);
#if FREEINK_DEVICE_METALIO_EINK4_PLUS
  // One-shot: the next fast frame appears as a sweep across the panel instead
  // of everywhere at once. The direction is in frame-buffer coordinates, not
  // the renderer's; GfxRenderer::requestPageTurnWipe() does the mapping. Only
  // this board's panel driver has a wipe, and the simulator's HAL has no such
  // call, so it is compiled for this board alone.
  using WipeDirection = EInkDisplay::WipeDirection;
  void setNextFrameWipe(WipeDirection direction) { einkDisplay.setNextFrameWipe(direction); }
  // The next frame handed to the panel driver ahead of time, so that showing
  // it has nothing left to work out: `bw` as the frame buffer will hold it,
  // `lsb` and `msb` its anti-aliasing planes. `stop` ends the work early.
  // True when the driver has the frame ready for displayPreparedFrame().
  bool prepareNextFrame(const uint8_t* bw, const uint8_t* lsb, const uint8_t* msb, bool forWipe,
                        bool (*stop)(void* context), void* context) {
    return einkDisplay.prepareNextFrame(bw, lsb, msb, forWipe, stop, context);
  }
  // Shows the frame buffer through that prepared frame. The frame buffer may
  // differ from `bw` (the status bar); the planes are the prepared ones.
  // False, with nothing drawn, when the driver has no prepared frame to use.
  bool displayPreparedFrame();
  // A frame follows shortly: the panel's supply starts to come up now.
  void expectFrame() { einkDisplay.expectFrame(); }
#endif
  bool displayRetainedGrayscaleOverlay(uint16_t x, uint16_t y, uint16_t width, uint16_t height, bool restore);
  // Restore the controller's old-image plane from the saved Quick Resume frame.
  // Returns false when the SDK or panel cannot support a differential first paint.
  bool restoreVisibleFrame();
  // Non-blocking refresh (shadow-free): starts the panel waveform and returns
  // while the panel refreshes on its own. The framebuffer must stay untouched
  // until waitRefreshComplete(), and the caller must rebuild the differential
  // baseline before the next differential update (the tiled grayscale cleanup
  // does). Panels without deferral fall back to a blocking refresh.
  void displayBufferAsync(RefreshMode mode = RefreshMode::FAST_REFRESH);
  // Block until a pending deferred refresh completes (no-op when none is).
  void waitRefreshComplete();
#if FREEINK_DEVICE_PICCO
  void powerOffBetweenFrames();
#endif
  // True when displayBufferAsync() genuinely overlaps (panel driver defers);
  // false where it falls back to a blocking refresh.
  bool supportsAsyncRefresh() const;
  // True when the normal async refresh is equivalent to the panel's grayscale
  // base pass. X3 has a dedicated grayscale waveform and must stay blocking.
  bool supportsAsyncGrayscaleBase() const;
  bool supportsDeferredGrayscaleBase() const;
  bool displayGrayscaleBaseAsync(RefreshMode fallback);
  void refreshDisplay(RefreshMode mode = RefreshMode::FAST_REFRESH, bool turnOffScreen = false);
  bool isInverted() const;

  // Power management
  void deepSleep();
  // Caller holds RenderLock; parks the controller without changing device sleep or frontlight.
  void controllerIdle();

  // Access to frame buffer
  uint8_t* getFrameBuffer() const;

  // Lend the framebuffer's ~48 KB STORAGE to a memory-hungry phase (chapter
  // builds) without freeing it: the allocation never moves, so repeated loans
  // cannot fragment the heap (free+realloc measurably did). No display calls
  // between lend and return; the panel keeps its last refreshed image. The
  // buffer comes back white — redraw fully. Returns nullptr if already lent.
  uint8_t* lendFrameBufferStorage(uint32_t* sizeOut);
  void returnFrameBufferStorage();

  // X3 grayscale preconditioning (OEM "AA-pre-BW(mid)" settle pass), windowed
  // to the gray region in physical panel coordinates (no-arg = full frame).
  // Call after the BW base frame is displayed and before the grayscale planes
  // are written; no-op on X4. See EInkDisplay::preconditionGrayscale.
  void preconditionGrayscale();
  void preconditionGrayscale(uint16_t x, uint16_t y, uint16_t w, uint16_t h);

  // Display the framebuffer as the base frame for a grayscale overlay that
  // follows. X3 uses the OEM differential base waveform ("AA-pre-BW(mid)");
  // other panels display normally with `fallback` mode (previous behavior).
  // Forces the same X3 resync that displayBuffer(HALF)/displayBuffer(FULL) do
  // whenever `fallback` isn't FAST_REFRESH, so a HALF/FULL caller gets a clean
  // base instead of ghosting through the differential waveform.
  void displayGrayscaleBase(RefreshMode fallback = HALF_REFRESH, bool turnOffScreen = false);

  void copyGrayscaleBuffers(const uint8_t* lsbBuffer, const uint8_t* msbBuffer);
  void copyGrayscaleLsbBuffers(const uint8_t* lsbBuffer);
  void copyGrayscaleMsbBuffers(const uint8_t* msbBuffer);
  void cleanupGrayscaleBuffers(const uint8_t* bwBuffer);

  void displayGrayBuffer(bool turnOffScreen = false);

  // Tiled grayscale: stream one band of a plane (lsbPlane selects LSB/MSB RAM)
  // straight to the controller; supportsStripGrayscale() gates the path. See
  // EInkDisplay::writeGrayscalePlaneStrip.
  void writeGrayscalePlaneStrip(bool lsbPlane, const uint8_t* rows, uint16_t yStart, uint16_t numRows);
  // Firmware policy for the reader's extra white-image refresh.
  bool shouldSkipImageBlanking() const;
  bool supportsStripGrayscale() const;

#if CROSSPOINT_GRAY_UI
  // 16-level image: 4 bpp, 0 = white .. 15 = darkest, left pixel in the high
  // nibble, getDisplayWidth() / 2 bytes per panel row. fast drives only the
  // pixels that change.
  bool supportsGray16Image() const { return einkDisplay.supportsGray16Image(); }
  // Holds the bus lock for the frame, as displayBuffer() does.
  bool displayGray16Image(const uint8_t* levels, bool fast);
#endif
#if CROSSPOINT_GRAY_UI
  // Three numbers per level (0 = white .. 15 = darkest) that say how the panel
  // drives it; nullptr returns to the built-in levels. See the SDK's driver
  // for their meaning.
  bool setGray16Levels(const uint8_t (*paths)[3]) { return einkDisplay.setGray16Levels(paths); }
  bool getGray16Levels(uint8_t (*paths)[3]) const { return einkDisplay.getGray16Levels(paths); }
#endif

  // Runtime geometry passthrough
  uint16_t getDisplayWidth() const;
  uint16_t getDisplayHeight() const;
  uint16_t getDisplayWidthBytes() const;
  uint32_t getBufferSize() const;

 private:
  void beginHardware();
  bool hardwareReady = false;
#if defined(FREEINK_DEVICE_X4PRO) && FREEINK_DEVICE_X4PRO && !defined(SIMULATOR)
  bool lastPaintWasPlainUi = false;
  bool readerRefresh = false;
#endif
  void rejectPlainUiBaseline();
#ifndef SIMULATOR
  StaticSemaphore_t beginDoneStorage{};
  SemaphoreHandle_t beginDone = nullptr;
#endif
  EInkDisplay einkDisplay;
};

extern HalDisplay display;
