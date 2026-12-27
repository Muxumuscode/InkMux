#pragma once

#include <EpdFontFamily.h>
#include <I18n.h>

#include <memory>
#include <string>
#include <vector>

#include "activities/Activity.h"
#include "minimux/Voice.h"
#include "util/ButtonNavigator.h"

struct Rect;
namespace AskMini {
struct Config;
}
namespace freeink {
class SecureHttpClient;
}
namespace minimux {
class LibrarySync;
}

// Ask Mini (MiniMux reading companion). Three ways in:
// - Handoff: a one-shot screen the reader or Home replaces itself with, so ActivityManager runs their onExit()
//   before the restart into the ASK_MINI network boot (the KOReader Sync pattern).
// - Network: the network boot. Joins Wi-Fi, sends the saved request (minimux/AskMini.h), shows the answer, and on
//   Back restarts into the book or Home. "Ask more" types a follow-up and sends it on the same connection.
// - LastAnswer: shows the answer saved by the last question, without the network; "Ask more" restarts into the
//   network boot with the follow-up.
// - Network with a sync request (AskMini::saveSyncRequest; Sync Now, "Catch up this book"): sends the library,
//   then catches up the book's story (minimux/StoryMemory.h CatchUp) with progress on screen, and shows the story.
// - Story: shows text the caller passes (the story so far, minimux/StoryMemory.h) in the open book's look, without
//   the network; the button continues.
class AskMiniActivity final : public Activity {
 public:
  enum class Mode : uint8_t { Handoff, Network, LastAnswer, Story };
  // `origin` is AskMini::FROM_READER or AskMini::FROM_HOME.
  AskMiniActivity(GfxRenderer& renderer, MappedInputManager& mappedInput, Mode mode, uint32_t origin);
  // Mode::Story: `title` above the text in bold, `footer` beside the face. With `onlineLabel`, the button says it
  // and finishes with a MenuResult (the caller asks online); otherwise it continues.
  AskMiniActivity(GfxRenderer& renderer, MappedInputManager& mappedInput, std::string title, std::string text,
                  std::string footer, std::string onlineLabel = {});
  ~AskMiniActivity() override;

  void onEnter() override;
  void onExit() override;
  void loop() override;
  void render(RenderLock&&) override;
  bool preventAutoSleep() override {
    return state == State::Joining || state == State::Asking || state == State::Syncing || speaker.busy();
  }

 private:
  enum class State : uint8_t { Starting, Joining, Connecting, Syncing, Asking, Answer, Failed };
  const Mode mode;
  const uint32_t origin;
  State state = State::Starting;
  bool wifiActivated = false;
  bool restartArmed = false;
  std::string label;     // the question as shown above the answer
  std::string request;   // JSON body, loaded from SD
  std::string answer;    // reply text, or the error text in Failed
  std::string costLine;  // under the answer: what it cost and today's total, from the brain's reply
  std::vector<std::string> lines;
  size_t labelLineCount = 0;  // the first lines, drawn bold
  // Per line: LINE_BOLD, LINE_PLAIN (never stretched), LINE_GAP (half a line of space). See AskMini's marks.
  std::vector<uint8_t> lineStyle;
  std::vector<size_t> pageStarts;  // the first line of each page (pages hold different line counts)
  static constexpr uint8_t LINE_BOLD = 1, LINE_PLAIN = 2, LINE_GAP = 4;
  int pageCount() const { return static_cast<int>(pageStarts.size()); }
  int textBottom() const;  // where the text area ends: above the cost line, if any, and the button
  int page = 0;
  int layoutWidth = 0;
  int layoutHeight = 0;
  ButtonNavigator buttonNavigator;
  // The answer is set in the book's look (minimux/AskMini.h Look); UI_12 until it is loaded.
  int bodyFont = 0;
  int bodyLineHeight = 0;
  int sideMargin = 0;
  uint8_t alignment = 0;          // the book's paragraph alignment
  std::vector<uint8_t> lineEnds;  // per line: 1 when it ends a paragraph (never stretched)
  bool lookLoaded = false;
  unsigned long joinStarted = 0;  // Joining: when the direct join to the last network began
  bool joinUsedBssid = false;     // Joining: the remembered access point and channel were used
  // Kept open on the network boot so "Ask more" skips the TLS handshake.
  std::unique_ptr<freeink::SecureHttpClient> http;
  // Library sync (minimux/LibrarySync.h): once per network boot, after the answer or, for "What should I read
  // next?", before the question.
  std::unique_ptr<minimux::LibrarySync> library;
  bool libraryDone = false;
  bool librarySent = false;  // a library batch reached MiniMux
  // A sync request instead of a question: the book to catch up (empty: the library only).
  bool syncRun = false;
  bool checkRun = false;  // Settings > MiniMux > Check Key (a kind of syncRun: Continue, no follow-up)
  bool direct = false;    // OpenRouter on the device's key: no brain, no library sync (minimux/Direct.h)
  void runSyncDirect();
  void runCheck();
  std::string syncBook;
  std::string progressText;  // State::Syncing: what is happening now

  void fail(std::string message);
  void connect();
  bool startQuickJoin();
  void syncLibraryNow();
  void syncLibraryStep();
  bool postLibrary(const std::string& body);
  // POSTs `body` to `route` beside the configured /ask URL on the open connection. -> HTTP status, -1 on failure.
  int postRoute(const char* route, const std::string& body, uint32_t timeoutMs, std::string* reply);
  void runSync();
  void showProgress(std::string text);
  void endLibrarySync();
  void pollQuickJoin();
  void openWifiScreen();
  void ask();
  void layout();
  void leave();
  void askMore();
  void loadBookLook();
  void releaseBookLook();
  void drawLine(int font, int x, int width, int y, const std::string& text, EpdFontFamily::Style style,
                bool endsParagraph) const;
  void sendFollowUp(const std::string& typed);  // empty: the recording just made
  // Voice (minimux/Voice.h). While the speaker is busy it owns `http`, and the button under the answer stops it.
  minimux::Voice::Speaker speaker;
  bool spoken = false;       // the question being answered was spoken
  bool wasSpeaking = false;  // what the button on the screen says
  void speakAnswer(const AskMini::Config& config, const std::string& speech);
  void askMoreByVoice();
  void askMoreByKeyboard();
  Rect askMoreRect() const;  // the touch button under the answer
  // The button under the text: "Ask more", or "Continue" on the story screen.
  const char* buttonLabel() const {
    if (wasSpeaking) return tr(STR_ASK_VOICE_STOP);
    if (syncRun) return tr(STR_CONTINUE);
    if (mode != Mode::Story) return tr(STR_ASK_MINI_FOLLOW_UP);
    return storyOnline.empty() ? tr(STR_CONTINUE) : storyOnline.c_str();
  }
  std::string storyOnline;  // Mode::Story: the "Ask online" label, empty for Continue
  void storyButton();       // Mode::Story's button: continue, or finish asking online
  void nextPage();
  void previousPage();
};
