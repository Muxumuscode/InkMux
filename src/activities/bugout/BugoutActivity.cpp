#include "BugoutActivity.h"

#include "InkMuxBuild.h"
#if INKMUX_BUGOUT

#include <I18n.h>
#include <Logging.h>
#include <Memory.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>

#include "SilentRestart.h"
#include "activities/ActivityResult.h"
#include "activities/util/KeyboardEntryActivity.h"
#include "activities/util/OptionSelectionActivity.h"
#include "bugout/BugoutUpdate.h"

using bugout::FileState;
using bugout::Lang;

namespace {
constexpr size_t kSearchMax = 60;

const char* fileName(const char* path) {
  const char* slash = strrchr(path, '/');
  return slash ? slash + 1 : path;
}
}  // namespace

std::string BugoutActivity::testText;

void BugoutActivity::setTestText(const char* text) { testText = text ? text : ""; }

BugoutActivity::BugoutActivity(GfxRenderer& renderer, MappedInputManager& input, const Start start,
                               const int cardInList, const int startScreen)
    : Activity("Bugout", renderer, input), start(start), startCard(cardInList), startScreen(startScreen) {}

void BugoutActivity::onEnter() {
  Activity::onEnter();
  prefs = bugout::Prefs::load();
  bugout::installWaiting();  // a new set from Bugout Kit's "Update my reader", checked before it is taken
  pack.load();
  if (start == Start::CardEn || start == Start::CardEs) {
    prefs.lang = start == Start::CardEs ? Lang::Es : Lang::En;  // for this visit only: not saved
    start = Start::Card;
  }
  switch (start) {
    case Start::Card: {
      if (!cardsReady()) return;  // the file problem screen is open; the menu follows when it closes
      const std::vector<int> order = pack.listOrder();
      if (startCard >= 0 && startCard < static_cast<int>(order.size())) {
        showCard(order[startCard]);
        return;
      }
      break;
    }
    case Start::Numbers: {
      const bugout::Numbers& nums = pack.numbers();
      const int n = testText.empty() ? -1 : atoi(testText.c_str());
      if (n >= 0 && n < static_cast<int>(nums.countries.size())) prefs.country = nums.text.at(nums.countries[n].name);
      testText.clear();
      showNumbers();
      return;
    }
    case Start::Search: {
      const std::string typed = std::move(testText);
      testText.clear();
      if (!cardsReady()) return;
      searchFor(typed);
      return;
    }
    case Start::SelfCheck:
      selfCheck();
      break;
    default:
      break;
  }
  showMenu();
}

void BugoutActivity::onExit() {
  pack.release();
  Activity::onExit();
}

const char* BugoutActivity::label(const StrId en, const StrId es) const {
  return I18N.get(prefs.lang == Lang::Es ? es : en);
}

std::string BugoutActivity::cardFooter() const {
  char text[256];
  if (pack.date().empty()) {
    snprintf(text, sizeof(text), "%s",
             label(StrId::STR_BUGOUT_C_FOOTER_NODATE_EN, StrId::STR_BUGOUT_C_FOOTER_NODATE_ES));
  } else {
    snprintf(text, sizeof(text), label(StrId::STR_BUGOUT_C_FOOTER_EN, StrId::STR_BUGOUT_C_FOOTER_ES),
             pack.date().c_str());
  }
  return text;
}

bool BugoutActivity::cardsReady() {
  const bugout::CardSet& set = cards();
  if (set.state == FileState::Ok && !set.cards.empty()) return true;
  showFileProblem(set.state == FileState::Ok ? FileState::Damaged : set.state, set.file);
  return false;
}

// ---- menu ---------------------------------------------------------------------------------------------------------

