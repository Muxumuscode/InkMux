#include "minimux/Voice.h"

#if INKMUX_VOICE
#include <Arduino.h>
#include <ArduinoJson.h>
#include <AudioManager.h>
#include <Logging.h>
#include <Microphone.h>
#include <MiniMux.h>
#include <SecureHttpClient.h>
#include <TrustedTime.h>
#include <WiFi.h>
#include <esp_heap_caps.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>

#include <algorithm>
#include <atomic>
#include <cstdlib>
#include <cstring>
#include <new>

#include "WifiCredentialStore.h"
#include "minimux/AskMini.h"
#include "minimux/Direct.h"
#include "network/WifiUtils.h"

namespace minimux::Voice {
namespace {
constexpr uint32_t RECORDER_STACK = 4096;
constexpr uint32_t SPEAKER_STACK = 16384;  // a TLS handshake runs on it
constexpr UBaseType_t TASK_PRIORITY = 2;   // above the main loop, below the SDK's playback task
constexpr size_t RECORD_SAMPLES = kVoiceRate / 1000 * MAX_RECORD_MS;
// About 16 s of sound: speech arrives faster than it is spoken, and the rest waits in the connection.
constexpr size_t RING_SAMPLES = 256 * 1024;
constexpr size_t START_SAMPLES = kVoiceRate * 6 / 10;  // heard before playing starts, so a slow moment is not heard
constexpr size_t CHUNK_BYTES = 600;                    // /speak takes 700 characters
constexpr uint32_t SPEECH_TIMEOUT_MS = 20000;
constexpr uint32_t WAV_BYTES = 0x7FFFFFF0;  // the length is not known when playing starts; the source ends it
constexpr char OPENROUTER_SPEECH_URL[] = "https://openrouter.ai/api/v1/audio/speech";
constexpr char OPENROUTER_VOICE_MODEL[] = "hexgrad/kokoro-82m";

struct PsramFree {
  void operator()(void* p) const { heap_caps_free(p); }
};
using SampleBuffer = std::unique_ptr<int16_t[], PsramFree>;
SampleBuffer psramSamples(const size_t count) {
  return SampleBuffer(static_cast<int16_t*>(heap_caps_malloc(count * sizeof(int16_t), MALLOC_CAP_SPIRAM)));
}
}  // namespace

// --- Recorder
// ---------------------------------------------------------------------------------------------------------

struct Recorder::Impl {
  Microphone microphone;
  SampleBuffer samples;
  std::atomic<size_t> count{0};
  std::atomic<bool> stop{false}, running{false}, failed{false};

