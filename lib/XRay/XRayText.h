#pragma once

#include <cstdint>
#include <string>
#include <string_view>

namespace xray {

// Key form of a pressed word, a name or an alias: lower case, inner space runs as one
// space, no edge punctuation and no trailing possessive 's. Empty when nothing is left.
// A no-break space is not a space here, so a name written with them stays one key.
std::string normalizeKey(std::string_view text);

uint64_t hashKey(std::string_view key);

// `word` as it is written, without the punctuation and spaces around it.
std::string_view trimWord(std::string_view word);

// `key` without a leading "the ", or empty when it has none.
std::string_view withoutArticle(std::string_view key);

void appendHtmlEscaped(std::string& out, std::string_view text);

}  // namespace xray
