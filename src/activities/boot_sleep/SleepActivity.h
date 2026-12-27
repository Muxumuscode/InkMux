#pragma once
#include <string>
#include <utility>

#include "ChargingBookPreparation.h"
#include "activities/Activity.h"
#include "activities/reader/BookReadingStats.h"

class Bitmap;

class SleepActivity final : public Activity {
 public:
  // Runs its own grayscale passes over a full-screen image.
  bool wantsGrayFrame() const override { return false; }
  explicit SleepActivity(GfxRenderer& renderer, MappedInputManager& mappedInput, bool canSnapshotOverlayBackground,
                         std::string currentBookPath = {}, bool fromTimeout = false,
                         GfxRenderer::Orientation sleepPopupOrientation = GfxRenderer::Orientation::Portrait,
                         bool preserveSleepFrame = false)
      : Activity("Sleep", renderer, mappedInput),
        canSnapshotOverlayBackground(canSnapshotOverlayBackground),
        currentBookPath(std::move(currentBookPath)),
        fromTimeout(fromTimeout),
        sleepPopupOrientation(sleepPopupOrientation),
        preserveSleepFrame(preserveSleepFrame) {}
  void onEnter() override;
  void showSleepPopup();
  void skipSleepPopup() { sleepPopupShown = true; }
  void paintSleepScreen();
  bool needsPreparationSnapshot() const;
  void finishChargingScreen(bool showedIndicator) { cleanPreparationFrame = showedIndicator; }
  void setChargingPreparation(ChargingBookPreparation* job) { preparation = job; }
  void discardSavedBackground() {
    quickResumeBackgroundAvailable = false;
    overlayBackgroundAvailable = false;
  }
  void render(RenderLock&&) override {
    if (preparation) preparation->render(renderer, preserveSleepFrame ? nullptr : this);
  }
  // Whether this screen is independent of the outgoing activity's saves.
  bool rendersBeforeExit() const;
  bool hasMonochromeFrame() const { return monochromeFrame; }

 private:
#ifdef SIMULATOR
  friend struct UpstreamFeatureSmokeTest;
#endif
  mutable std::string preparationArtwork;          // Reuse a shuffled image for the final sleep frame.
  ChargingBookPreparation* preparation = nullptr;  // Borrowed only while goToSleep waits.
  // `drawn`, when given, receives the label's box in physical pixels (empty when no label is due).
  void drawIndexingLabel(GfxRenderer::Gray16Overlay* drawn = nullptr) const;
  void displayMonochromeSleepScreen() const;
  void copySleepGrayPlane() const;
  void renderDefaultSleepScreen() const;
  // Current-book info for the "Custom + Reading Strip" mode, loaded once before
  // the image is drawn. The strip spans the screen width from `top`; a zero
  // `height` means no strip (no book yet), so the image gets the full screen.
  struct ReadingStrip {
    int top = 0;
    int height = 0;
    BookReadingStats stats;
    bool hasStats = false;
    float progressPercent = -1.0f;
    std::string title;
    uint16_t streakDays = 0;
  };
  void renderCustomSleepScreen(bool withReadingStrip = false) const;
  bool renderCustomSleepBmp(const std::string& path, const ReadingStrip& strip) const;
  ReadingStrip loadReadingStrip() const;
  void renderCoverSleepScreen() const;
  void renderReadingStatsSleepScreen() const;
  void renderMinimalSleepScreen() const;
  void renderMinimalStatsSleepScreen() const;
  void renderDashboardSleepScreen() const;
  struct BitmapPlacement {
    int x, y, width, height;
    float cropX, cropY;
  };
  // Height in panel pixels left for the picture: the screen, or the band above the reading strip.
  int sleepImageHeight(const ReadingStrip* strip) const;
  // Where the bitmap goes at its current output size, in panel pixels.
  BitmapPlacement sleepBitmapPlacement(const Bitmap& bitmap, const ReadingStrip* strip = nullptr) const;
  // `strip` (optional) reserves the bottom band and is drawn in the B/W pass.
  BitmapPlacement prepareSleepBitmap(Bitmap& bitmap, const ReadingStrip* strip = nullptr) const;
  bool drawSleepBitmap(Bitmap& bitmap, const BitmapPlacement& placement, const ReadingStrip* strip = nullptr) const;
  // allowGray16: a plain cover or picture may go up as a 16-level image on
  // panels that take one. False for the Cover + Overlay cover, which stays in
  // the four tones its overlay is composited in.
  bool renderBitmapSleepScreen(Bitmap& bitmap, const ReadingStrip* strip = nullptr, bool allowGray16 = true) const;
  void renderLastScreenSleepScreen() const;
  void renderBlankSleepScreen() const;
  void renderOverlaySleepScreen(Bitmap* cover = nullptr) const;
  mutable bool monochromeFrame = false;
  bool canSnapshotOverlayBackground = false;
  bool overlayBackgroundAvailable = false;
  bool quickResumeBackgroundAvailable = true;
  bool sleepPopupShown = false;
  bool cleanPreparationFrame = false;
  std::string currentBookPath;
  bool fromTimeout = false;
  GfxRenderer::Orientation sleepPopupOrientation = GfxRenderer::Orientation::Portrait;
  bool preserveSleepFrame;
};