void BugoutActivity::showMenu() {
  std::vector<std::string> rows;
  rows.reserve(RowCount);
  rows.emplace_back(tr(STR_BUGOUT_CARDS));
  rows.emplace_back(tr(STR_BUGOUT_SEARCH));
  std::string numbers = tr(STR_BUGOUT_NUMBERS);
  if (!prefs.country.empty()) numbers += ": " + prefs.country;
  rows.push_back(std::move(numbers));
  rows.emplace_back(tr(STR_BUGOUT_CHOOSE_COUNTRY));
  rows.emplace_back(prefs.lang == Lang::Es ? tr(STR_BUGOUT_CARDS_IN_ES) : tr(STR_BUGOUT_CARDS_IN_EN));
  rows.push_back(updateRow());
  rows.emplace_back(tr(STR_BUGOUT_ABOUT));
  auto menu = makeUniqueNoThrow<OptionSelectionActivity>(renderer, mappedInput, "BugoutMenu", StrId::STR_BUGOUT,
                                                         std::move(rows), static_cast<uint8_t>(menuIndex), false, true);
  if (!menu) {
    LOG_ERR("BUG", "OOM: menu");
    finish();
    return;
  }
  startActivityForResult(std::move(menu), [this](const ActivityResult& result) {
    const auto* choice = result.isCancelled ? nullptr : std::get_if<OptionSelectionResult>(&result.data);
    if (!choice) {
      finish();
      return;
    }
    menuIndex = choice->index;
    onMenu(choice->index);
  });
}

void BugoutActivity::onMenu(const int row) {
  switch (row) {
    case RowCards:
      showCardList();
      return;
    case RowSearch:
      showSearch();
      return;
    case RowNumbers:
      showNumbers();
      return;
    case RowCountry:
      chooseCountry(true);
      return;
    case RowLanguage:
      prefs.lang = prefs.lang == Lang::Es ? Lang::En : Lang::Es;
      if (!prefs.save()) LOG_ERR("BUG", "Could not save the card language");
      showMenu();
      return;
    case RowUpdate:
      startUpdate();
      return;
    case RowAbout:
      showAbout();
      return;
    default:
      showMenu();
  }
}

void BugoutActivity::showPages(BugoutPagesSpec spec) {
  auto pages = makeUniqueNoThrow<BugoutPagesActivity>(renderer, mappedInput, std::move(spec));
  if (!pages) {
    LOG_ERR("BUG", "OOM: pages");
    showMenu();
    return;
  }
  startActivityForResult(std::move(pages), [this](const ActivityResult&) { showMenu(); });
}

void BugoutActivity::showFileProblem(const FileState state, const char* file) {
  BugoutPagesSpec spec;
  spec.heading = tr(STR_BUGOUT);
  BugoutScreen screen;
  screen.label = state == FileState::Missing ? tr(STR_BUGOUT_FILE_MISSING) : tr(STR_BUGOUT_FILE_DAMAGED);
  screen.paras.emplace_back(file);
  char help[512];
  snprintf(help, sizeof(help), tr(STR_BUGOUT_FILE_HELP), fileName(file));
  screen.paras.emplace_back(help);
  spec.screens.push_back(std::move(screen));
  showPages(std::move(spec));
}

// ---- cards --------------------------------------------------------------------------------------------------------

void BugoutActivity::showCardList() {
  if (!cardsReady()) return;
  const std::vector<int> order = pack.listOrder();
  showResults({}, order);
}

// The card list and the search results: emergencies are marked "! " in front of the title.
void BugoutActivity::showResults(const std::string& query, const std::vector<int>& found) {
  const bugout::CardSet& set = cards();
  std::vector<std::string> rows;
  rows.reserve(found.size());
  for (const int i : found)
    rows.push_back(std::string(set.cards[i].emergency ? "! " : "") + set.text.at(set.cards[i].title));
  auto list = makeUniqueNoThrow<OptionSelectionActivity>(
      renderer, mappedInput, "BugoutCards", query.empty() ? StrId::STR_BUGOUT_CARDS : StrId::STR_BUGOUT_RESULTS,
      std::move(rows), 0, false, true);
  if (!list) {
    LOG_ERR("BUG", "OOM: card list");
    showMenu();
    return;
  }
  startActivityForResult(std::move(list), [this, found](const ActivityResult& result) {
    const auto* choice = result.isCancelled ? nullptr : std::get_if<OptionSelectionResult>(&result.data);
    if (!choice || choice->index >= found.size()) {
      showMenu();
      return;
    }
    showCard(found[choice->index]);
  });
}

