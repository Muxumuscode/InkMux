#pragma once
// MiniMux on a plain OpenRouter key (2026-12-24): no brain, no server. The device calls OpenRouter itself, with the
// key typed on the web settings page (Settings > MiniMux > OpenRouter Key), so anyone with a key gets MiniMux:
// the quick questions, typed questions and follow-ups, and the story so far (minimux/StoryMemory.h reads the
// chapters into the memory on the device, one call per chapter).
//
// AskMini::loadConfig picks the way: InkMux Prime with /.crossmux/minimux.json talks to the owner's brain; any
// build with a key and no brain file comes here. The prompts are the brain's (reading.js, story.js), kept in step
// by hand. Left out on purpose: the library sync, ratings and "what should I read next" from the library (the
// brain's dashboard). Spoken questions and answers: minimux/Voice.h.
//
// The key lives in KEY_PATH on the SD card, never in the settings file or the log. The HTTPS client does not check
// certificates yet (like every client in this firmware), so give the key a monthly limit on openrouter.ai.
#include <cstdint>
#include <functional>
#include <string>

namespace freeink {
class SecureHttpClient;
}

namespace minimux::Direct {
constexpr char KEY_PATH[] = "/.crossmux/openrouter.json";     // {"key": "sk-or-...", "model": "<other model id>"}
constexpr char SPEND_PATH[] = "/.crossmux/spend.json";        // what the key spent from this device, by day and month
constexpr char RECENT_PATH[] = "/.crossmux/ask/recent.json";  // the last exchanges about one book, for follow-ups
// The two built-in choices. When OpenRouter withdraws one, the other answers (see chat()).
constexpr char DEFAULT_MODEL[] = "google/gemini-2.5-flash-lite";
constexpr char SMARTER_MODEL[] = "google/gemini-3.1-flash-lite";

std::string key();  // empty when none is set
bool hasKey();
// From the web settings page. Whitespace is trimmed; an empty value keeps the key that is there (the page sends a
// secret only when something was typed).
void setKey(const std::string& value);
std::string otherModel();
void setOtherModel(const std::string& value);
std::string model();  // the model in use: Other Model when set, else the Model setting

struct Reply {
  int status = 0;  // HTTP status, <= 0 when the network failed
  std::string text;
  double cost = 0;    // USD, as OpenRouter reported it
  std::string error;  // OpenRouter's message when !ok()
  bool ok() const { return status == 200 && !text.empty(); }
};
// One chat call. `history`: earlier user and assistant turns, alternating, before `user`. `json`: ask for a JSON
// object back. The cost is added to the spend log.
Reply chat(freeink::SecureHttpClient& http, const std::string& system, const std::string& user, int maxTokens,
           uint32_t timeoutMs, bool json = false, const std::string* history = nullptr, size_t historyCount = 0,
           const std::string* audio = nullptr);
// The screen text for a failed reply (no key credit, bad key, busy, network).
std::string errorText(const Reply& reply);

// A question in the request shape the brain takes (minimux::buildAskJson). `replyJson` gets the brain's reply
// shape, so AskMiniActivity reads both the same way: {"text", "cost", "totals": {"day": {"usd"}}} or {"error"}.
// Returns the HTTP status.
// `audio`: the recording of a spoken question (base64 WAV), else null.
int ask(freeink::SecureHttpClient& http, const std::string& requestBody, bool spanish, std::string& replyJson,
        const std::string* audio = nullptr);

// Settings > MiniMux > Check Key: whether OpenRouter takes the key, and what is left on it.
std::string checkKey(freeink::SecureHttpClient& http);

// For the story memory: a model call that returns its text, or false with the screen text of what went wrong.
using CallModel =
    std::function<bool(const std::string& system, const std::string& user, bool json, int maxTokens, std::string& out)>;
CallModel storyModel(freeink::SecureHttpClient& http, double* spent = nullptr);

// Chapter text sent in one call: smaller on a board without PSRAM (the X3/X4), where the whole request sits in
// internal RAM next to the TLS session.
size_t chapterBytes();

void addSpend(double usd);
double spentToday();
double spentMonth();
}  // namespace minimux::Direct