  static void entry(void* self) {
    static_cast<Impl*>(self)->run();
    static_cast<Impl*>(self)->running = false;
    vTaskDelete(nullptr);
  }
  void run() {
    unsigned long lastSound = millis();
    while (!stop) {
      const size_t have = count;
      if (have >= RECORD_SAMPLES) break;
      const int n = microphone.read(samples.get() + have, std::min<size_t>(RECORD_SAMPLES - have, 32), 100);
      if (n > 0) {
        count = have + static_cast<size_t>(n);
        lastSound = millis();
      } else if (n < 0 || millis() - lastSound > 1500) {
        LOG_ERR("VOICE", "The microphone gives no samples (%d)", n);
        failed = true;
        break;
      }
    }
  }
  void halt() {
    stop = true;
    while (running) delay(5);
  }
};

Recorder::Recorder() = default;
Recorder::~Recorder() {
  if (!impl_) return;
  impl_->halt();
  impl_->microphone.end();
}

bool Recorder::begin() {
  if (impl_) return false;
  auto impl = std::unique_ptr<Impl>(new (std::nothrow) Impl);
  if (!impl) return false;
  impl->samples = psramSamples(RECORD_SAMPLES);
  if (!impl->samples || !impl->microphone.begin(kVoiceRate)) {
    LOG_ERR("VOICE", "Cannot start the microphone (buffer %d)", impl->samples ? 1 : 0);
    return false;
  }
  impl->running = true;
  if (xTaskCreate(Impl::entry, "VoiceRecord", RECORDER_STACK, impl.get(), TASK_PRIORITY, nullptr) != pdPASS) {
    impl->running = false;
    impl->microphone.end();
    return false;
  }
  impl_ = std::move(impl);
  return true;
}

uint32_t Recorder::recordedMs() const { return impl_ ? static_cast<uint32_t>(impl_->count * 1000ULL / kVoiceRate) : 0; }

bool Recorder::failed() const { return !impl_ || impl_->failed; }

std::vector<uint8_t> Recorder::finish() {
  std::vector<uint8_t> wav;
  if (!impl_) return wav;
  impl_->halt();
  impl_->microphone.end();
  const size_t count = impl_->count;
  int peak = 0;
  for (size_t i = 0; i < count; ++i) peak = std::max(peak, std::abs(static_cast<int>(impl_->samples[i])));
  LOG_INF("VOICE", "Recorded %u ms, loudest %d of 32767", static_cast<unsigned>(recordedMs()), peak);
  if (recordedMs() >= MIN_RECORD_MS) {
    const uint32_t bytes = static_cast<uint32_t>(count * sizeof(int16_t));
    const auto header = wavHeader(kVoiceRate, bytes);
    wav.resize(header.size() + bytes);
    std::copy(header.begin(), header.end(), wav.begin());
    memcpy(wav.data() + header.size(), impl_->samples.get(), bytes);  // both little-endian
  }
  impl_.reset();
  return wav;
}

// --- Dictation

namespace {
constexpr uint32_t JOIN_TIMEOUT_MS = 12000;
constexpr uint32_t DICTATE_TIMEOUT_MS = 25000;
constexpr size_t MIN_TLS_INTERNAL = 48 * 1024;

bool joinLastNetwork() {
  const std::string ssid = WIFI_STORE.getLastConnectedSsid();
  const auto cred = ssid.empty() ? std::nullopt : WIFI_STORE.findCredential(ssid);
  if (!cred) return false;
  WiFi.persistent(false);
  if (!WiFi.mode(WIFI_STA)) return false;
  WiFi.begin(ssid.c_str(), cred->password.empty() ? nullptr : cred->password.c_str());
  const unsigned long started = millis();
  while (!hasActiveStationWifiConnection()) {
    const wl_status_t status = WiFi.status();
    if (status == WL_CONNECT_FAILED || status == WL_NO_SSID_AVAIL || millis() - started > JOIN_TIMEOUT_MS) {
      LOG_INF("VOICE", "No Wi-Fi for dictation (status %d)", static_cast<int>(status));
      return false;
    }
    delay(50);
  }
  WiFi.setSleep(false);
  return true;
}

Dictation dictateBrain(freeink::SecureHttpClient& http, const AskMini::Config& config, const std::vector<uint8_t>& wav,
                       std::string& text) {
  std::string url = config.url;
  const size_t at = url.rfind("/ask");
  if (at == std::string::npos || at + 4 != url.size()) return Dictation::Failed;
  url.replace(at, 4, "/transcribe");
  if (!http.begin(url)) return Dictation::Failed;
  http.addHeader("Content-Type", "audio/wav");
  http.addHeader(config.header, config.token);
  std::string body;
  const int status = http.sendRequest(
      "POST", wav.data(), wav.size(),
      [&](const uint8_t* data, const size_t len) {
        if (body.size() + len > 4096) return false;
        body.append(reinterpret_cast<const char*>(data), len);
        return true;
      },
      [] { return false; });
  JsonDocument doc;
  if (status != 200 || deserializeJson(doc, body) != DeserializationError::Ok) {
    LOG_ERR("VOICE", "Dictation: HTTP %d", status);
    return Dictation::Failed;
  }
  text = doc["text"] | "";
  return text.empty() ? Dictation::NothingHeard : Dictation::Ok;
}

Dictation dictateOpenRouter(freeink::SecureHttpClient& http, const std::vector<uint8_t>& wav, std::string& text) {
  std::string audio;
  base64Encode(wav.data(), wav.size(), audio);
  const auto reply = Direct::chat(
      http,
      "You are a dictation machine. Write down exactly the words spoken in the recording, in the language spoken, with "
      "normal punctuation. Do not answer, translate or explain them. If no words are spoken, write only [nothing].",
      "Write down this recording.", 300, DICTATE_TIMEOUT_MS, false, nullptr, 0, &audio);
  if (reply.text.find("[nothing]") != std::string::npos) return Dictation::NothingHeard;
  if (!reply.ok()) return Dictation::Failed;
  text = reply.text;
  return Dictation::Ok;
}
}  // namespace

bool connected() { return hasActiveStationWifiConnection(); }

bool connect(bool& joined) {
  joined = false;
  if (connected()) return true;
  joined = true;
  if (joinLastNetwork()) {
    trustedtime::stopSync();  // its DNS query and ours must not overlap (AskMiniActivity::ask)
    return true;
  }
  disconnect();
  joined = false;
  return false;
}

void disconnect() {
  WiFi.disconnect(false);
  delay(100);
  WiFi.mode(WIFI_OFF);
}

bool canDictate() { return AskMini::isConfigured() && !WIFI_STORE.getLastConnectedSsid().empty(); }

Dictation dictate(const std::vector<uint8_t>& wav, std::string& text) {
  AskMini::Config config;
  if (!AskMini::loadConfig(config)) return Dictation::Failed;
  bool joined = false;
  Dictation result = Dictation::NoWifi;
  if (connect(joined)) {
    const size_t internal = heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    LOG_INF("VOICE", "Dictation: %u bytes of sound, %u of internal memory free", static_cast<unsigned>(wav.size()),
            static_cast<unsigned>(internal));
    result = Dictation::Failed;
    if (internal >= MIN_TLS_INTERNAL) {
      trustedtime::stopSync();
      freeink::SecureHttpClient http;
      http.setInsecure();
      http.setTimeout(DICTATE_TIMEOUT_MS);
      result = config.direct ? dictateOpenRouter(http, wav, text) : dictateBrain(http, config, wav, text);
    }
  }
  if (joined) disconnect();
  // One line of plain text for a text field.
  for (char& c : text) {
    if (static_cast<unsigned char>(c) < ' ') c = ' ';
  }
  const size_t from = text.find_first_not_of(' ');
  text = from == std::string::npos ? std::string() : text.substr(from, text.find_last_not_of(' ') - from + 1);
  if (result == Dictation::Ok && text.empty()) result = Dictation::NothingHeard;
  return result;
}

// --- Speaker
// ----------------------------------------------------------------------------------------------------------

bool speechSource(SpeechSource& out, const bool spanish) {
  AskMini::Config config;
  if (!AskMini::loadConfig(config)) return false;
  out = {};
  out.spanish = spanish;
  if (config.direct) {
    out.openRouterKey = Direct::key();
    return !out.openRouterKey.empty();
  }
  out.url = config.url;
  const size_t at = out.url.rfind("/ask");
  if (at == std::string::npos || at + 4 != out.url.size()) return false;
  out.url.replace(at, 4, "/speak");
  out.header = config.header;
  out.token = config.token;
  return true;
}

bool fetchSpeech(freeink::SecureHttpClient& http, const SpeechSource& source, const std::string& text, const float pace,
                 const std::function<bool(const std::vector<int16_t>&)>& onSamples,
                 const std::function<bool()>& stopped) {
  if (heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT) < MIN_TLS_INTERNAL) {
    LOG_ERR("VOICE", "Too little internal memory for the online voice");
    return false;
  }
  const bool own = !source.openRouterKey.empty();
  std::string body;
  http.setInsecure();  // no CA bundle yet, like every HTTPS client here (minimux/Direct.h)
  http.setTimeout(SPEECH_TIMEOUT_MS);
  if (!http.begin(own ? std::string(OPENROUTER_SPEECH_URL) : source.url)) return false;
  http.addHeader("Content-Type", "application/json");
  if (own) {
    http.addHeader("Authorization", "Bearer " + source.openRouterKey);
    http.addHeader("X-Title", "InkMux");
    char speed[24];
    snprintf(speed, sizeof(speed), "\"speed\":%.2f,", 1.0 / static_cast<double>(pace));
    body = std::string("{\"model\":\"") + OPENROUTER_VOICE_MODEL + "\",\"voice\":\"" +
           (source.spanish ? "ef_dora" : "af_heart") + "\",\"response_format\":\"pcm\"," + (pace != 1.0f ? speed : "") +
           "\"input\":";
  } else {
    http.addHeader(source.header, source.token);
    body = std::string("{\"lang\":\"") + (source.spanish ? "es" : "en") + "\",\"text\":";
  }
  appendJsonString(body, text);
  body += '}';
  const unsigned long started = millis();
  unsigned long first = 0;
  std::unique_ptr<SpeechResampler> resampler;
  std::vector<int16_t> samples;
  const int status = http.sendRequest(
      "POST", reinterpret_cast<const uint8_t*>(body.data()), body.size(),
      [&](const uint8_t* data, const size_t len) {
        if (http.getHeader("content-type").find("json") != std::string::npos) return false;  // an error, not sound
        if (!resampler) {
          first = millis() - started;
          const int rate = atoi(http.getHeader("x-sample-rate").c_str());
          resampler = std::make_unique<SpeechResampler>(rate >= 16000 && rate <= 48000 ? rate : 24000);
        }
        samples.clear();
        resampler->feed(data, len, samples);
        return onSamples(samples);
      },
      stopped);
  LOG_INF("VOICE", "Speech for %u characters: HTTP %d, first sound after %lu ms, all after %lu ms",
          static_cast<unsigned>(text.size()), status, first, millis() - started);
  const bool ok = status == 200 && resampler != nullptr && !stopped();
  if (!ok) http.end();  // never reuse a connection that failed or was cut short
  return ok;
}

