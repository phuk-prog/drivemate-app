#pragma once
// Search text rules: how names and queries are split into words so that
// "St Mary's Rd", "Saint Marys Road" and "st marys road" all match.
//  - lower case; accents and Welsh circumflexes dropped (â, ŵ, ŷ, é ...)
//  - apostrophes removed ("Mary's" -> "marys"), other punctuation splits words
//  - common long words shortened to one form (street -> st, road -> rd ...)

#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

namespace dm::search {

// The words of a name, folded and shortened.
std::vector<std::string> words(std::string_view text);
// The same into a list used again and again, so that reading thousands of names takes no memory each time.
// Returns how many there are; the list may be longer.
size_t words(std::string_view text, std::vector<std::string>& into);

// The short form of a word, or the word itself ("street" -> "st").
std::string_view shortForm(std::string_view folded);
bool isShortForm(std::string_view folded);
// A quick look, without splitting the text up: may one of its words start like one of these (as words() gives them)? Never a wrong no.
bool mayStart(std::string_view text, const std::vector<std::string>& folded);

// For the last word of a query, still being typed: the short forms of the
// long words it could be the start of ("stre" -> "st"), besides itself.
std::vector<std::string> typingAlternatives(std::string_view folded);

// A UK postcode, whole or just its first half, in compact capitals
// ("bs1 6qf" -> "BS16QF", "bs1" -> "BS1"); empty if the text is not one.
std::string postcodeQuery(std::string_view text);
// Whole postcodes only.
bool isFullPostcode(std::string_view compact);
// "BS16QF" -> "BS1 6QF".
std::string formatPostcode(std::string_view compact);

}  // namespace dm::search
