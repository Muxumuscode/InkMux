#include "BugoutPack.h"

#include "InkMuxBuild.h"
#if INKMUX_BUGOUT

#include <ArduinoJson.h>
#include <HalStorage.h>
#include <Logging.h>

#include <algorithm>
#include <cstring>

namespace bugout {
namespace {

constexpr const char* kPrefsPath = "/.crossmux/bugout.json";

// Reads a list of strings. A list that is there must hold only non-empty strings; `required` lists must also be
// there and not empty. Anything else means the file is damaged.
bool readList(JsonVariantConst value, const bool required, std::vector<const char*>& out) {
  out.clear();
  if (value.isNull()) return !required;
  if (!value.is<JsonArrayConst>()) return false;
  for (JsonVariantConst item : value.as<JsonArrayConst>()) {
    const char* s = item.as<const char*>();
    if (!item.is<const char*>() || s == nullptr || s[0] == '\0') return false;
    out.push_back(s);
  }
  return !required || !out.empty();
}

// "unless" entries are a word or phrase, or a list of words that rule the card out only when all are there
// (["swallowed", "bleach"]). A list is kept as one string with its words separated by tabs.
bool readUnless(JsonVariantConst value, std::vector<std::string>& out) {
  out.clear();
  if (value.isNull()) return true;
  if (!value.is<JsonArrayConst>()) return false;
  for (JsonVariantConst item : value.as<JsonArrayConst>()) {
    std::string entry;
    if (item.is<const char*>()) {
      entry = item.as<const char*>();
    } else if (item.is<JsonArrayConst>()) {
      for (JsonVariantConst word : item.as<JsonArrayConst>()) {
        if (!word.is<const char*>()) return false;
        if (!entry.empty()) entry.push_back('\t');
        entry += word.as<const char*>();
      }
    }
    if (entry.empty()) return false;
    out.push_back(std::move(entry));
  }
  return true;
}

// "signs" entries are lists of word groups: [["drank", "swallowed"], ["bleach"]] fits a question with a word from every
// group. Each entry is kept as one string: words separated by tabs, groups by newlines.
bool readSigns(JsonVariantConst value, std::vector<std::string>& out) {
  out.clear();
  if (value.isNull()) return true;
  if (!value.is<JsonArrayConst>()) return false;
  for (JsonVariantConst sign : value.as<JsonArrayConst>()) {
    if (!sign.is<JsonArrayConst>() || sign.size() == 0) return false;
    std::string entry;
    for (JsonVariantConst group : sign.as<JsonArrayConst>()) {
      if (!group.is<JsonArrayConst>() || group.size() == 0) return false;
      if (!entry.empty()) entry.push_back('\n');
      bool first = true;
      for (JsonVariantConst word : group.as<JsonArrayConst>()) {
        if (!word.is<const char*>()) return false;
        if (!first) entry.push_back('\t');
        entry += word.as<const char*>();
        first = false;
      }
    }
    out.push_back(std::move(entry));
  }
  return true;
}

const char* nonEmpty(JsonVariantConst value) {
  const char* s = value.is<const char*>() ? value.as<const char*>() : nullptr;
  return s != nullptr && s[0] != '\0' ? s : nullptr;
}

// Reads a whole file, or says why not.
FileState readWhole(const char* path, const size_t cap, std::string& raw) {
  if (!Storage.exists(path)) {
    LOG_ERR("BUG", "Missing %s", path);
    return FileState::Missing;
  }
  if (!Storage.readFileToString("BUG", path, cap, raw) || raw.empty()) {
    LOG_ERR("BUG", "Could not read %s", path);
    return FileState::Damaged;
  }
  return FileState::Ok;
}

// The parts of a card the reader shows or searches ("library" and "cat" are for Bugout Kit only).
void cardFilter(JsonObject card) {
  for (const char* key : {"id", "title", "emergency", "keys", "loose", "unless", "signs", "over", "instead", "steps",
                          "dont", "help", "sources"})
    card[key] = true;
}

// One card's fields into `set`; false when any of them is not what Bugout writes.
bool addCard(JsonVariantConst card, const bool emergency, CardSet& set) {
  const char* title = nonEmpty(card["title"]);
  if (title == nullptr) return false;
  std::vector<const char*> list;
  Card out;
  out.title = set.text.add(title);
  out.id = set.text.add(card["id"] | "");
  out.emergency = emergency;
  if (!readList(card["steps"], true, list)) return false;
  out.steps = set.text.addList(list);
  if (!readList(card["dont"], false, list)) return false;
  out.dont = set.text.addList(list);
  if (!readList(card["help"], false, list)) return false;
  out.help = set.text.addList(list);
  if (!readList(card["sources"], false, list)) return false;
  out.sources = set.text.addList(list);
  if (!readList(card["keys"], false, list)) return false;
  out.keys = set.text.addList(list);
  if (!readList(card["loose"], false, list)) return false;
  out.loose = set.text.addList(list);
  if (!readList(card["over"], false, list)) return false;
  out.over = set.text.addList(list);
  if (!readList(card["instead"], false, list)) return false;
  out.instead = set.text.addList(list);
  std::vector<std::string> joined;
  if (!readUnless(card["unless"], joined)) return false;
  list.clear();
  for (const auto& entry : joined) list.push_back(entry.c_str());
  out.unless = set.text.addList(list);
  if (!readSigns(card["signs"], joined)) return false;
  list.clear();
  for (const auto& entry : joined) list.push_back(entry.c_str());
  out.signs = set.text.addList(list);
  set.cards.push_back(out);
  return true;
}

void markDamaged(CardSet& set, const char* file) {
  set.state = FileState::Damaged;
  set.file = file;
  set.cards.clear();
  set.text.clear();
}

// Bugout Kit's own word test (mux/web/index.html hasWord): a word or phrase of more than 4 letters matches the start
// of a word ("bleed" finds "bleeding"); a shorter one only the whole word or its plural ("cut", "cuts").
bool hasWord(const std::string& query, const char* phrase) {
  std::string k = fold(phrase);
  if (k.size() < 3) return false;  // nothing but spaces
  k.pop_back();                    // " bleed", without the space after it
  if (k.size() > 5) return query.find(k) != std::string::npos;
  return query.find(k + " ") != std::string::npos || query.find(k + "s ") != std::string::npos;
}

// Every word of an "unless" entry (tab-separated) is in the query.
bool ruledOut(const std::string& query, const char* entry) {
  const char* start = entry;
  while (true) {
    const char* tab = strchr(start, '\t');
    const std::string word = tab ? std::string(start, tab - start) : std::string(start);
    if (!hasWord(query, word.c_str())) return false;
    if (!tab) return true;
    start = tab + 1;
  }
}

// Typing part of a word: a typed word of 4 letters or more that starts a word of the card's keys or title ("burn"
// finds "burns"; "quema" finds "quemadura").
bool startsAWord(const std::string& query, const std::string& foldedWords) {
  size_t q = 1;
  while (q < query.size()) {
    const size_t end = query.find(' ', q);
    if (end == std::string::npos) break;
    if (end - q >= 4 && foldedWords.find(" " + query.substr(q, end - q)) != std::string::npos) return true;
    q = end + 1;
  }
  return false;
}

// A "signs" entry (readSigns) fits: the query has a word from every one of its groups.
bool signFits(const std::string& query, const char* entry) {
  const char* start = entry;
  bool group = false;
  while (true) {
    const size_t n = strcspn(start, "\t\n");
    if (!group) group = hasWord(query, std::string(start, n).c_str());
    const char end = start[n];
    if (end != '\t') {
      if (!group || end == '\0') return group;
      group = false;
    }
    start += n + 1;
  }
}

bool rulesOut(const CardSet& set, const Card& card, const std::string& query) {
  for (int i = 0; i < card.unless.count; ++i)
    if (ruledOut(query, set.text.item(card.unless, i))) return true;
  return false;
}

// Bugout Kit's own score for a card (mux/web/index.html matchCards): each key found counts its words plus one.
// Above 0, the card is confirmed.
int keyScore(const CardSet& set, const Card& card, const std::string& query) {
  int score = 0;
  for (int i = 0; i < card.keys.count; ++i) {
    const char* key = set.text.item(card.keys, i);
    if (hasWord(query, key)) score += 2 + static_cast<int>(std::count(key, key + strlen(key), ' '));
  }
  return score;
}

bool anySign(const CardSet& set, const Card& card, const std::string& query) {
  for (int i = 0; i < card.signs.count; ++i)
    if (signFits(query, set.text.item(card.signs, i))) return true;
  return false;
}

enum class Match : uint8_t { None, Weak, Strong };

// For cards Bugout Kit does not confirm, the reader's own suggestions: a partly typed word of the title or a key, then
// the card's weaker words.
Match suggest(const CardSet& set, const Card& card, const std::string& query) {
  const Text& t = set.text;
  std::string words = fold(t.at(card.title));
  for (int i = 0; i < card.keys.count; ++i) words += fold(t.item(card.keys, i)).substr(1);
  if (startsAWord(query, words)) return Match::Strong;
  for (int i = 0; i < card.loose.count; ++i)
    if (hasWord(query, t.item(card.loose, i))) return Match::Weak;
  return Match::None;
}

bool lists(const CardSet& set, const Span& ids, const Card& card) {
  for (int i = 0; i < ids.count; ++i)
    if (strcmp(set.text.item(ids, i), set.text.at(card.id)) == 0) return true;
  return false;
}

// Two-byte UTF-8 Latin letters folded to their plain letter; 0 for anything else.
char foldLatin(const unsigned char lead, const unsigned char next) {
  if (lead != 0xC3) return 0;
  static const char kMap[64] = {
      'a', 'a', 'a', 'a', 'a', 'a', 'a', 'c', 'e', 'e', 'e', 'e', 'i', 'i', 'i', 'i',  // C3 80..8F (À..Ï)
      'd', 'n', 'o', 'o', 'o', 'o', 'o', 0,   'o', 'u', 'u', 'u', 'u', 'y', 0,   's',  // C3 90..9F
      'a', 'a', 'a', 'a', 'a', 'a', 'a', 'c', 'e', 'e', 'e', 'e', 'i', 'i', 'i', 'i',  // C3 A0..AF (à..ï)
      'd', 'n', 'o', 'o', 'o', 'o', 'o', 0,   'o', 'u', 'u', 'u', 'u', 'y', 0,   'y',  // C3 B0..BF
  };
  return next >= 0x80 && next <= 0xBF ? kMap[next - 0x80] : 0;
}

}  // namespace

uint32_t Text::add(const char* s) {
  const uint32_t at = static_cast<uint32_t>(chars.size());
  chars.append(s);
  chars.push_back('\0');
  return at;
}

Span Text::addList(const std::vector<const char*>& items) {
  Span span;
  span.first = static_cast<uint16_t>(refs.size());
  span.count = static_cast<uint16_t>(items.size());
  for (const char* s : items) refs.push_back(add(s));
  return span;
}

void Text::clear() {
  std::string().swap(chars);
  std::vector<uint32_t>().swap(refs);
}

std::string fold(const char* text) {
  std::string out = " ";
  if (text == nullptr) return out;
  const auto* p = reinterpret_cast<const unsigned char*>(text);
  while (*p) {
    const unsigned char c = *p;
    char letter = 0;
    if (c == '\'' || c == '`') {
      ++p;
      continue;
    }
    if (c == 0xE2 && p[1] == 0x80 && p[2] == 0x99) {  // ’ (U+2019): "can’t" folds like "can't"
      p += 3;
      continue;
    }
    if (c == 0xC2 && p[1] == 0xB4) {  // ´ typed as an apostrophe
      p += 2;
      continue;
    }
    if (c < 0x80) {
      if (c >= 'A' && c <= 'Z')
        letter = static_cast<char>(c - 'A' + 'a');
      else if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9'))
        letter = static_cast<char>(c);
      ++p;
    } else if (p[1] != 0) {
      letter = foldLatin(c, p[1]);
      ++p;
      while ((*p & 0xC0) == 0x80) ++p;  // the rest of this character
    } else {
      ++p;
    }
    if (letter) {
      out.push_back(letter);
    } else if (out.back() != ' ') {
      out.push_back(' ');
    }
  }
  if (out.back() != ' ') out.push_back(' ');
  return out;
}

void Pack::release() {
  for (CardSet* set : {&en, &es}) {
    set->text.clear();
    std::vector<Card>().swap(set->cards);
    set->state = FileState::Missing;
  }
  nums.text.clear();
  std::vector<Country>().swap(nums.countries);
  nums.state = FileState::Missing;
  cardDate.clear();
  cardVersion.clear();
  checked = 0;
}

void Pack::load(const char* dir) {
  release();
  const std::string enPath = std::string(dir) + "/cards.json", esPath = std::string(dir) + "/cards-es.json",
                    numbersPath = std::string(dir) + "/emergency.json";
  std::string raw;

  // English: the card list itself, its order and which cards are emergencies.
  en.file = kCardsEn;
  en.state = readWhole(enPath.c_str(), kCardsCap, raw);
  if (en.state == FileState::Ok) {
    JsonDocument filter;
    filter["version"] = true;
    filter["checked"] = true;
    filter["disclaimer"] = true;
    cardFilter(filter["cards"][0].to<JsonObject>());
    JsonDocument doc;
    const auto error = deserializeJson(doc, raw, DeserializationOption::Filter(filter));
    std::string().swap(raw);
    JsonArrayConst cards = doc["cards"].as<JsonArrayConst>();
    if (error || cards.isNull() || cards.size() == 0) {
      LOG_ERR("BUG", "%s does not read as cards (%s)", kCardsEn, error.c_str());
      markDamaged(en, kCardsEn);
    } else {
      en.text.chars.reserve(160 * 1024);
      en.cards.reserve(cards.size());
      const char* disclaimer = nonEmpty(doc["disclaimer"]);
      const char* note = nonEmpty(doc["checked"]);
      en.disclaimer = en.text.add(disclaimer ? disclaimer : "");
      checked = en.text.add(note ? note : "");
      const char* version = nonEmpty(doc["version"]);
      cardVersion = version ? version : "";
      // "2026-12-26g": the date, without the letter for the day's revision
      if (version && strlen(version) >= 10 && version[4] == '-' && version[7] == '-') cardDate.assign(version, 10);
      for (JsonVariantConst card : cards) {
        if (nonEmpty(card["id"]) == nullptr || !addCard(card, card["emergency"] | false, en)) {
          LOG_ERR("BUG", "%s: card %u is incomplete", kCardsEn, static_cast<unsigned>(en.cards.size()));
          markDamaged(en, kCardsEn);
          break;
        }
      }
    }

    // Spanish: the same cards by id, in the English order. Needs the English file for that order.
    if (en.state == FileState::Ok) {
      es.file = kCardsEs;
      es.state = readWhole(esPath.c_str(), kCardsCap, raw);
      if (es.state == FileState::Ok) {
        JsonDocument esFilter;
        esFilter["disclaimer"] = true;
        cardFilter(esFilter["cards"]["*"].to<JsonObject>());
        JsonDocument esDoc;
        const auto esError = deserializeJson(esDoc, raw, DeserializationOption::Filter(esFilter));
        std::string().swap(raw);
        JsonObjectConst esCards = esDoc["cards"].as<JsonObjectConst>();
        if (esError || esCards.isNull()) {
          LOG_ERR("BUG", "%s does not read as cards (%s)", kCardsEs, esError.c_str());
          markDamaged(es, kCardsEs);
        } else {
          es.text.chars.reserve(160 * 1024);
          es.cards.reserve(en.cards.size());
          const char* disclaimer = nonEmpty(esDoc["disclaimer"]);
          es.disclaimer = es.text.add(disclaimer ? disclaimer : "");
          // The ids again, from the English file (its parsed copy is still alive in `doc`).
          for (JsonVariantConst card : cards) {
            const char* id = card["id"];
            if (!addCard(esCards[id], card["emergency"] | false, es)) {
              LOG_ERR("BUG", "%s: card %s is missing or incomplete", kCardsEs, id);
              markDamaged(es, kCardsEs);
              break;
            }
          }
        }
      }
    } else {
      // Spanish cannot be shown without the English file: blame that one.
      es.state = en.state;
      es.file = kCardsEn;
    }
  }
  LOG_INF("BUG", "Cards: en %u (%d), es %u (%d), date %s", static_cast<unsigned>(en.cards.size()),
          static_cast<int>(en.state), static_cast<unsigned>(es.cards.size()), static_cast<int>(es.state),
          cardDate.c_str());

  // Numbers.
  nums.state = readWhole(numbersPath.c_str(), kNumbersCap, raw);
  if (nums.state == FileState::Ok) {
    JsonDocument doc;
    const auto error = deserializeJson(doc, raw);
    std::string().swap(raw);
    JsonArrayConst list = doc["countries"].as<JsonArrayConst>();
    if (error || list.isNull() || list.size() == 0) {
      LOG_ERR("BUG", "%s does not read as numbers (%s)", kNumbers, error.c_str());
      nums.state = FileState::Damaged;
    } else {
      nums.text.chars.reserve(48 * 1024);
      nums.countries.reserve(list.size());
      const char* source = nonEmpty(doc["source"]);
      const char* tip = nonEmpty(doc["tip"]);
      nums.source = nums.text.add(source ? source : "");
      nums.tip = nums.text.add(tip ? tip : "");
      for (JsonVariantConst entry : list) {
        const char* name = nonEmpty(entry["c"]);
        if (name == nullptr || !entry["police"].is<const char*>() || !entry["ambulance"].is<const char*>() ||
            !entry["fire"].is<const char*>()) {
          LOG_ERR("BUG", "%s: country %u is incomplete", kNumbers, static_cast<unsigned>(nums.countries.size()));
          nums.state = FileState::Damaged;
          break;
        }
        Country c;
        c.name = nums.text.add(name);
        c.police = nums.text.add(entry["police"].as<const char*>());
        c.ambulance = nums.text.add(entry["ambulance"].as<const char*>());
        c.fire = nums.text.add(entry["fire"].as<const char*>());
        c.note = nums.text.add(entry["note"] | "");
        nums.countries.push_back(c);
      }
      if (nums.state != FileState::Ok) {
        nums.text.clear();
        nums.countries.clear();
      }
    }
  }
  LOG_INF("BUG", "Numbers: %u countries (%d)", static_cast<unsigned>(nums.countries.size()),
          static_cast<int>(nums.state));
}

std::vector<int> Pack::listOrder() const {
  std::vector<int> order;
  order.reserve(en.cards.size());
  for (int pass = 0; pass < 2; ++pass)
    for (int i = 0; i < static_cast<int>(en.cards.size()); ++i)
      if (en.cards[i].emergency == (pass == 0)) order.push_back(i);
  return order;
}

std::vector<int> Pack::search(const std::string& typed) const {
  std::vector<int> found;
  confirmedCount = 0;
  const std::string query = fold(typed.c_str());
  if (query.size() < 2 || en.state != FileState::Ok) return found;
  const std::vector<int> order = listOrder();
  const int total = static_cast<int>(en.cards.size());
  const bool both = es.state == FileState::Ok && es.cards.size() == en.cards.size();
  std::vector<bool> out(total, false);
  std::vector<float> score(total, 0.0f);
  for (int i = 0; i < total; ++i) {
    out[i] = rulesOut(en, en.cards[i], query) || (both && rulesOut(es, es.cards[i], query));
    if (out[i]) continue;
    score[i] = static_cast<float>(keyScore(en, en.cards[i], query) + (both ? keyScore(es, es.cards[i], query) : 0));
    if (anySign(en, en.cards[i], query) || (both && anySign(es, es.cards[i], query))) score[i] += 4;
  }
  // "instead": this card replaces another one that also fits (bleeding after a birth is not a wound).
  std::vector<int> confirmed;
  for (int i = 0; i < total; ++i) {
    if (score[i] <= 0) continue;
    for (int j = 0; j < total && !out[i]; ++j)
      if (score[j] > 0 && lists(en, en.cards[j].instead, en.cards[i])) out[i] = true;
    if (!out[i]) confirmed.push_back(i);
  }
  // "over": this card goes before another one that also fits. Same order of steps as Bugout Kit.
  for (const int i : confirmed)
    for (const int j : confirmed)
      if (lists(en, en.cards[i].over, en.cards[j])) score[i] = std::max(score[i], score[j] + 0.5f);
  std::stable_sort(confirmed.begin(), confirmed.end(), [&score](int a, int b) { return score[a] > score[b]; });
  found = confirmed;
  confirmedCount = confirmed.size();

  std::vector<Match> best(total, Match::None);
  for (int i = 0; i < total; ++i) {
    if (out[i] || score[i] > 0) continue;
    best[i] = suggest(en, en.cards[i], query);
    if (both) best[i] = std::max(best[i], suggest(es, es.cards[i], query));
  }
  for (const Match want : {Match::Strong, Match::Weak})
    for (const int i : order)
      if (best[i] == want) found.push_back(i);
  LOG_INF("BUG", "Search \"%s\": %u cards, %u confirmed", query.c_str(), static_cast<unsigned>(found.size()),
          static_cast<unsigned>(confirmedCount));
  return found;
}

Prefs Prefs::load() {
  Prefs prefs;
  std::string raw;
  if (!Storage.exists(kPrefsPath) || !Storage.readFileToString("BUG", kPrefsPath, 4096, raw)) return prefs;
  JsonDocument doc;
  if (deserializeJson(doc, raw)) return prefs;
  prefs.country = doc["country"] | "";
  prefs.lang = strcmp(doc["lang"] | "en", "es") == 0 ? Lang::Es : Lang::En;
  return prefs;
}

bool Prefs::save() const {
  if (!Storage.exists("/.crossmux") && !Storage.mkdir("/.crossmux", true)) return false;
  JsonDocument doc;
  doc["country"] = country;
  doc["lang"] = lang == Lang::Es ? "es" : "en";
  std::string raw;
  serializeJson(doc, raw);
  HalFile file;
  if (!Storage.openFileForWrite("BUG", kPrefsPath, file)) return false;
  const bool ok = file.write(reinterpret_cast<const uint8_t*>(raw.data()), raw.size()) == raw.size();
  return file.close() && ok;
}

}  // namespace bugout

#endif  // INKMUX_BUGOUT
