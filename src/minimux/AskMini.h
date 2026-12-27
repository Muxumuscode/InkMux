#pragma once
// Ask Mini: the firmware side of the MiniMux reading companion. The board-independent request and reply code is in
// lib/MiniMux; this file owns the SD files that carry a question across the restart into network mode.
//
// Flow: the reader collects the question and its reading context, writes REQUEST_PATH and restarts into the
// ASK_MINI network boot (TLS needs the internal RAM an open book holds). AskMiniActivity sends the request, shows
// the answer, keeps it in ANSWER_PATH and restarts back into the book.
#include <MiniMux.h>

#include <string>
#include <vector>

class Section;

namespace AskMini {

// Written by hand or from a computer; never part of the repository. Example:
//   { "url": "https://brain.example.workers.dev/ask", "token": "<device token>",
//     "header": "X-Device-Token", "lang": "en" }
// "sleep_sync": false turns off the library sync at sleep (minimux/SleepSync.h).
constexpr char CONFIG_PATH[] = "/.crossmux/minimux.json";
constexpr char DIR_PATH[] = "/.crossmux/ask";
constexpr char REQUEST_PATH[] = "/.crossmux/ask/request.json";
constexpr char LABEL_PATH[] = "/.crossmux/ask/question.txt";
constexpr char ANSWER_PATH[] = "/.crossmux/ask/answer.txt";
constexpr char VOICE_PATH[] = "/.crossmux/ask/question.wav";  // a spoken question (minimux/Voice.h)
constexpr char LOOK_PATH[] = "/.crossmux/ask/look.json";

// Marks at the start of a line of text shown by AskMiniActivity (2026-12-24): a heading (bold, space above), a
// name (bold, its note on the next line) and a list line (left-aligned, never stretched). A blank line is half a
// line of space. Only text built on the device carries them; answers from the brain have them removed.
constexpr char MARK_HEADING = '\x01';
constexpr char MARK_NAME = '\x02';
constexpr char MARK_LIST = '\x03';

// Set by the Ask MiniMux shortcut outside the reader and Home; Home opens Ask MiniMux on its next loop.
inline bool openOnNextHome = false;

// Network boot payload: where Back returns to.
constexpr uint32_t FROM_HOME = 0;
constexpr uint32_t FROM_READER = 1;

// Two ways to reach a model (2026-12-24): InkMux Prime with CONFIG_PATH talks to the owner's brain; otherwise an
// OpenRouter key typed on the web settings page makes the device call OpenRouter itself (minimux/Direct.h).
struct Config {
  std::string url;  // full /ask URL; a bare service address gets "/ask" appended
  std::string token;
  std::string header = "X-Device-Token";
  bool spanish = false;
  bool sleepSync = true;  // send changed books to MiniMux at sleep (the brain's library; never on a key)
  bool direct = false;    // OpenRouter on the device's own key
  std::string model;      // direct: the OpenRouter model id
  bool valid() const { return direct || (!url.empty() && !token.empty()); }
};
bool loadConfig(Config& out);
bool isConfigured();

// The text of the current chapter up to the end of `page`, walking back over cached pages until it has about
// minimux::kPassageBytes. Returns an empty string when nothing could be read.
// `pagesBack`: how many pages to read back from `page` (0: the usual passage length).
std::string collectPassage(Section& section, int page, int pagesBack = 0);

// Writes the request body and the label shown above the answer. False when the SD write failed.
bool saveRequest(const minimux::Question& question, const minimux::ReadingContext* reading, const std::string& label,
                 bool spoken = false);
bool loadRequest(std::string& body, std::string& label);
// Writes a ready request body (a follow-up) and its label.
bool saveRequestBody(const std::string& body, const std::string& label);
// A spoken question: the recording is its own file, and the request says {"voice": true} (ArduinoJson cannot hold a
// text as long as a recording). A question with `spoken` set is saved with saveRequest() like any other.
bool saveVoice(const std::vector<uint8_t>& wav);
bool isSpoken(const std::string& body);
bool loadVoiceBase64(std::string& audio);
// The request with the recording in it, as the brain takes it: "audio" in place of "voice".
std::string withAudio(const std::string& body, const std::string& audio);
// Sync Now / "Catch up this book" (2026-12-24): instead of a question, the network boot sends the library, then
// catches up the story of the EPUB at `bookPath` (empty: the library only), and shows the story so far.
bool saveSyncRequest(const std::string& bookPath, const std::string& label);
bool isSyncRequest(const std::string& body, std::string& bookPath);
// Settings > MiniMux > Check Key: the network boot asks OpenRouter about the key and shows the result.
bool saveCheckRequest(const std::string& label);
bool isCheckRequest(const std::string& body);

// A typed follow-up to the request in `body`: the same book and passage, the new words as the question, no preset.
// The brain keeps the recent exchanges, so the follow-up reads as part of the same conversation. False when `body`
// is not a request this firmware wrote.
bool makeFollowUp(std::string& body, const std::string& typed);
bool makeSpokenFollowUp(std::string& body);  // the same, for the recording just saved

// The book's text look (font, size, line height, side margin), so the answer reads like the book it was asked
// from. The reader saves it with the question (per-book settings included); a question from Home has none and
// the answer uses the global reader settings.
struct Look {
  uint8_t fontFamily = 0;
  std::string sdFont;  // empty: a built-in font
  uint8_t pointSize = 0;
  uint8_t lineHeightPercent = 100;
  uint8_t marginHorizontal = 0;
  uint8_t paragraphAlignment = 0;  // CrossPointSettings::PARAGRAPH_ALIGNMENT
};
Look currentLook();  // from the active settings
bool saveLook(const Look& look);
bool loadLook(Look& look);  // false (and `look` unchanged) when there is none
void clearLook();

// Applies a look to SETTINGS for its lifetime, then puts the saved values back.
class ScopedLook {
 public:
  explicit ScopedLook(const Look& look);
  ~ScopedLook();
  ScopedLook(const ScopedLook&) = delete;
  ScopedLook& operator=(const ScopedLook&) = delete;

 private:
  Look saved_;
};

bool saveAnswer(const std::string& label, const std::string& text);
bool loadAnswer(std::string& label, std::string& text);

}  // namespace AskMini
