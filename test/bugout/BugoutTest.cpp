// The reader's own Bugout code (src/bugout), run on a computer against Bugout Kit's real card files:
// 1. the same question finds the same cards as in Bugout Kit's app, in the same order;
// 2. a new set of cards is taken whole or not at all, also when the power goes at any moment of the swap.
#include <HalStorage.h>
#include <mbedtls/sha256.h>

#include <cstdlib>
#include <fstream>
#include <iostream>
#include <sstream>

#include "bugout/BugoutUpdate.h"

using bugout::Install;

namespace {
int failures = 0;
void check(const bool ok, const std::string& what) {
  if (ok) return;
  ++failures;
  std::cout << "FAIL " << what << "\n";
}

std::string slurp(const fs::path& p) {
  std::ifstream in(p, std::ios::binary);
  std::stringstream all;
  all << in.rdbuf();
  return all.str();
}
void spit(const fs::path& p, const std::string& text) {
  fs::create_directories(p.parent_path());
  std::ofstream(p, std::ios::binary) << text;
}
std::string sha(const std::string& data) {
  unsigned char d[32];
  mbedtls_sha256_context c;
  mbedtls_sha256_init(&c);
  mbedtls_sha256_starts(&c, 0);
  mbedtls_sha256_update(&c, data.data(), data.size());
  mbedtls_sha256_finish(&c, d);
  char hex[65];
  for (int i = 0; i < 32; ++i) std::snprintf(hex + i * 2, 3, "%02x", d[i]);
  return hex;
}

fs::path web;
const std::string kNow = "2030-01-02b";

// Bugout Kit's files under another version, with a matching pack.json, in `dir` on the card.
void put(const std::string& dir, const std::string& version, const bool manifest = true) {
  std::string json = "{\"format\":1,\"version\":\"" + version + "\",\"files\":[";
  for (const char* name : bugout::kPackNames) {
    std::string data = slurp(web / name);
    if (std::string(name) == "cards.json") {
      const size_t at = data.find("\"version\""), from = data.find('"', data.find(':', at)) + 1;
      data.replace(from, data.find('"', from) - from, version);
    }
    spit(cardRoot / dir / name, data);
    json += std::string(name == bugout::kPackNames[0] ? "" : ",") + "{\"name\":\"" + name +
            "\",\"bytes\":" + std::to_string(data.size()) + ",\"sha256\":\"" + sha(data) + "\"}";
  }
  if (manifest) spit(cardRoot / dir / "pack.json", json + "]}");
}
void wipe() {
  stopAfter = INT_MAX;
  fs::remove_all(cardRoot);
  fs::create_directories(cardRoot);
}
std::string has() {  // the version the reader shows, or "" when the set is not whole
  bugout::Pack pack;
  pack.load();
  const bool ok = pack.cards(bugout::Lang::En).state == bugout::FileState::Ok &&
                  pack.cards(bugout::Lang::Es).state == bugout::FileState::Ok &&
                  pack.numbers().state == bugout::FileState::Ok;
  return ok ? pack.version() : "";
}
bool clean() { return !fs::exists(cardRoot / "bugout-new") && !fs::exists(cardRoot / "bugout-old"); }

void testSwap() {
  wipe();
  check(bugout::installWaiting() == Install::None && has().empty(), "empty card");
  put("bugout-new", kNow);
  check(bugout::installWaiting() == Install::Done && has() == kNow && clean(), "first set");
  put("bugout-new", "2030-01-02c");
  spit(cardRoot / "bugout" / "my notes.txt", "mine");
  check(bugout::installWaiting() == Install::Done && has() == "2030-01-02c" && clean(), "newer set");
  check(slurp(cardRoot / "bugout" / "my notes.txt") == "mine", "somebody's own file is kept");
  put("bugout-new", kNow);
  check(bugout::installWaiting() == Install::NotNewer && has() == "2030-01-02c" && clean(), "older set is not taken");

  // Mixed files: Spanish from another edition under the same version. The same version replaces them.
  spit(cardRoot / "bugout" / "cards-es.json", slurp(web / "cards-es.json") + " ");
  put("bugout-new", "2030-01-02c");
  check(bugout::installWaiting() == Install::Done && clean(), "mixed set is replaced by its own version");
  spit(cardRoot / "bugout" / "cards-es.json", "{");
  put("bugout-new", kNow);
  check(bugout::installWaiting() == Install::Done && has() == kNow, "a damaged set is replaced, even by an older one");

  put("bugout-new", "2031-01-01", false);
  check(bugout::installWaiting() == Install::None && has() == kNow, "an unfinished copy is left alone");
  const auto refused = [&](const char* what) {
    check(bugout::installWaiting() == Install::Rejected && has() == kNow && clean(), what);
  };
  for (const char* name : bugout::kPackNames) {
    put("bugout-new", "2031-01-01");
    std::string data = slurp(cardRoot / "bugout-new" / name);
    data[data.size() / 2] ^= 1;
    spit(cardRoot / "bugout-new" / name, data);
    refused("one changed letter");
    put("bugout-new", "2031-01-01");
    fs::remove(cardRoot / "bugout-new" / name);
    refused("a missing file");
  }
  put("bugout-new", "2031-01-01");
  spit(cardRoot / "bugout-new" / "pack.json", "{\"format\":1");
  refused("a cut pack.json");
  put("bugout-new", "2031-01-01");
  std::string pack = slurp(cardRoot / "bugout-new" / "pack.json");
  spit(cardRoot / "bugout-new" / "pack.json", pack.replace(pack.find("2031"), 4, "2032"));
  refused("pack.json and cards.json name different versions");
  check(!bugout::validVersion("2030-01-02bb") && !bugout::validVersion("../../x") && !bugout::validVersion(""),
        "versions");
}

// The card stops taking changes after n of them; then the reader starts again and must have a whole set.
void testPowerLoss() {
  int n = 0;
  for (;; ++n) {
    wipe();
    put("bugout", kNow);
    put("bugout-new", "2030-05-05");
    stopAfter = n;
    const Install first = bugout::installWaiting();
    const bool finished = stopAfter > 0;
    stopAfter = INT_MAX;
    bugout::installWaiting();
    check(has() == "2030-05-05" && clean(), "power cut after change " + std::to_string(n));
    if (finished) {
      check(first == Install::Done, "whole swap");
      break;
    }
  }
  std::cout << "power cuts tried: " << n << "\n";
  check(n >= 6, "the swap has the steps this test expects");
}

void testAge() {
  check(bugout::daysOld("2026-12-26", 1798243200) == 0, "age: the same day");  // 2026-12-26
  check(bugout::daysOld("2026-12-26", 1798243200 + 200LL * 86400) == 200, "age: 200 days");
  check(bugout::daysOld("2026-12-26", 1000) == -1 && bugout::daysOld("", 1798243200) == -1, "age: not known");
}

std::string titleOf(const bugout::Pack& pack, const int i) {
  const auto& set = pack.cards(bugout::Lang::En);
  return set.text.at(set.cards[i].id);
}

void testSearch(const char* file) {
  wipe();
  for (const char* name : bugout::kPackNames) spit(cardRoot / "bugout" / name, slurp(web / name));
  bugout::Pack pack;
  pack.load();
  std::ifstream in(file);
  std::string line;
  int asked = 0, appOnly = 0, bad = 0;
  while (std::getline(in, line)) {
    std::stringstream cells(line);
    std::string question, want, note;
    std::getline(cells, question, '\t');
    std::getline(cells, want, '\t');
    std::getline(cells, note, '\t');
    if (note == "app") {
      ++appOnly;
      continue;
    }
    ++asked;
    const std::vector<int> found = pack.search(question);
    const size_t count = pack.confirmed();
    std::string got;
    for (size_t i = 0; i < count; ++i) got += (i ? "," : "") + titleOf(pack, found[i]);
    if (got == want) continue;
    if (++bad <= 20) std::cout << "DIFFERENT \"" << question << "\": app [" << want << "] reader [" << got << "]\n";
  }
  std::cout << "questions: " << asked << ", different: " << bad << ", only the app can know: " << appOnly << "\n";
  check(asked > 1000, "the question list was read");
  check(bad == 0, "same question, same card");
}
}  // namespace

int main(int argc, char** argv) {
  if (argc != 3 || !fs::exists(fs::path(argv[1]) / "cards.json")) {
    std::cout << "Usage: BugoutTest <Bugout-Kit/mux/web> <cases.tsv>\n";
    return 2;
  }
  web = argv[1];
  cardRoot = fs::temp_directory_path() / "bugout_test_card";
  testSwap();
  testPowerLoss();
  testAge();
  testSearch(argv[2]);
  fs::remove_all(cardRoot);
  std::cout << (failures ? "FAILED\n" : "All Bugout checks passed\n");
  return failures ? 1 : 0;
}
