#pragma once

#include <I18n.h>

#include <string>

#include "activities/Activity.h"
#include "bugout/BugoutUpdate.h"
#include "components/OptionPopup.h"

// Bugout > Update Cards: gets the cards of Bugout Kit's newest release over Wi-Fi. Runs only in the minimal network
// boot (NetworkBootTarget::BUGOUT_UPDATE), like the other downloads, and restarts to Home when it closes.
// The release's tag picks the files, so they always belong together. bugout::installWaiting() checks and swaps them.
class BugoutUpdateActivity final : public Activity {
 public:
  BugoutUpdateActivity(GfxRenderer& renderer, MappedInputManager& input) : Activity("BugoutUpdate", renderer, input) {}
  void onEnter() override;
  void onExit() override;
  void loop() override;
  void render(RenderLock&&) override;
  bool preventAutoSleep() override { return busy; }
  bool requiresFreshBackdrop() const override { return true; }

 private:
  enum class Pending : uint8_t { None, Run, Exit };
  enum class Got : uint8_t { Ok, NoPack, Failed };

  OptionPopup popup;
  Pending pending = Pending::None;
  bool busy = false;
  bool cancelled = false;
  uint32_t lastProgressAt = 0;
  uint32_t doneBytes = 0, allBytes = 0;
  // The popup borrows its text, so it lives here.
  std::string noteTitle, noteBody;
  char progressText[48] = {};

  bool pollCancel();
  void showBusy(StrId phase);
  void showResult(StrId title, std::string body, bool retry);
  void progress(size_t received);
  void run();
  Got fetchManifest(std::string& base, std::string& raw, bugout::Manifest& manifest);
  bool download(const std::string& base, const std::string& raw, const bugout::Manifest& manifest);
};