struct Speaker::Impl {
  AudioManager audio;
  freeink::SecureHttpClient* http = nullptr;
  SpeechSource source;
  std::vector<std::string> chunks;
  uint8_t volume = 60;
  SampleBuffer ring;
  // One task writes and one reads; the counters only grow (a wrap at 2^32 samples is 74 hours away).
  std::atomic<size_t> written{0}, read{0};
  std::atomic<bool> finished{false};  // no more sound will be written
  std::atomic<bool> stop{false}, running{false};
  size_t headerAt = 0;  // the SDK reads a WAV header first, through the same source
  std::array<uint8_t, 44> header = wavHeader(kVoiceRate, WAV_BYTES);

  static void entry(void* self) {
    static_cast<Impl*>(self)->run();
    static_cast<Impl*>(self)->running = false;
    vTaskDelete(nullptr);
  }

  // The SDK's playback task (and play() itself, for the header).
  int readWav(uint8_t* dst, const size_t len) {
    if (headerAt < header.size()) {
      const size_t n = std::min(len, header.size() - headerAt);
      memcpy(dst, header.data() + headerAt, n);
      headerAt += n;
      return static_cast<int>(n);
    }
    const size_t from = read;
    const size_t n = std::min(written - from, len / sizeof(int16_t));
    if (n == 0) {
      if (finished || stop) return 0;
      memset(dst, 0, len);  // the speech is late: silence, not the end
      return static_cast<int>(len);
    }
    auto* out = reinterpret_cast<uint8_t*>(dst);
    for (size_t i = 0; i < n; ++i) memcpy(out + i * 2, &ring[(from + i) % RING_SAMPLES], 2);
    read = from + n;
    return static_cast<int>(n * sizeof(int16_t));
  }