BugoutPagesSpec BugoutActivity::cardSpec(const int cardIndex) const {
  const bugout::CardSet& set = cards();
  const bugout::Card& card = set.cards[cardIndex];
  const bugout::Text& t = set.text;
  BugoutPagesSpec spec;
  spec.heading = t.at(card.title);
  spec.footer = cardFooter();
  spec.screens.reserve(card.steps.count + 3);
  const char* stepFormat = label(StrId::STR_BUGOUT_C_STEP_EN, StrId::STR_BUGOUT_C_STEP_ES);
  for (int i = 0; i < card.steps.count; ++i) {
    BugoutScreen screen;
    char step[48];
    snprintf(step, sizeof(step), stepFormat, i + 1, static_cast<int>(card.steps.count));
    screen.label = step;
    screen.paras.emplace_back(t.item(card.steps, i));
    spec.screens.push_back(std::move(screen));
  }
  const auto list = [&](const bugout::Span& span, const char* title) {
    if (span.count == 0) return;
    BugoutScreen screen;
    screen.label = title;
    screen.bullets = true;
    for (int i = 0; i < span.count; ++i) screen.paras.emplace_back(t.item(span, i));
    spec.screens.push_back(std::move(screen));
  };
  list(card.dont, label(StrId::STR_BUGOUT_C_DONT_EN, StrId::STR_BUGOUT_C_DONT_ES));
  list(card.help, label(StrId::STR_BUGOUT_C_HELP_EN, StrId::STR_BUGOUT_C_HELP_ES));
  // Last: where the card comes from, and Bugout Kit's own note that no doctor has reviewed it.
  BugoutScreen sources;
  sources.label = label(StrId::STR_BUGOUT_C_SOURCES_EN, StrId::STR_BUGOUT_C_SOURCES_ES);
  for (int i = 0; i < card.sources.count; ++i) sources.paras.emplace_back(t.item(card.sources, i));
  sources.paras.emplace_back(label(StrId::STR_BUGOUT_C_NOTE_EN, StrId::STR_BUGOUT_C_NOTE_ES));
  spec.screens.push_back(std::move(sources));
  return spec;
}

void BugoutActivity::showCard(const int cardIndex) {
  if (!cardsReady()) return;  // the file problem screen is open
  if (cardIndex < 0 || cardIndex >= static_cast<int>(cards().cards.size())) {
    showMenu();
    return;
  }
  LOG_INF("BUG", "Card %d (%s)", cardIndex, prefs.lang == Lang::Es ? "es" : "en");
  BugoutPagesSpec spec = cardSpec(cardIndex);
  if (startScreen > 0 && startScreen < static_cast<int>(spec.screens.size()))
    spec.startScreen = static_cast<uint16_t>(startScreen);
  startScreen = 0;
  showPages(std::move(spec));
}

// ---- search -------------------------------------------------------------------------------------------------------

void BugoutActivity::showSearch() {
  if (!cardsReady()) return;
  auto keyboard =
      makeUniqueNoThrow<KeyboardEntryActivity>(renderer, mappedInput, tr(STR_BUGOUT_SEARCH), "", kSearchMax);
  if (!keyboard) {
    LOG_ERR("BUG", "OOM: search keyboard");
    showMenu();
    return;
  }
  startActivityForResult(std::move(keyboard), [this](const ActivityResult& result) {
    const auto* typed = result.isCancelled ? nullptr : std::get_if<KeyboardResult>(&result.data);
    searchFor(typed ? typed->text : std::string());
  });
}

