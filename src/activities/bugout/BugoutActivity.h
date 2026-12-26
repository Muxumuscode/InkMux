#pragma once

#include <I18n.h>

#include <string>

#include "activities/Activity.h"
#include "activities/bugout/BugoutPagesActivity.h"
#include "bugout/BugoutPack.h"

// Bugout Ink (2026-12-26): the Bugout Kit emergency cards on the reader, opened from Home. A menu of Cards,
// Search, Emergency numbers, the card language and About, over the files in /bugout/ (bugout/BugoutPack.h).
// Works with no Wi-Fi and no AI: it only shows what the files say.
class BugoutActivity final : public Activity {
 public:
  // What CMD:OPEN asks for (main.cpp openScreenForDev): the menu, a card by its place in the list (in the saved
  // card language, or in English or Spanish without saving that), the numbers, or the self-check that lays out
  // every card in both languages and logs any that would not fit.
  enum class Start : uint8_t { Menu, Card, Numbers, SelfCheck, CardEn, CardEs, Search };

  // Testing shortcut only: the words to search for (Start::Search), or the country's place in emergency.json
  // (Start::Numbers), for the next Bugout visit. Nothing is saved.
  static void setTestText(const char* text);

  BugoutActivity(GfxRenderer& renderer, MappedInputManager& input, Start start = Start::Menu, int cardInList = 0,
                 int startScreen = 0);
  void onEnter() override;
  void onExit() override;

 private:
  enum Row : uint8_t { RowCards, RowSearch, RowNumbers, RowCountry, RowLanguage, RowUpdate, RowAbout, RowCount };

  bugout::Pack pack;
  bugout::Prefs prefs;
  Start start;
  int startCard;
  int startScreen;  // testing shortcut: the card's screen to open on, used once
  static std::string testText;
  int menuIndex = 0;

  void showMenu();
  void onMenu(int row);
  void showCardList();
  void showSearch();
  void searchFor(const std::string& typed);
  void showResults(const std::string& query, const std::vector<int>& found);
  void showCard(int cardIndex);
  void showNumbers();
  void chooseCountry(bool thenShow);
  void showAbout();
  void startUpdate();
  std::string updateRow() const;
  // A missing or damaged file: says which, and how to fix it. Never shows part of a card.
  void showFileProblem(bugout::FileState state, const char* file);
  void showPages(BugoutPagesSpec spec);
  bool cardsReady();
  void selfCheck();

  const bugout::CardSet& cards() const { return pack.cards(prefs.lang); }
  std::string cardFooter() const;
  BugoutPagesSpec cardSpec(int cardIndex) const;
  // A card-language label: the _EN or _ES string, whatever the UI language is.
  const char* label(StrId en, StrId es) const;
};