  bool startPlaying() {
    headerAt = 0;
    AudioManager::WavSource wav;
    wav.read = [this](uint8_t* dst, const size_t len) { return readWav(dst, len); };
    wav.seek = [this](const size_t pos) {
      if (pos > header.size()) return false;
      headerAt = pos;
      return true;
    };
    audio.setVolume(volume);
    return audio.play(wav, false);
  }

  // Puts samples in the ring, starting playback once there is enough, and waiting while it is full.
  bool push(const std::vector<int16_t>& samples, bool& playing) {
    for (size_t i = 0; i < samples.size();) {
      if (stop) return false;
      const size_t at = written;
      const size_t room = RING_SAMPLES - (at - read);
      if (room == 0) {
        if (playing && !audio.isPlaying()) return false;  // the audio chip stopped taking sound
        delay(20);
        continue;
      }
      const size_t n = std::min(room, samples.size() - i);
      for (size_t k = 0; k < n; ++k) ring[(at + k) % RING_SAMPLES] = samples[i + k];
      written = at + n;
      i += n;
      if (!playing && written >= START_SAMPLES) {
        if (!startPlaying()) return false;
        playing = true;
      }
    }
    return !stop;
  }

  bool fetch(const std::string& text, bool& playing) {
    return fetchSpeech(
        *http, source, text, 1.0f, [&](const std::vector<int16_t>& samples) { return push(samples, playing); },
        [this] { return stop.load(); });
  }