void BugoutActivity::searchFor(const std::string& typed) {
  if (bugout::fold(typed.c_str()).size() < 2) {
    showMenu();
    return;
  }
  const std::vector<int> found = pack.search(typed);
  if (!found.empty()) {
    showResults(typed, found);
    return;
  }
  // Nothing matches: say so plainly. The reader never makes up an answer.
  BugoutPagesSpec spec;
  spec.heading = typed;
  spec.footer = cardFooter();
  BugoutScreen screen;
  screen.label = tr(STR_BUGOUT_NOT_COVERED);
  screen.paras.emplace_back(tr(STR_BUGOUT_NOT_COVERED_BODY));
  spec.screens.push_back(std::move(screen));
  showPages(std::move(spec));
}

// ---- numbers ------------------------------------------------------------------------------------------------------

void BugoutActivity::chooseCountry(const bool thenShow) {
  const bugout::Numbers& nums = pack.numbers();
  if (nums.state != FileState::Ok) {
    showFileProblem(nums.state, bugout::kNumbers);
    return;
  }
  std::vector<std::string> rows;
  // OptionSelectionActivity counts rows in a uint8_t: emergency.json lists 248 countries.
  const size_t count = std::min<size_t>(nums.countries.size(), 255);
  rows.reserve(count);
  int current = 0;
  for (size_t i = 0; i < count; ++i) {
    rows.emplace_back(nums.text.at(nums.countries[i].name));
    if (rows.back() == prefs.country) current = static_cast<int>(i);
  }
  auto picker = makeUniqueNoThrow<OptionSelectionActivity>(renderer, mappedInput, "BugoutCountry",
                                                           StrId::STR_BUGOUT_CHOOSE_COUNTRY, std::move(rows),
                                                           static_cast<uint8_t>(current), false, true);
  if (!picker) {
    LOG_ERR("BUG", "OOM: country list");
    showMenu();
    return;
  }
  startActivityForResult(std::move(picker), [this, thenShow](const ActivityResult& result) {
    const auto* choice = result.isCancelled ? nullptr : std::get_if<OptionSelectionResult>(&result.data);
    const bugout::Numbers& list = pack.numbers();
    if (!choice || choice->index >= list.countries.size()) {
      showMenu();
      return;
    }
    prefs.country = list.text.at(list.countries[choice->index].name);
    if (!prefs.save()) LOG_ERR("BUG", "Could not save the country");
    if (thenShow) {
      showNumbers();
    } else {
      showMenu();
    }
  });
}

void BugoutActivity::showNumbers() {
  const bugout::Numbers& nums = pack.numbers();
  if (nums.state != FileState::Ok) {
    showFileProblem(nums.state, bugout::kNumbers);
    return;
  }
  const bugout::Country* country = nullptr;
  for (const auto& c : nums.countries)
    if (prefs.country == nums.text.at(c.name)) country = &c;
  if (country == nullptr) {
    chooseCountry(true);
    return;
  }
  BugoutPagesSpec spec;
  spec.heading = tr(STR_BUGOUT_NUMBERS);
  spec.footer = nums.text.at(nums.source);
  BugoutScreen screen;
  screen.label = nums.text.at(country->name);
  const auto line = [&](const char* what, const uint32_t value) {
    const char* number = nums.text.at(value);
    if (number[0] == '\0') return;
    screen.paras.push_back(std::string(what) + ": " + number);
  };
  line(tr(STR_BUGOUT_POLICE), country->police);
  line(tr(STR_BUGOUT_AMBULANCE), country->ambulance);
  line(tr(STR_BUGOUT_FIRE), country->fire);
  if (nums.text.at(country->note)[0] != '\0') screen.paras.emplace_back(nums.text.at(country->note));
  if (nums.text.at(nums.tip)[0] != '\0') screen.paras.emplace_back(nums.text.at(nums.tip));
  spec.screens.push_back(std::move(screen));
  showPages(std::move(spec));
}

