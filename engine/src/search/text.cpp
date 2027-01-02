#include "dm/search/text.hpp"

#include <cctype>
#include <cstdint>
#include <cstring>

namespace dm::search {
namespace {

// Long word -> short form. Both sides of a search use the short form.
struct Abbrev {
  const char* longWord;
  const char* shortWord;
};
constexpr Abbrev kAbbrevs[] = {
    {"street", "st"},    {"saint", "st"},      {"road", "rd"},      {"avenue", "ave"},  {"lane", "ln"},
    {"drive", "dr"},     {"close", "cl"},      {"crescent", "cres"}, {"place", "pl"},   {"square", "sq"},
    {"terrace", "ter"},  {"gardens", "gdns"},  {"court", "ct"},     {"grove", "gr"},    {"mount", "mt"},
    {"north", "n"},      {"south", "s"},       {"east", "e"},       {"west", "w"},      {"upper", "upr"},
    {"lower", "lwr"},    {"great", "gt"},      {"little", "lt"},    {"parade", "pde"},  {"highway", "hwy"},
};

// Decodes one UTF-8 character; returns its code point and advances i.
uint32_t nextChar(std::string_view s, size_t& i) {
  const auto c = static_cast<unsigned char>(s[i]);
  if (c < 0x80) {
    ++i;
    return c;
  }
  int n = c >= 0xF0 ? 3 : c >= 0xE0 ? 2 : c >= 0xC0 ? 1 : 0;
  uint32_t cp = c & (0x3F >> n);
  ++i;
  for (; n > 0 && i < s.size(); --n, ++i) cp = (cp << 6) | (static_cast<unsigned char>(s[i]) & 0x3F);
  return cp;
}

// Latin letters with accents -> plain letter; 0 for "not a letter or digit".
char fold(uint32_t cp) {
  if (cp < 0x80) {
    const char c = static_cast<char>(cp);
    if (c >= 'A' && c <= 'Z') return static_cast<char>(c + 32);
    return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') ? c : static_cast<char>(0);
  }
  // Latin-1 supplement and Latin Extended-A, by ranges.
  static const char* latin1 = "aaaaaaaceeeeiiiidnooooo/ouuuuyty";  // U+00E0..U+00FF
  if (cp >= 0xC0 && cp <= 0xDE) cp += 0x20;  // capitals -> small letters
  if (cp >= 0xE0 && cp <= 0xFF) return latin1[cp - 0xE0] == '/' ? 0 : latin1[cp - 0xE0];
  if (cp >= 0x100 && cp <= 0x17F) {
    static const char* extA =
        "aaaaaaccccccccddddeeeeeeeeeegggggggghhhhiiiiiiiiiiiijjkkkllllllllllnnnnnnnnnoooooooorrrrrrssssssssttttttuuuuuuuuuuuuwwyyyzzzzzzs";
    return extA[cp - 0x100] == '/' ? 0 : extA[cp - 0x100];
  }
  return 0;
}

}  // namespace

std::string_view shortForm(std::string_view w) {
  for (const auto& a : kAbbrevs)
    if (w == a.longWord) return a.shortWord;
  return w;
}

bool isShortForm(std::string_view w) {
  for (const auto& a : kAbbrevs)
    if (w == a.shortWord) return true;
  return false;
}

bool mayStart(std::string_view text, const std::vector<std::string>& folded) {
  // (Each short form has the first letter of its long one.)
  bool inWord = false;
  for (size_t i = 0; i < text.size(); ++i) {
    const auto u = static_cast<unsigned char>(text[i]);
    if (u >= 0x80 && !(u == 0xC2 && i + 1 < text.size() && static_cast<unsigned char>(text[i + 1]) == 0xB7)) return true;  // an accent
    if (u >= 0x80) {
      ++i, inWord = false;
      continue;
    }
    if (u == '\'') return true;
    const char c = fold(u);
    if (c && !inWord) {
      const char next = i + 1 < text.size() ? fold(static_cast<unsigned char>(text[i + 1])) : static_cast<char>(0);
      for (const auto& w : folded) {
        if (w.empty() || w[0] == c) {
          if (w.size() < 2 || w[1] == next) return true;
          for (const auto& a : kAbbrevs)
            if (w == a.shortWord && a.longWord[1] == next) return true;
        }
      }
    }
    inWord = c != 0;
  }
  return false;
}

size_t words(std::string_view text, std::vector<std::string>& out) {
  size_t n = 0;
  if (out.empty()) out.emplace_back();
  out[0].clear();
  auto flush = [&] {
    if (out[n].empty()) return;
    const std::string_view s = shortForm(out[n]);
    if (s.data() != out[n].data()) out[n] = s;
    if (++n == out.size()) out.emplace_back();
    out[n].clear();
  };
  for (size_t i = 0; i < text.size();) {
    const uint32_t cp = nextChar(text, i);
    if (cp == '\'' || cp == 0x2019 || cp == 0x2018) continue;  // Mary's -> marys
    if (cp == 0xDF) {  // ß
      out[n] += "ss";
      continue;
    }
    const char f = fold(cp);
    if (f) out[n].push_back(f);
    else flush();
  }
  flush();
  return n;
}

std::vector<std::string> words(std::string_view text) {
  std::vector<std::string> out;
  out.resize(words(text, out));
  return out;
}

std::vector<std::string> typingAlternatives(std::string_view w) {
  std::vector<std::string> out{std::string(w)};
  if (w.size() < 3) return out;
  for (const auto& a : kAbbrevs) {
    const std::string_view lw = a.longWord;
    if (lw.size() > w.size() && lw.substr(0, w.size()) == w) {
      bool have = false;
      for (const auto& o : out) have |= o == a.shortWord;
      if (!have) out.emplace_back(a.shortWord);
    }
  }
  return out;
}

std::string postcodeQuery(std::string_view text) {
  std::string c;
  for (char ch : text) {
    if (ch == ' ') continue;
    if (!std::isalnum(static_cast<unsigned char>(ch))) return "";
    c.push_back(static_cast<char>(std::toupper(static_cast<unsigned char>(ch))));
  }
  if (c.size() < 2 || c.size() > 7) return "";
  // Outward code: 1-2 letters, a digit, then a letter or digit (optional).
  size_t i = 0;
  while (i < c.size() && i < 2 && std::isalpha(static_cast<unsigned char>(c[i]))) ++i;
  if (i == 0 || i >= c.size() || !std::isdigit(static_cast<unsigned char>(c[i]))) return "";
  // Anything after: up to 2 more outward characters, then digit + 2 letters.
  const std::string rest = c.substr(i + 1);
  if (rest.size() > 4) return "";
  for (char ch : rest)
    if (!std::isalnum(static_cast<unsigned char>(ch))) return "";
  return c;
}

bool isFullPostcode(std::string_view c) {
  if (c.size() < 5 || c.size() > 7) return false;
  const size_t n = c.size();
  return std::isdigit(static_cast<unsigned char>(c[n - 3])) && std::isalpha(static_cast<unsigned char>(c[n - 2])) &&
         std::isalpha(static_cast<unsigned char>(c[n - 1])) && !postcodeQuery(c).empty();
}

std::string formatPostcode(std::string_view c) {
  if (c.size() < 5) return std::string(c);
  return std::string(c.substr(0, c.size() - 3)) + " " + std::string(c.substr(c.size() - 3));
}

}  // namespace dm::search