  void run() {
    bool playing = false;
    if (audio.begin()) {
      for (const auto& chunk : chunks) {
        if (stop || !fetch(chunk, playing)) break;
      }
      finished = true;
      if (!stop && !playing && written > 0) playing = startPlaying();  // a very short answer
      while (!stop && playing && audio.isPlaying()) delay(20);
      audio.stop();
      audio.powerDown();
    } else {
      LOG_ERR("VOICE", "Cannot start the speaker");
    }
  }
};

Speaker::Speaker() = default;
Speaker::~Speaker() { stop(); }

bool Speaker::start(freeink::SecureHttpClient& http, SpeechSource source, const std::string& text,
                    const uint8_t volume) {
  stop();
  auto impl = std::unique_ptr<Impl>(new (std::nothrow) Impl);
  if (!impl) return false;
  impl->http = &http;
  impl->source = std::move(source);
  impl->chunks = speechChunks(text, CHUNK_BYTES);
  impl->volume = volume;
  impl->ring = psramSamples(RING_SAMPLES);
  if (!impl->ring || impl->chunks.empty()) return false;
  impl->running = true;
  if (xTaskCreate(Impl::entry, "VoiceSpeak", SPEAKER_STACK, impl.get(), TASK_PRIORITY, nullptr) != pdPASS) {
    LOG_ERR("VOICE", "No memory for the speaker task");
    impl->running = false;
    return false;
  }
  impl_ = std::move(impl);
  return true;
}

bool Speaker::busy() const { return impl_ && impl_->running; }

void Speaker::stop() {
  if (!impl_) return;
  impl_->stop = true;
  while (impl_->running) delay(5);
  impl_.reset();
}
}  // namespace minimux::Voice

#else  // no microphone or speaker on this reader
namespace minimux::Voice {
struct Recorder::Impl {};
Recorder::Recorder() = default;
Recorder::~Recorder() = default;
bool Recorder::begin() { return false; }
uint32_t Recorder::recordedMs() const { return 0; }
bool Recorder::failed() const { return true; }
std::vector<uint8_t> Recorder::finish() { return {}; }
bool speechSource(SpeechSource&, bool) { return false; }
bool canDictate() { return false; }
Dictation dictate(const std::vector<uint8_t>&, std::string&) { return Dictation::Failed; }
struct Speaker::Impl {};
Speaker::Speaker() = default;
Speaker::~Speaker() = default;
bool Speaker::start(freeink::SecureHttpClient&, SpeechSource, const std::string&, uint8_t) { return false; }
bool Speaker::busy() const { return false; }
void Speaker::stop() {}
}  // namespace minimux::Voice
#endif