// ---- update -------------------------------------------------------------------------------------------------------

// "Update Cards: 2026-12-26g", or that they are old. The date needs no clock; "old" does, and says nothing without one.
std::string BugoutActivity::updateRow() const {
  std::string row = tr(STR_BUGOUT_UPDATE);
  if (pack.version().empty()) return row;
  row += ": " + pack.version();
  if (bugout::daysOld(pack.date(), static_cast<int64_t>(time(nullptr))) > bugout::kOldDays)
    row += std::string(" (") + tr(STR_BUGOUT_OLD) + ")";
  return row;
}

// Wi-Fi and TLS need the internal RAM a normal boot has in use, so the download runs in the minimal network boot.
void BugoutActivity::startUpdate() {
  if (silentRestartToNetwork(NetworkBootTarget::BUGOUT_UPDATE)) return;
  LOG_ERR("BUG", "Could not restart for the card update");
  showMenu();
}

// ---- about --------------------------------------------------------------------------------------------------------

void BugoutActivity::showAbout() {
  if (!cardsReady()) return;
  BugoutPagesSpec spec;
  spec.heading = tr(STR_BUGOUT_ABOUT);
  spec.footer = cardFooter();
  BugoutScreen screen;
  screen.label = tr(STR_BUGOUT_CARDS);
  const bugout::CardSet& set = cards();
  if (set.text.at(set.disclaimer)[0] != '\0') screen.paras.emplace_back(set.text.at(set.disclaimer));
  // cards.json's own account of what the cards were checked against (English only in Bugout Kit).
  if (pack.checkedNote()[0] != '\0') screen.paras.emplace_back(pack.checkedNote());
  spec.screens.push_back(std::move(screen));
  showPages(std::move(spec));
}

// ---- self-check ---------------------------------------------------------------------------------------------------

// Lays every card out in both languages, as the card screen would, and logs any screen that needed a smaller size
// or more than one page. Run with CMD:OPEN:bugoutcheck; the result is in the serial log ("BUGOUT CHECK").
void BugoutActivity::selfCheck() {
  const Lang saved = prefs.lang;
  for (const Lang lang : {Lang::En, Lang::Es}) {
    prefs.lang = lang;
    const bugout::CardSet& set = cards();
    const char* code = lang == Lang::Es ? "es" : "en";
    if (set.state != FileState::Ok) {
      LOG_ERR("BUG", "BUGOUT CHECK %s: %s is %s", code, set.file,
              set.state == FileState::Missing ? "missing" : "damaged");
      continue;
    }
    int screens = 0, smaller = 0, split = 0, smallest = 99;
    std::vector<BugoutPage> pages;
    for (size_t i = 0; i < set.cards.size(); ++i) {
      const BugoutPagesSpec spec = cardSpec(static_cast<int>(i));
      BugoutPagesActivity::measure(renderer, mappedInput, spec, pages);
      screens += static_cast<int>(spec.screens.size());
      for (const auto& p : pages) {
        if (p.part > 0) continue;
        smallest = std::min<int>(smallest, p.points);
        if (p.points < BugoutLayout::kPoints[0]) {
          ++smaller;
          LOG_INF("BUG", "BUGOUT CHECK %s: \"%s\" %s at %u pt", code, spec.heading.c_str(),
                  spec.screens[p.screen].label.c_str(), p.points);
        }
        if (p.parts > 1) {
          ++split;
          LOG_ERR("BUG", "BUGOUT CHECK %s: \"%s\" %s needs %u pages", code, spec.heading.c_str(),
                  spec.screens[p.screen].label.c_str(), p.parts);
        }
      }
    }
    LOG_INF("BUG", "BUGOUT CHECK %s: %u cards, %d screens, %d at a smaller size (smallest %d pt), %d over two pages",
            code, static_cast<unsigned>(set.cards.size()), screens, smaller, smallest, split);
  }
  prefs.lang = saved;
}

#endif  // INKMUX_BUGOUT
