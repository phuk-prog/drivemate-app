#include "dm/search/search_index.hpp"

#include <fcntl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <queue>
#include <cmath>
#include <cstring>
#include <fstream>
#include <map>
#include <span>
#include <stdexcept>
#include <unordered_map>
#include <unordered_set>

#include "dm/search/houses.hpp"
#include "dm/search/text.hpp"
#include "regions.hpp"

namespace dm::search {
namespace {

constexpr char kMagic[8] = {'D', 'M', 'S', 'R', 'C', 'H', '0', '1'};
constexpr size_t kHeader = 8 + 8 * 4, kEntry = 20, kWord = 8, kPostcode = 16;
// Most rows read for one query word, so a common word stays quick.
constexpr uint32_t kScanCap = 60000;

template <class T>
T load(const uint8_t* p) {
  T v;
  std::memcpy(&v, p, sizeof v);
  return v;
}

size_t align8(size_t n) { return (n + 7) & ~size_t(7); }

struct Row {
  int32_t lat, lon;
  uint32_t name, context;
  uint8_t kind, importance;
};

Row row(const uint8_t* base, uint32_t i) {
  const uint8_t* p = base + size_t(i) * kEntry;
  return {load<int32_t>(p), load<int32_t>(p + 4), load<uint32_t>(p + 8), load<uint32_t>(p + 12), p[16], p[17]};
}

// Does word `w` match query word `alts`? Words already typed must match whole
// (short forms count); the last word, maybe still being typed, may be the
// start of a word. Sets *exact when it matched a whole word.
bool wordMatches(const std::string& w, const std::vector<std::string>& alts, bool last, bool* exact) {
  for (const auto& a : alts) {
    if (w == a) {
      *exact = true;
      return true;
    }
  }
  if (!last) return false;
  for (const auto& a : alts)
    if (w.compare(0, a.size(), a) == 0) {
      *exact = false;
      return true;
    }
  return false;
}

// Do these words cover every query word (each a different word)? Sets
// *lastExact when the last query word matched a whole word. `typing`: the last
// word may still be being typed.
using Words = std::span<const std::string>;
bool covers(const std::vector<std::vector<std::string>>& query, Words have, bool* lastExact, bool typing = true) {
  if (have.size() > 64) have = have.first(64);
  uint64_t used = 0;
  *lastExact = true;
  for (size_t k = 0; k < query.size(); ++k) {
    const bool last = typing && k + 1 == query.size();
    // Prefer a whole-word match for the last word.
    int pick = -1;
    bool pickExact = false;
    for (size_t i = 0; i < have.size(); ++i) {
      if (used >> i & 1) continue;
      bool exact = false;
      if (wordMatches(have[i], query[k], last, &exact) && (pick < 0 || (exact && !pickExact))) {
        pick = static_cast<int>(i);
        pickExact = exact;
      }
    }
    if (pick < 0) return false;
    used |= uint64_t(1) << pick;
    if (last) *lastExact = pickExact;
  }
  return true;
}

// How well the name matches: 0 starts with the query words in order, 1 has
// them in order, 2 in any order, -1 not all in it.
int nameTier(const std::vector<std::vector<std::string>>& q, Words name, bool* lastExact, bool typing = true) {
  if (!covers(q, name, lastExact, typing)) return -1;
  for (size_t s = 0; s + q.size() <= name.size(); ++s) {
    bool ok = true;
    for (size_t k = 0; k < q.size() && ok; ++k) {
      bool e;
      ok = wordMatches(name[s + k], q[k], typing && k + 1 == q.size(), &e);
    }
    if (ok) return s == 0 ? 0 : 1;
  }
  return 2;
}

// Words that say what sort of road it is, in their short forms: on their own they find nothing in particular.
bool isRoadWord(std::string_view w) {
  static constexpr std::string_view kRoad[] = {"st", "rd", "ave", "ln", "dr", "cl", "cres", "pl", "sq", "ter", "gdns", "ct", "gr", "pde", "hwy", "way", "walk"};
  return std::find(std::begin(kRoad), std::end(kRoad), w) != std::end(kRoad);
}

// A place to go has what it is first in its area line ("Station · Paddington, London").
std::pair<std::string_view, std::string_view> whatAndArea(Kind kind, std::string_view context) {
  if (kind != Kind::Poi) return {{}, context};
  const auto dot = context.find(" \xC2\xB7 ");
  return {context.substr(0, dot), dot == std::string_view::npos ? std::string_view() : context.substr(dot + 4)};
}

double kindWeight(Kind k) {
  switch (k) {
    case Kind::City: return 0.0;
    case Kind::Town: return 0.4;
    case Kind::Suburb: return 1.0;
    case Kind::Village: return 0.9;
    case Kind::Postcode: return 0.5;
    case Kind::Street: return 1.2;
    case Kind::Poi: return 1.3;
    case Kind::Address: return 1.1;
    case Kind::Hamlet: return 1.6;
    default: return 2.0;
  }
}

// After how well it matched: nearness (log scale: 1 km vs 2 km matters, 300 vs
// 310 km not), kind and importance.
double otherCost(Kind kind, LatLon pos, std::optional<LatLon> near, uint8_t importance) {
  const double km = near ? distanceM(*near, pos) / 1000.0 : 50.0;
  return std::log2(1.0 + km) * 2.0 + kindWeight(kind) * 2.0 - importance / 32.0;
}

void scoreResult(Result& r, std::optional<LatLon> near, uint8_t importance) {
  if (near) r.distanceM = distanceM(*near, r.pos);
  r.score += otherCost(r.kind, r.pos, near, importance);
}

// A match while many are weighed up: the names are only copied for the best.
struct Found {
  double score;
  uint32_t entry;
  int tier;
};
constexpr size_t kKept = 200;

bool allLetters(std::string_view w) {
  return std::all_of(w.begin(), w.end(), [](char c) { return c >= 'a' && c <= 'z'; });
}

// Every word one slip of the finger from `w`, likeliest first, with how unlikely the slip is (0, 1, 2 ...).
template <class F>
void eachSlip(const std::string& w, F&& offer) {
  const auto give = [&](const std::string& s, int unlikely) {
    if (s != w && !s.empty()) offer(s, unlikely);
  };
  for (size_t k = 0; k + 1 < w.size(); ++k) {
    std::string s = w;
    std::swap(s[k], s[k + 1]);
    give(s, 0);
  }
  for (size_t k = 0; k < w.size(); ++k) give(w.substr(0, k) + w.substr(k + 1), 0);
  // A letter meant twice, then the key next door, then any letter. The first is hardly ever the wrong one.
  for (size_t k = 0; k < w.size(); ++k) give(w.substr(0, k) + w[k] + w.substr(k), 0);
  static constexpr std::string_view kRows[] = {"qwertyuiop", "asdfghjkl", "zxcvbnm"};
  for (size_t k = 1; k < w.size(); ++k)
    for (const auto row : kRows) {
      const size_t at = row.find(w[k]);
      if (at == std::string_view::npos) continue;
      if (at > 0) give(w.substr(0, k) + row[at - 1] + w.substr(k + 1), 0);
      if (at + 1 < row.size()) give(w.substr(0, k) + row[at + 1] + w.substr(k + 1), 0);
    }
  for (size_t k = 1; k <= w.size(); ++k)
    for (char c = 'a'; c <= 'z'; ++c) {
      give(w.substr(0, k) + c + w.substr(k), 0);
      if (k < w.size()) give(w.substr(0, k) + c + w.substr(k + 1), 2);
    }
}

std::string joined(Words w) {
  std::string s;
  for (const auto& x : w) s += (s.empty() ? "" : " ") + x;
  return s;
}

// "The Feathers" is typed "feathers", and "Fox & Hounds" is "fox and hounds": these say nothing about which place.
bool isSmallWord(std::string_view w) { return w == "the" || w == "and" || w == "of" || w == "a"; }
// Between what is looked for and where: "tesco near bristol".
bool isJoiningWord(std::string_view w) { return w == "in" || w == "near" || w == "nr" || w == "at" || w == "by" || w == "around"; }

// "petrol station", "ev charger": a kind of place and no name, so the nearest are meant. Its name in the file, or "".
std::string_view kindMeant(Words w) {
  struct Meant {
    std::string_view kind, words;  // the words with a bar before and after each
  };
  static constexpr Meant kKinds[] = {
      {"Petrol station", "|petrol station|petrol stations|petrol|fuel|fuel station|filling station|garage forecourt|diesel|"},
      {"EV charging", "|ev charging|ev charger|ev chargers|charging point|charging points|charging station|car charger|electric charger|electric car charger|electric car charging|chargers|"},
      {"Car park", "|car park|car parks|carpark|parking|"},
      {"Supermarket", "|supermarket|supermarkets|"},
      {"Pharmacy", "|pharmacy|pharmacies|chemist|chemists|"},
      {"Hospital", "|hospital|hospitals|a and e|accident and emergency|"},
      {"Toilets", "|toilets|toilet|public toilets|public toilet|loo|wc|"},
      {"Cash machine", "|atm|cash machine|cash machines|cashpoint|cash point|"},
      {"Bank", "|bank|banks|"},
      {"Post office", "|post office|post offices|"},
      {"Hotel", "|hotel|hotels|"},
      {"Garage", "|garage|garages|car repair|mechanic|"},
      {"Car wash", "|car wash|"},
      {"Pub", "|pub|pubs|"},
      {"Restaurant", "|restaurant|restaurants|"},
      {"Café", "|cafe|cafes|coffee|coffee shop|"},
      {"Fast food", "|fast food|takeaway|takeaways|take away|"},
      {"Dentist", "|dentist|dentists|"},
      {"Doctors", "|doctors|doctor|gp|doctors surgery|"},
      {"Veterinary", "|vet|vets|veterinary|"},
      {"Library", "|library|libraries|"},
      {"Police", "|police|police station|"},
      {"Station", "|train station|train stations|railway station|station|"},
      {"Bus station", "|bus station|"},
      {"Airport", "|airport|airports|"},
      {"Services", "|services|motorway services|service station|service stations|"},
      {"Campsite", "|campsite|campsites|camping|"},
      {"Caravan site", "|caravan site|caravan park|"},
      {"Fitness centre", "|gym|gyms|"},
      {"Cinema", "|cinema|cinemas|"},
      {"Hardware", "|hardware store|hardware shop|"},
      {"Doityourself", "|diy|diy store|"},
      {"Bakery", "|bakery|bakers|"},
      {"Butcher", "|butcher|butchers|"},
      {"Hairdresser", "|hairdresser|hairdressers|barber|barbers|"},
      {"Recycling centre", "|recycling centre|tip|rubbish tip|household waste|"},
      {"Museum", "|museum|museums|"},
      {"Convenience", "|convenience store|corner shop|"},
      {"Charity", "|charity shop|charity shops|"},
  };
  // As typed: "station" and the like have no short form, "a and e" has.
  std::string typed = joined(w);
  if (typed.empty()) return {};
  if (typed == "a e") typed = "a and e";
  typed = "|" + typed + "|";
  for (const auto& m : kKinds)
    if (m.words.find(typed) != std::string_view::npos) return m.kind;
  return {};
}

// Moves the small words out of the first n and returns how many are left.
size_t dropSmallWords(std::vector<std::string>& w, size_t n) {
  size_t k = 0;
  for (size_t i = 0; i < n; ++i)
    if (!isSmallWord(w[i])) {
      if (k != i) std::swap(w[k], w[i]);
      ++k;
    }
  return k;
}

}  // namespace

const char* kindName(Kind k) {
  static const char* names[] = {"city", "town", "suburb", "village", "hamlet", "locality",
                                "street", "postcode", "poi", "address"};
  const auto i = static_cast<size_t>(k);
  return i < std::size(names) ? names[i] : "place";
}

std::unique_ptr<SearchIndex> SearchIndex::open(const std::string& path) {
  std::unique_ptr<SearchIndex> s(new SearchIndex());
  s->fd_ = ::open(path.c_str(), O_RDONLY | O_CLOEXEC);
  if (s->fd_ < 0) throw std::runtime_error("Cannot open search file: " + path);
  struct stat st {};
  if (fstat(s->fd_, &st) != 0 || st.st_size < static_cast<off_t>(kHeader)) throw std::runtime_error("Search file is incomplete");
  s->size_ = static_cast<size_t>(st.st_size);
  s->map_ = mmap(nullptr, s->size_, PROT_READ, MAP_SHARED, s->fd_, 0);
  if (s->map_ == MAP_FAILED) {
    s->map_ = nullptr;
    throw std::runtime_error("Cannot map search file");
  }
  const auto* b = static_cast<const uint8_t*>(s->map_);
  if (std::memcmp(b, kMagic, 8) != 0) throw std::runtime_error("Not a DriveMate search file");
  s->entries_ = load<uint32_t>(b + 8);
  s->words_ = load<uint32_t>(b + 12);
  s->stringBytes_ = load<uint32_t>(b + 16);
  s->postcodes_ = load<uint32_t>(b + 20);
  size_t at = kHeader;
  auto take = [&](size_t n) {
    at = align8(at);
    if (at + n > s->size_) throw std::runtime_error("Search file is incomplete");
    const uint8_t* p = b + at;
    at += n;
    return p;
  };
  s->entryBase_ = take(size_t(s->entries_) * kEntry);
  s->wordBase_ = take(size_t(s->words_) * kWord);
  s->strings_ = reinterpret_cast<const char*>(take(s->stringBytes_));
  s->postcodeBase_ = take(size_t(s->postcodes_) * kPostcode);
  if (s->stringBytes_ && s->strings_[s->stringBytes_ - 1] != '\0') throw std::runtime_error("Search file is damaged");
  if (const auto houseBytes = load<uint32_t>(b + 24))
    s->houses_ = std::make_unique<Houses>(take(houseBytes), houseBytes, s->strings_, s->stringBytes_, PostcodeTable(s->postcodeBase_, s->postcodes_));
  return s;
}

SearchIndex::SearchIndex() = default;

uint32_t SearchIndex::houseCount() const { return houses_ ? houses_->count() : 0; }

SearchIndex::~SearchIndex() {
  if (map_) munmap(map_, size_);
  if (fd_ >= 0) ::close(fd_);
}

const char* SearchIndex::str(uint32_t off) const { return off < stringBytes_ ? strings_ + off : ""; }

std::string_view SearchIndex::firstWordFrom(std::string_view s) const {
  uint32_t lo = 0, hi = words_;
  while (lo < hi) {
    const uint32_t mid = lo + (hi - lo) / 2;
    if (std::string_view(str(load<uint32_t>(wordBase_ + size_t(mid) * kWord))) < s) lo = mid + 1;
    else hi = mid;
  }
  return lo < words_ ? std::string_view(str(load<uint32_t>(wordBase_ + size_t(lo) * kWord))) : std::string_view();
}

std::pair<uint32_t, uint32_t> SearchIndex::wordRange(std::string_view prefix) const {
  auto wordAt = [&](uint32_t i) { return std::string_view(str(load<uint32_t>(wordBase_ + size_t(i) * kWord))); };
  uint32_t lo = 0, hi = words_;
  while (lo < hi) {
    const uint32_t mid = lo + (hi - lo) / 2;
    if (wordAt(mid) < prefix) lo = mid + 1;
    else hi = mid;
  }
  uint32_t end = lo, h2 = words_;
  // First word that does not start with the prefix.
  while (end < h2) {
    const uint32_t mid = end + (h2 - end) / 2;
    if (wordAt(mid).substr(0, prefix.size()) == prefix) end = mid + 1;
    else h2 = mid;
  }
  return {lo, end};
}

std::pair<uint32_t, uint32_t> SearchIndex::wholeWordRange(std::string_view word) const {
  // The whole word comes first among those that start with it.
  const auto r = wordRange(word);
  uint32_t lo = r.first, hi = r.second;
  while (lo < hi) {
    const uint32_t mid = lo + (hi - lo) / 2;
    if (std::string_view(str(load<uint32_t>(wordBase_ + size_t(mid) * kWord))).size() == word.size()) lo = mid + 1;
    else hi = mid;
  }
  return {r.first, lo};
}

void SearchIndex::searchNames(std::string_view query, std::optional<LatLon> near, std::vector<Result>& out, uint32_t* budget) const {
  const std::vector<std::string> qw = words(query);
  if (qw.empty()) return;
  std::vector<std::vector<std::string>> q;
  for (size_t i = 0; i < qw.size(); ++i) {
    // The last word may still be being typed.
    if (i + 1 == qw.size()) q.push_back(typingAlternatives(qw[i]));
    else q.push_back({qw[i]});
  }
  // Try the query words as the way in, fewest matches first: a name must
  // hold at least one of them.
  struct Way {
    std::vector<std::pair<uint32_t, uint32_t>> ranges;
    uint64_t size = 0;
  };
  std::vector<Way> ways(q.size());
  bool telling = false;  // a word that is not just "road" or "the" is in the file
  for (size_t i = 0; i < q.size(); ++i) {
    for (const auto& a : q[i]) {
      // Only the last word can be the start of a longer one.
      const auto r = i + 1 == q.size() ? wordRange(a) : wholeWordRange(a);
      ways[i].ranges.push_back(r);
      ways[i].size += r.second - r.first;
    }
    telling |= ways[i].size > 0 && !isRoadWord(qw[i]) && !isSmallWord(qw[i]);
  }
  std::vector<size_t> order(q.size());
  for (size_t i = 0; i < order.size(); ++i) order[i] = i;
  std::sort(order.begin(), order.end(), [&](size_t a, size_t b) { return ways[a].size < ways[b].size; });

  std::unordered_set<uint32_t> seen;
  std::vector<Found> found;
  const auto keep = [&] {
    const size_t n = std::min(found.size(), kKept);
    std::partial_sort(found.begin(), found.begin() + static_cast<std::ptrdiff_t>(n), found.end(), [](const Found& a, const Found& b) { return a.score < b.score; });
    for (size_t i = 0; i < n; ++i) out.push_back(result(found[i].entry, found[i].tier, found[i].score, near));
  };
  // A name found by a later word does not have the earlier ones in it, or it would have been found by them: its area
  // must. A quick look at the letters saves splitting up tens of thousands of names ("school", "church").
  std::vector<size_t> tried;
  const auto mayHave = [&](std::string_view context) {
    if (tried.empty()) return true;
    if (std::any_of(context.begin(), context.end(), [](char c) { return c == '\'' || (static_cast<unsigned char>(c) >= 0x80 && c != '\xC2' && c != '\xB7'); })) return true;
    return std::all_of(tried.begin(), tried.end(), [&](size_t k) {
      const std::string& w = q[k].front();
      return std::search(context.begin(), context.end(), w.begin(), w.end(), [](char a, char b) { return (a >= 'A' && a <= 'Z' ? a + 32 : a) == b; }) != context.end();
    });
  };
  // Thousands of names share one area line, so each is looked at once.
  std::unordered_map<uint32_t, bool> areas;
  const auto areaMayHave = [&](uint32_t context) {
    if (tried.empty()) return true;
    const auto [it, fresh] = areas.try_emplace(context, false);
    if (fresh) it->second = mayHave(str(context));
    return it->second;
  };
  // Used again for every name read: the name's words, then what it is and its area's when they are needed.
  std::vector<std::string> have, more;
  const auto append = [&](size_t n, std::string_view text) {
    const size_t m = words(text, more);
    if (have.size() < n + m) have.resize(n + m);
    for (size_t i = 0; i < m; ++i) have[n + i] = more[i];
    // The list may have moved: never ask for its place in the same breath as adding to it.
    return Words(have.data(), n + m);
  };
  for (size_t oi = 0; oi < order.size(); ++oi) {
    const Way& w = ways[order[oi]];
    // Not a short form, which the area may have in full ("st" for "Street").
    const auto tell = [&] {
      const auto& a = q[order[oi]];
      if (a.size() == 1 && a[0].size() >= 3 && !isRoadWord(a[0]) && !isShortForm(a[0])) tried.push_back(order[oi]);
    };
    if (w.size == 0) {
      tell(), areas.clear();
      continue;
    }
    // "road" is in half a million names, and the other words have been tried.
    if (telling && (isRoadWord(qw[order[oi]]) || isSmallWord(qw[order[oi]])) && (order[oi] + 1 < q.size() || !found.empty())) continue;
    // "salter c": the names with "salter" have been read, and half a million start with "c". The next letter is being typed.
    if (telling && !found.empty() && order[oi] + 1 == q.size() && qw.back().size() < 3 && allLetters(qw.back())) continue;
    uint32_t read = 0;
    // One word that is in tens of thousands of names ("par"): most are too far off to be among the best, and need no reading.
    const bool single = q.size() == 1, many = near && !budget && w.size > 3'000;
    std::priority_queue<double> best;  // the scores of the best so far, the worst of them on top
    for (size_t range = 0; range < w.ranges.size(); ++range) {
      const auto& r = w.ranges[range];
      const uint32_t wholeTo = many && single ? wholeWordRange(q[0][range]).second : 0;
      for (uint32_t k = r.first; k < r.second && read < (many && single ? 3 * kScanCap : kScanCap); ++k, ++read) {
        if (budget && (*budget)-- <= 1) {
          *budget = 0;
          return keep();
        }
        const uint32_t e = load<uint32_t>(wordBase_ + size_t(k) * kWord + 4);
        if (e >= entries_) continue;
        const Row rw = row(entryBase_, e);
        if (!areaMayHave(rw.context) || (order.size() > 1 && !seen.insert(e).second)) continue;
        if (many && best.size() >= 100) {
          // The very best that this one could score, by the rules below: its name whole only if it is a single word.
          const auto kind = static_cast<Kind>(rw.kind);
          const double least = otherCost(kind, {rw.lat / 1e6, rw.lon / 1e6}, near, rw.importance) - 3.0 * static_cast<double>(q.size());
          if (least - (kind == Kind::City ? 47.0 : kind == Kind::Town ? 17.0 : 7.0) > best.top()) continue;
          const bool whole = !single || (k < wholeTo && std::string_view(str(rw.name)).find(' ') == std::string_view::npos);
          if (!whole && least + (k < wholeTo ? 0.0 : 12.0) > best.top()) continue;
        }
        // Most names with "park" in them have no word like "lane": seen without taking them apart.
        bool may = true;
        for (size_t i = 0; i < q.size() && may; ++i)
          may = i == order[oi] || mayStart(str(rw.name), q[i]) || mayStart(str(rw.context), q[i]);
        if (!may) continue;
        const Kind kind = static_cast<Kind>(rw.kind);
        const size_t nameCount = words(str(rw.name), have);
        const auto [what, area] = whatAndArea(kind, str(rw.context));
        bool lastExact = true;
        int tier = nameTier(q, Words(have.data(), nameCount), &lastExact);
        if (tier < 0 && !what.empty()) {
          // "paddington station": the name and what it is.
          const Words both = append(nameCount, what);
          // Just that, and no more: as good as its name (the station, not "Paddington Station Car Park").
          if (covers(q, both, &lastExact)) tier = std::equal(both.begin(), both.end(), qw.begin(), qw.end()) ? 0 : 2;
        }
        if (tier < 0) {
          // The rest may name the area ("high st bath").
          if (!covers(q, append(nameCount, area), &lastExact)) continue;
          tier = 3;
        }
        static constexpr double kTierCost[] = {0, 4, 8, 14};
        double score = kTierCost[tier];
        // Only the start of a word matched ("bath" in "Bathurst"): weaker than a whole-word match anywhere.
        if (!lastExact) score += 12;
        // The whole name typed ("bedminster"): the place itself before streets named after it.
        // A town before its station or hotel of the same name.
        if (tier == 0 && nameCount == qw.size() && lastExact) score -= kind == Kind::Poi ? 2 : 7;
        // A city or a big town by its whole name is what is meant, however far away: "leeds" typed in Bristol is
        // not the Leeds Building Society there.
        if (tier == 0 && nameCount == qw.size() && lastExact && (kind == Kind::City || kind == Kind::Town)) score -= kind == Kind::City ? 40 : 10;
        // A typed word names its area too ("edinburgh castle" -> the one in Edinburgh).
        if (tier < 3) {
          const size_t m = words(area, more);
          for (size_t i = 0; i < m; ++i)
            for (const auto& qword : qw)
              if (more[i] == qword) score -= 3;
        }
        found.push_back({score + otherCost(kind, {rw.lat / 1e6, rw.lon / 1e6}, near, rw.importance), e, tier});
        if (many) {
          best.push(found.back().score);
          if (best.size() > 100) best.pop();
        }
      }
    }
    // Enough good matches from the rarest word: stop.
    if (found.size() >= 50) break;
    if (w.size < kScanCap) tell(), areas.clear();  // all of them were read
  }
  keep();
}

Result SearchIndex::result(uint32_t entry, int tier, double score, std::optional<LatLon> near) const {
  const Row rw = row(entryBase_, entry);
  Result r;
  r.name = str(rw.name);
  r.context = str(rw.context);
  r.kind = static_cast<Kind>(rw.kind);
  r.pos = {rw.lat / 1e6, rw.lon / 1e6};
  if (near) r.distanceM = distanceM(*near, r.pos);
  r.tier = tier;
  r.score = score;
  return r;
}

void SearchIndex::gatherPlaces() const {
  std::call_once(placesOnce_, [this] {
    std::vector<std::string> w;
    for (uint32_t i = 0; i < entries_; ++i) {
      const uint8_t* p = entryBase_ + size_t(i) * kEntry;
      if (p[16] > static_cast<uint8_t>(Kind::Locality)) continue;
      if (p[16] <= static_cast<uint8_t>(Kind::Village)) places_.push_back(i);
      const size_t n = words(str(load<uint32_t>(p + 8)), w);
      if (n == 0) continue;
      placeNames_.push_back({static_cast<uint32_t>(placeText_.size()), i});
      placeText_ += joined(Words(w.data(), n));
      placeText_.push_back('\0');
    }
    std::sort(placeNames_.begin(), placeNames_.end(), [this](const PlaceName& a, const PlaceName& b) {
      const int c = std::strcmp(placeText_.c_str() + a.text, placeText_.c_str() + b.text);
      return c != 0 ? c < 0 : a.entry < b.entry;
    });
  });
}

// Places whose name, as words() has it, starts with `key`: the ones called just that come first.
std::span<const SearchIndex::PlaceName> SearchIndex::placesStarting(std::string_view key) const {
  gatherPlaces();
  const auto text = [this](const PlaceName& p) { return std::string_view(placeText_.c_str() + p.text); };
  const auto from = std::partition_point(placeNames_.begin(), placeNames_.end(), [&](const PlaceName& p) { return text(p) < key; });
  const auto to = std::partition_point(from, placeNames_.end(), [&](const PlaceName& p) { return text(p).substr(0, key.size()) == key; });
  return {from, to};
}

void SearchIndex::placesCalled(std::string_view key, std::optional<LatLon> near, double cost, std::vector<Result>& out) const {
  gatherPlaces();
  auto p = std::partition_point(placeNames_.begin(), placeNames_.end(), [&](const PlaceName& x) { return placeText_.c_str() + x.text < key; });
  for (; p != placeNames_.end() && placeText_.c_str() + p->text == key; ++p) {
    const Row rw = row(entryBase_, p->entry);
    const Kind kind = static_cast<Kind>(rw.kind);
    out.push_back(result(p->entry, 0, cost + otherCost(kind, {rw.lat / 1e6, rw.lon / 1e6}, near, rw.importance), near));
  }
}

void SearchIndex::placesMeantBySlip(const std::vector<std::string>& typed, std::optional<LatLon> near, std::vector<Result>& out) const {
  for (size_t i = 0; i < typed.size(); ++i) {
    if (typed[i].size() < 3 || !allLetters(typed[i])) continue;
    std::string before, after;
    for (size_t j = 0; j < i; ++j) before += typed[j] + " ";
    for (size_t j = i + 1; j < typed.size(); ++j) after += " " + typed[j];
    eachSlip(typed[i], [&](const std::string& s, int unlikely) {
      const size_t had = out.size();
      placesCalled(before + std::string(shortForm(s)) + after, near, unlikely * 1.5, out);
      // A city is likelier meant than a village.
      for (size_t k = had; k < out.size(); ++k) out[k].score -= out[k].kind == Kind::City ? 6 : out[k].kind == Kind::Town ? 3 : 0;
    });
  }
  std::sort(out.begin(), out.end(), [](const Result& a, const Result& b) { return a.score < b.score; });
  // The same place by two slips (a letter doubled is also a letter too many).
  std::vector<Result> once;
  for (auto& r : out)
    if (once.size() < 3 && std::none_of(once.begin(), once.end(), [&](const Result& o) { return o.name == r.name && distanceM(o.pos, r.pos) < 300; })) once.push_back(std::move(r));
  out = std::move(once);
}

// The places that words typed after (or before) a street or shop may mean: all the Newports. `typing`: the last word
// may be only begun.
void SearchIndex::placesMeant(std::span<const std::string> typed, bool typing, std::vector<Where>& out) const {
  const std::string key = joined(typed);
  const auto add = [&](uint32_t entry, double cost) {
    const Row rw = row(entryBase_, entry);
    const Kind kind = static_cast<Kind>(rw.kind);
    if (kind > Kind::Hamlet) return;
    Where w;
    w.pos = {rw.lat / 1e6, rw.lon / 1e6};
    w.name = str(rw.name);
    // As far as its houses go, from how many live there, and how far away people still give it as their town: letters
    // to a village ten miles out say "Exeter".
    w.sizeKm = std::max(1.5, std::sqrt(std::pow(10.0, rw.importance / 30.0)) / 105.0);
    w.reachKm = kind == Kind::City ? std::max(30.0, w.sizeKm * 1.5) : kind == Kind::Town ? 22 : kind == Kind::Hamlet ? 5 : 8;
    // The bigger of two with one name is likelier meant.
    w.cost = cost + 21 + kindWeight(kind) * 4 - rw.importance / 16.0;
    out.push_back(w);
  };
  const size_t before = out.size();
  // "burton on trent" for Burton upon Trent, and the other way round.
  for (size_t n = 1; n + 1 < typed.size(); ++n)
    if (typed[n] == "on" || typed[n] == "upon") {
      std::vector<std::string> other(typed.begin(), typed.end());
      other[n] = typed[n] == "on" ? "upon" : "on";
      const std::string want = joined(other);
      for (const PlaceName& p : placesStarting(want))
        if (placeText_[p.text + want.size()] == '\0') add(p.entry, 0);
    }
  std::vector<uint32_t> begun;
  if (typed.size() > 1 || key.size() > 1)
    for (const PlaceName& p : placesStarting(key)) {
      const char next = placeText_[p.text + key.size()];
      const auto kind = static_cast<Kind>(entryBase_[size_t(p.entry) * kEntry + 16]);
      if (next == '\0') add(p.entry, 0);
      // "newcastle" for Newcastle upon Tyne, "bexhill" for Bexhill-on-Sea.
      else if (next == ' ' && kind <= Kind::Town) add(p.entry, 3);
      else if (kind <= Kind::Town) begun.push_back(p.entry);
    }
  // The file may have the short name of it: "letchworth garden city", "st leonards on sea".
  static constexpr std::string_view kEndings[] = {"on", "upon", "under", "next", "garden", "super", "regis", "spa", "minster"};
  for (size_t n = 1; n < typed.size() && out.size() == before; ++n)
    if (std::find(std::begin(kEndings), std::end(kEndings), typed[n]) != std::end(kEndings))
      for (const PlaceName& p : placesStarting(joined(typed.first(n))))
        if (placeText_[p.text + joined(typed.first(n)).size()] == '\0') add(p.entry, 3);
  static const std::unordered_map<std::string, const Region*> regions = [] {
    std::unordered_map<std::string, const Region*> m;
    for (const Region& r : kRegions) {
      auto name = words(r.name);
      m[joined(name)] = &r;
      if (name.front() != "county") continue;
      name.front() = "co";  // "co durham"
      m[joined(name)] = &r;
    }
    return m;
  }();
  if (const auto r = regions.find(key); r != regions.end()) {
    // The county, not the hamlet of Kent in Hampshire. But Durham is a city too.
    if (std::none_of(out.begin() + static_cast<std::ptrdiff_t>(before), out.end(), [](const Where& w) { return w.reachKm > 20; })) out.resize(before);
    out.push_back({{r->second->lat, r->second->lon}, {}, r->second->km, r->second->km * 1.1, 14, true});
  }
  if (typing && out.size() == before && typed.back().size() >= 3) {
    std::sort(begun.begin(), begun.end(), [this](uint32_t a, uint32_t b) { return row(entryBase_, a).importance > row(entryBase_, b).importance; });
    if (begun.size() > 6) begun.resize(6);
    for (uint32_t e : begun) add(e, 6);
  }
}

// What is called `thing` in or near any of these places.
void SearchIndex::searchIn(std::vector<std::string> thing, bool typing, const std::vector<Where>& where, double cost, std::optional<LatLon> near, std::vector<Result>& out,
                           uint32_t* budget) const {
  // The small words are kept when there is nothing else to go by ("the street"); "road" alone is nothing at all.
  const auto weak = [](const std::string& w) { return isRoadWord(w) || isSmallWord(w); };
  // But "grove road" and "park avenue" are names, though every word of them is a kind of road.
  const bool roads = thing.size() > 1 && std::all_of(thing.begin(), thing.end(), [](const std::string& w) { return isRoadWord(w); });
  const bool small = !roads && std::all_of(thing.begin(), thing.end(), weak);
  if (small && std::none_of(thing.begin(), thing.end(), [](const std::string& w) { return isSmallWord(w); })) return;
  if (!small) thing.resize(dropSmallWords(thing, thing.size()));
  std::vector<std::vector<std::string>> q;
  for (size_t i = 0; i < thing.size(); ++i) q.push_back(typing && i + 1 == thing.size() ? typingAlternatives(thing[i]) : std::vector<std::string>{thing[i]});
  // "sussex c": a single letter is in half a million names, and the next one is being typed.
  if (typing && q.size() == 1 && thing[0].size() < 3 && allLetters(thing[0])) return;
  std::vector<Found> found;
  std::unordered_set<uint32_t> seen;
  std::vector<std::string> have, more;
  uint32_t spent = 0;
  for (size_t i = 0; i < q.size(); ++i) {
    if (isRoadWord(thing[i]) && !(roads && i == 0)) continue;
    // One or two letters of a word start half the names there are, and the words before them have been looked up.
    if (typing && i > 0 && i + 1 == q.size() && thing[i].size() < 3 && !weak(thing[i - 1])) continue;
    for (const auto& a : q[i]) {
      const auto r = typing && i + 1 == q.size() ? wordRange(a) : wholeWordRange(a);
      for (uint32_t k = r.first; k < r.second; ++k) {
        if (budget && (k & 7) == 0 && ++spent >= *budget) break;
        const uint32_t e = load<uint32_t>(wordBase_ + size_t(k) * kWord + 4);
        if (e >= entries_) continue;
        // Where it is comes first: nearly all are somewhere else, and that needs no reading of names.
        const Row rw = row(entryBase_, e);
        const LatLon pos{rw.lat / 1e6, rw.lon / 1e6};
        double best = 1e9;
        for (const Where& w : where) {
          if (std::fabs(pos.lat - w.pos.lat) * 111.0 > w.reachKm) continue;
          const double km = distanceM(pos, w.pos) / 1000.0;
          if (km > w.reachKm) continue;
          double c = w.cost;
          // Out of the town it soon stops being "in" it, even when it is nearer to the car.
          if (!w.region) c += 3 * std::log2(1 + km / w.sizeKm) + std::max(0.0, km - 2 * w.sizeKm - 3);
          // Its own line names the place.
          if (!w.name.empty() && std::string_view(str(rw.context)).find(w.name) != std::string_view::npos) c -= 3;
          best = std::min(best, c);
        }
        if (best >= 1e9 || !seen.insert(e).second) continue;
        ++spent;
        const Kind kind = static_cast<Kind>(rw.kind);
        const auto [what, area] = whatAndArea(kind, str(rw.context));
        size_t n = words(str(rw.name), have);
        if (!small) n = dropSmallWords(have, n);
        bool lastExact = true;
        int tier = nameTier(q, Words(have.data(), n), &lastExact, typing);
        const bool whole = tier == 0 && lastExact && n == q.size();
        for (const auto text : {what, area}) {
          if (tier >= 0) break;
          const size_t m = words(text, more);
          if (have.size() < n + m) have.resize(n + m);
          for (size_t j = 0; j < m; ++j) have[n + j] = more[j];
          n += m;
          if (covers(q, Words(have.data(), n), &lastExact, typing)) tier = text.data() == what.data() ? 2 : 3;
        }
        if (tier < 0 || (small && tier > 1)) continue;  // "the street" is not a church of St Thomas the Martyr
        static constexpr double kTierCost[] = {0, 4, 8, 12};
        double score = best + cost + kTierCost[tier] + (lastExact ? 0 : 12);
        // "ashford kent" is the town before the roads called after it.
        if (whole) score -= kind <= Kind::Town ? 17 : 7;
        found.push_back({score + otherCost(kind, pos, near, rw.importance), e, 3});
      }
    }
  }
  if (budget) *budget -= std::min(*budget, spent);
  const size_t n = std::min(found.size(), kKept);
  std::partial_sort(found.begin(), found.begin() + static_cast<std::ptrdiff_t>(n), found.end(), [](const Found& a, const Found& b) { return a.score < b.score; });
  for (size_t i = 0; i < n; ++i) out.push_back(result(found[i].entry, found[i].tier, found[i].score, near));
}

// What may have been meant, each with one word put right, those soonest read first. A word being in the file does not make it right: among
// millions of names of shops there is a "Clsoe" and a "Raod". Only one that is there often is taken as it is.
std::vector<std::string> SearchIndex::corrected(std::string_view query, Slips how) const {
  const bool begun = how.begun;
  constexpr size_t kMost = 120;
  constexpr uint32_t kOften = 60;
  const std::vector<std::string> qw = words(query);
  struct Meant {
    std::string query;
    uint64_t cost;
  };
  std::vector<Meant> all;
  std::vector<uint32_t> often(qw.size());  // how often each word is there
  for (size_t i = 0; i < qw.size(); ++i) {
    const auto r = wholeWordRange(qw[i]);
    often[i] = r.second - r.first;
  }
  if (how.road && qw.size() < 2) return {};
  for (size_t i = (begun || how.road) && !qw.empty() ? qw.size() - 1 : 0; i < qw.size(); ++i) {
    const std::string& w = qw[i];
    if (w.size() < 3 || !allLetters(w) || (often[i] >= kOften && !how.none && !how.road) || isRoadWord(w)) continue;
    // "stre" is on its way to "street": nothing to put right.
    if (how.road && typingAlternatives(w).size() > 1) continue;
    // The other words narrow it down too.
    uint64_t others = ~uint64_t(0);
    for (size_t j = 0; j < qw.size(); ++j)
      if (j != i && !isRoadWord(qw[j]) && !isSmallWord(qw[j])) others = std::min<uint64_t>(others, often[j]);
    if (others == 0) continue;  // another word is wrong as well: this one alone mends nothing
    std::vector<std::string> tried;
    eachSlip(w, [&](const std::string& slip, int unlikely) {
      // As the index has it: "south" is kept as "s".
      const std::string t(shortForm(slip));
      if (how.road && !isRoadWord(t)) return;
      const std::string_view there = firstWordFrom(t);
      if ((begun ? there.substr(0, t.size()) != t : there != t) || std::find(tried.begin(), tried.end(), t) != tried.end()) return;
      tried.push_back(t);
      const auto r = begun ? wordRange(t) : wholeWordRange(t);
      const uint64_t size = r.second - r.first;
      if (size == 0 || (!how.none && size * 4 < often[i])) return;  // much rarer than what was typed
      std::string q;
      for (size_t j = 0; j < qw.size(); ++j) q += (j ? " " : "") + (j == i ? t : qw[j]);
      all.push_back({std::move(q), std::min(others, isRoadWord(t) ? others : size) + static_cast<uint64_t>(unlikely) * 300});
    });
  }
  std::stable_sort(all.begin(), all.end(), [](const Meant& a, const Meant& b) { return a.cost < b.cost; });
  if (all.size() > kMost) all.resize(kMost);
  std::vector<std::string> out;
  for (auto& m : all) out.push_back(std::move(m.query));
  return out;
}

void SearchIndex::calledAll(std::string_view query, std::optional<LatLon> near, double cost, std::vector<Result>& out, uint32_t* budget) const {
  const std::vector<std::string> qw = words(query);
  std::pair<uint32_t, uint32_t> in{0, 0};
  std::vector<std::vector<std::string>> q;
  for (const auto& w : qw) {
    q.push_back({w});
    const auto r = wholeWordRange(w);
    if (r.first == r.second) return;
    if (in.first == in.second || r.second - r.first < in.second - in.first) in = r;
  }
  std::vector<Found> found;
  std::vector<std::string> have;
  uint32_t passed = 0;
  for (uint32_t k = in.first; k < in.second && *budget > 0; ++k) {
    const uint32_t e = load<uint32_t>(wordBase_ + size_t(k) * kWord + 4);
    if (e >= entries_) continue;
    const Row rw = row(entryBase_, e);
    const LatLon pos{rw.lat / 1e6, rw.lon / 1e6};
    // Where there are thousands only those around here are looked at: that alone takes no reading of names.
    if (near && in.second - in.first > 2'000 && std::fabs(pos.lat - near->lat) > 0.5) {
      if ((++passed & 15) == 0) --*budget;
      continue;
    }
    --*budget;
    const size_t n = words(str(rw.name), have);
    bool whole = true;
    const int tier = nameTier(q, Words(have.data(), n), &whole, false);
    if (tier < 0) continue;
    const Kind kind = static_cast<Kind>(rw.kind);
    found.push_back({cost + (tier == 0 && n == qw.size() ? 0.0 : 6.0) + otherCost(kind, pos, near, rw.importance), e, 3});
  }
  const size_t n = std::min<size_t>(found.size(), 10);
  std::partial_sort(found.begin(), found.begin() + static_cast<std::ptrdiff_t>(n), found.end(), [](const Found& a, const Found& b) { return a.score < b.score; });
  for (size_t i = 0; i < n; ++i) {
    Result r = result(found[i].entry, found[i].tier, found[i].score, near);
    if (std::none_of(out.begin(), out.end(), [&](const Result& o) { return o.name == r.name && distanceM(o.pos, r.pos) < 300; })) out.push_back(std::move(r));
  }
}

void SearchIndex::searchPostcodes(std::string_view compact, std::optional<LatLon> near, std::vector<Result>& out) const {
  if (!postcodes_) return;
  auto codeAt = [&](uint32_t i) {
    const char* p = reinterpret_cast<const char*>(postcodeBase_ + size_t(i) * kPostcode);
    std::string_view v(p, 8);
    return v.substr(0, v.find(' '));
  };
  uint32_t lo = 0, hi = postcodes_;
  while (lo < hi) {
    const uint32_t mid = lo + (hi - lo) / 2;
    if (codeAt(mid) < compact) lo = mid + 1;
    else hi = mid;
  }
  // Whole postcode: that one. Part of one: one per sector in order
  // (BS1 -> BS1 1.., BS1 2.., ...). "BS1" means BS1, not BS10-BS16, unless
  // there is no BS1.
  const bool full = isFullPostcode(compact);
  for (int pass = 0; pass < 2; ++pass) {
    int n = 0;
    std::string lastSector;
    for (uint32_t i = lo; i < postcodes_ && n < 30; ++i) {
      const std::string_view c = codeAt(i);
      if (c.substr(0, compact.size()) != compact) break;
      if (full && c != compact) break;
      const std::string_view outward = c.substr(0, c.size() - 3);
      if (pass == 0 && !full && outward != compact && compact.size() <= outward.size()) continue;
      const std::string sector(c.substr(0, c.size() - 2));
      if (!full && sector == lastSector) continue;
      lastSector = sector;
      const uint8_t* p = postcodeBase_ + size_t(i) * kPostcode;
      Result r;
      r.name = full ? formatPostcode(c) : formatPostcode(c).substr(0, outward.size() + 2);
      r.kind = Kind::Postcode;
      r.pos = {load<int32_t>(p + 8) / 1e6, load<int32_t>(p + 12) / 1e6};
      r.tier = full ? 0 : 1;
      r.context = nearestPlace(r.pos);
      scoreResult(r, near, 128);
      if (!full) r.score = 50 + n;  // keep postcode order
      out.push_back(std::move(r));
      ++n;
    }
    if (n > 0 || full) break;
  }
}

void SearchIndex::searchPostcodeArea(std::string_view compact, std::optional<LatLon> near, std::vector<Result>& out) const {
  const auto a = PostcodeTable(postcodeBase_, postcodes_).area(compact);
  if (!a) return;
  Result r;
  r.name = a->name + " area";
  const std::string town = nearestPlace(a->pos);
  r.context = formatPostcode(compact) + " is not on the map" + (town.empty() ? "" : " \xC2\xB7 " + town);
  r.kind = Kind::Locality;  // not a postcode: the app would call it one
  r.pos = a->pos;
  r.tier = 3;
  scoreResult(r, near, 0);
  out.push_back(std::move(r));
}

std::string SearchIndex::nearestPlace(LatLon at) const {
  gatherPlaces();
  // A town or city counts from further away than a village or suburb: a
  // postcode on the edge of Chorley is "Chorley", not the hamlet next door.
  const double lat6 = at.lat * 1e6, lon6 = at.lon * 1e6;
  const double box = 0.09 * 1e6;  // about 6 miles
  double best = 1e18;
  uint32_t bestI = UINT32_MAX;
  for (uint32_t i : places_) {
    const uint8_t* p = entryBase_ + size_t(i) * kEntry;
    const int32_t lat = load<int32_t>(p), lon = load<int32_t>(p + 4);
    if (std::fabs(lat - lat6) > box || std::fabs(lon - lon6) > box * 1.7) continue;
    const double d = distanceM(at, {lat / 1e6, lon / 1e6});
    const uint8_t k = p[16];
    const double reach = k == static_cast<uint8_t>(Kind::City) ? 9000 : k == static_cast<uint8_t>(Kind::Town) ? 5000 : 2000;
    if (d > reach) continue;
    const double cost = d / reach;
    if (cost < best) {
      best = cost;
      bestI = i;
    }
  }
  return bestI == UINT32_MAX ? "" : str(load<uint32_t>(entryBase_ + size_t(bestI) * kEntry + 8));
}

std::vector<Result> SearchIndex::nearby(const std::vector<std::string>& kinds, LatLon near, double radiusM,
                                        size_t limit) const {
  std::vector<Result> out;
  // A box first (cheap), then the true distance.
  const double dLat = radiusM / 111000.0 * 1e6, dLon = radiusM / (111000.0 * std::cos(near.lat * kRad)) * 1e6;
  const double lat6 = near.lat * 1e6, lon6 = near.lon * 1e6;
  for (uint32_t i = 0; i < entries_; ++i) {
    const uint8_t* p = entryBase_ + size_t(i) * kEntry;
    if (p[16] != static_cast<uint8_t>(Kind::Poi)) continue;
    const int32_t lat = load<int32_t>(p), lon = load<int32_t>(p + 4);
    if (std::fabs(lat - lat6) > dLat || std::fabs(lon - lon6) > dLon) continue;
    const std::string_view ctx = str(load<uint32_t>(p + 12));
    bool match = false;
    for (const auto& k : kinds)
      if (ctx.substr(0, k.size()) == k && (ctx.size() == k.size() || ctx[k.size()] == ' ')) match = true;
    if (!match) continue;
    Result r;
    r.name = str(load<uint32_t>(p + 8));
    r.context = std::string(ctx);
    r.kind = Kind::Poi;
    r.pos = {lat / 1e6, lon / 1e6};
    r.distanceM = distanceM(near, r.pos);
    if (r.distanceM > radiusM) continue;
    r.score = r.distanceM;
    out.push_back(std::move(r));
  }
  std::sort(out.begin(), out.end(), [](const Result& a, const Result& b) { return a.score < b.score; });
  if (out.size() > limit) out.resize(limit);
  return out;
}

std::vector<Result> SearchIndex::search(std::string_view query, std::optional<LatLon> near, size_t limit) const {
  std::vector<const SearchIndex*> one{this};
  return searchAll(one, query, near, limit);
}

// "bromfield street cardiff": the street's own line has only the nearest suburb and town, but people type the town that
// is on their letters. So some of the words may be a place, and the rest is looked for in and around it.
void searchWithPlace(const std::vector<const SearchIndex*>& indexes, std::string_view query, std::optional<LatLon> near, std::vector<Result>& out, uint32_t* budget) {
  const std::vector<std::string> w = words(query);
  if (w.size() < 2 || w.size() > 12) return;
  const Words all(w);
  // After a comma the rest is surely a place ("tesco, street").
  std::vector<size_t> commas;
  for (size_t i = 0; i < query.size(); ++i)
    if (query[i] == ',') commas.push_back(words(query.substr(0, i)).size());
  const auto places = [&](size_t from, size_t to, bool typing) {
    std::vector<SearchIndex::Where> r;
    // "high street" is not something called "high" in the village of Street, but "high street street" is there.
    if (to - from == 1 && isRoadWord(w[from]) && from > 0 && std::find(commas.begin(), commas.end(), from) == commas.end() &&
        std::none_of(w.begin(), w.begin() + static_cast<std::ptrdiff_t>(from), [](const std::string& x) { return isRoadWord(x); }))
      return r;
    for (const SearchIndex* ix : indexes) ix->placesMeant(all.subspan(from, to - from), typing, r);
    return r;
  };
  const auto look = [&](size_t from, size_t to, bool typing, const std::vector<SearchIndex::Where>& where, double cost) {
    while (to > from && isJoiningWord(w[to - 1])) --to;
    while (to > from && isJoiningWord(w[from])) ++from;
    if (to == from || where.empty()) return;
    for (const SearchIndex* ix : indexes) ix->searchIn({w.begin() + static_cast<std::ptrdiff_t>(from), w.begin() + static_cast<std::ptrdiff_t>(to)}, typing, where, cost, near, out, budget);
  };
  // The whole of it is a place ("weston super mare", "east sussex").
  if (!places(0, w.size(), false).empty()) return;
  const size_t before = out.size();
  // The place at the end, as most people type it: the longest name first ("stoke on trent", not Trent). Then with its
  // last word only begun ("high street brist").
  constexpr size_t kMostWords = 5;
  for (const bool typing : {false, true})
    for (size_t n = std::min(kMostWords, w.size() - 1); n >= 1 && out.size() == before; --n) {
      const size_t at = w.size() - n;
      const auto outer = places(at, w.size(), typing);
      if (outer.empty()) continue;
      look(0, at, false, outer, 0);
      // A smaller place before it: "high street, keynsham, bristol", "station road, ashford, kent".
      for (size_t m = std::min(kMostWords, at - 1); at > 1 && m >= 1; --m) {
        auto inner = places(at - m, at, false);
        std::erase_if(inner, [&](const auto& i) { return std::none_of(outer.begin(), outer.end(), [&](const auto& o) { return distanceM(i.pos, o.pos) < o.reachKm * 1000; }); });
        if (inner.empty()) continue;
        look(0, at - m, false, inner, -3);
        break;
      }
    }
  // The place first: "bristol, high street".
  for (size_t n = std::min(kMostWords, w.size() - 1); n >= 1 && out.size() == before; --n) look(n, w.size(), true, places(0, n, false), 4);
}

std::vector<Result> searchFresh(const std::vector<const SearchIndex*>& indexes, std::string_view query, std::optional<LatLon> near, size_t limit);

std::vector<Result> searchAll(const std::vector<const SearchIndex*>& indexes, std::string_view query, std::optional<LatLon> near, size_t limit) {
  if (indexes.empty()) return {};
  constexpr size_t kMost = 24;
  constexpr double kSameM = 50;  // the distances in an answer are good for so far
  const SearchIndex& first = *indexes.front();
  {
    std::lock_guard lock(first.keptLock_);
    for (const auto& k : first.kept_)
      if (k.query == query && k.files == indexes && k.limit == limit && k.near.has_value() == near.has_value() && (!near || distanceM(*near, *k.near) < kSameM)) return k.out;
  }
  auto out = searchFresh(indexes, query, near, limit);
  std::lock_guard lock(first.keptLock_);
  first.kept_.push_front({std::string(query), indexes, near, limit, out});
  if (first.kept_.size() > kMost) first.kept_.pop_back();
  return out;
}

std::vector<Result> searchFresh(const std::vector<const SearchIndex*>& indexes, std::string_view query, std::optional<LatLon> near, size_t limit) {
  std::vector<Result> out;
  std::string trimmed(query);
  while (!trimmed.empty() && trimmed.back() == ' ') trimmed.pop_back();
  if (trimmed.size() < 2) return out;
  const std::string pc = postcodeQuery(trimmed);
  // "12 High Street Bath": the house, before anything else that has these words. Nothing else when it is that house.
  std::vector<Result> houses;
  bool sure = false;
  if (pc.empty())
    if (const auto q = houseQuery(trimmed)) houses = searchHouses(indexes, *q, near, &sure);
  for (const SearchIndex* ix : indexes) {
    if (sure) break;
    if (!pc.empty()) ix->searchPostcodes(pc, near, out);
    // A postcode-looking query that is a whole postcode needs nothing else.
    if (pc.empty() || !isFullPostcode(pc)) ix->searchNames(trimmed, near, out);
  }
  if (out.empty() && isFullPostcode(pc))
    for (const SearchIndex* ix : indexes)
      if (out.empty()) ix->searchPostcodeArea(pc, near, out);
  const size_t plain = out.size();
  if (pc.empty() && houses.empty()) searchWithPlace(indexes, trimmed, near, out, nullptr);
  const bool inPlace = out.size() > plain, asIs = !out.empty();
  // Likeliest first, and only so much reading: this runs as each letter is typed.
  const auto putRight = [&](std::vector<Result>& into, SearchIndex::Slips how) {
    uint32_t budget = 40'000;
    for (const SearchIndex* ix : indexes) {
      const auto meant = ix->corrected(trimmed, how);
      for (const std::string& q : meant) ix->calledAll(q, near, 0.0, into, &budget);
      if (how.road) continue;
      uint32_t left = 15'000;
      if (into.empty())  // with a place behind it
        for (const std::string& q : meant)
          if (left > 0) searchWithPlace({ix}, q, near, into, &left);
      if (into.empty())
        for (const std::string& q : ix->corrected(trimmed, {.begun = true}))
          if (left > 0) ix->searchNames(q, near, into, &left);
    }
  };
  if (!asIs && houses.empty()) {
    putRight(out, {});
    if (out.empty()) putRight(out, {.none = true});
  }
  const auto better = [](const Result& a, const Result& b) { return a.score < b.score; };
  std::sort(out.begin(), out.end(), better);
  // Found, but nowhere near here ("Seaton Road", 100 miles off): a street close by that is one slip away is shown as well, after the first.
  const auto close = [](const Result& r) { return r.distanceM >= 0.0 && r.distanceM < 15'000.0; };
  const auto asked = words(trimmed);
  const auto wholeAndClose = [&](const Result& r) { return close(r) && words(r.name) == asked; };
  const bool found = asIs && near && pc.empty() && houses.empty() && trimmed.size() >= 5;
  const auto firstThree = [&] { return out.begin() + static_cast<std::ptrdiff_t>(std::min<size_t>(3, out.size())); };
  const bool farOnly = found && !inPlace && std::none_of(out.begin(), firstThree(), close);
  // "Kings Rad" is in "The King's Mile, St Radigund's" and "Kings Radio": but nothing here is called just that, and a road is one slip away.
  const bool roadSlip = found && !farOnly && std::none_of(out.begin(), out.end(), wholeAndClose);
  if (farOnly || roadSlip) {
    std::vector<Result> meant;
    putRight(meant, {.road = roadSlip});
    std::erase_if(meant, [&](const Result& r) { return !close(r); });
    std::sort(meant.begin(), meant.end(), better);
    if (meant.size() > 2) meant.resize(2);
    out.insert(out.begin() + 1, meant.begin(), meant.end());
  }
  // Something was found, but nothing called just that ("Fores": every Forest Road there is). A place one slip away whose
  // whole name fits may be what was meant.
  if (pc.empty() && houses.empty() && trimmed.size() >= 4 && !asked.empty() && asked.size() <= 4 && !inPlace) {
    std::vector<Result> exact, meant;
    // The biggest town or city that starts like this: it is likely being typed ("lond").
    const SearchIndex::PlaceName* begun = nullptr;
    const SearchIndex* begunIn = nullptr;
    int size = -1;
    for (const SearchIndex* ix : indexes) {
      ix->placesCalled(joined(asked), near, 0, exact);
      for (const auto& p : ix->placesStarting(joined(asked))) {
        const Row rw = row(ix->entryBase_, p.entry);
        if (rw.kind <= static_cast<uint8_t>(Kind::Town) && rw.importance > size) begun = &p, begunIn = ix, size = rw.importance;
      }
    }
    const bool street = std::any_of(out.begin(), out.end(), [&](const Result& r) { return r.kind > Kind::Locality && words(r.name) == asked; });
    if (!exact.empty() || !street)
      for (const SearchIndex* ix : indexes) ix->placesMeantBySlip(asked, near, meant);
    std::sort(meant.begin(), meant.end(), better);
    size_t at = 0, most = 2;
    if (!exact.empty()) {
      // There is such a place: it stays first. But a hamlet far away may be a slip for a town nearby ("Bagnor", Bangor).
      const double best = std::min_element(exact.begin(), exact.end(), better)->score;
      std::erase_if(meant, [&](const Result& r) { return r.kind > Kind::Town || r.score > best - 8; });
      at = most = 1;
    } else if (!asIs) {
      // Nothing has these letters, so a place comes before a shop or street. But where there is a street close by, only one: the other
      // villages called "The Oval" are far away.
      most = 3;
      if (near && std::any_of(out.begin(), firstThree(), close)) {
        const auto there = std::stable_partition(meant.begin(), meant.end(), [&](const Result& r) { return r.kind <= Kind::Town || close(r); });
        meant.erase(std::max(there, meant.begin() + static_cast<std::ptrdiff_t>(std::min<size_t>(1, meant.size()))), meant.end());
      }
    } else {
      std::vector<std::vector<std::string>> q;
      for (const auto& w : asked) q.push_back({w});
      bool e;
      // Whole words, so hardly a slip.
      const bool wholly = covers(q, words(out[0].name + " " + out[0].context), &e, false);
      if (wholly || begun) at = 3;
      if (!wholly && begun) {
        Result r = begunIn->result(begun->entry, 0, out[0].score, near);
        if (r.kind == Kind::City) {
          std::erase_if(out, [&](const Result& o) { return o.kind == r.kind && o.name == r.name && distanceM(o.pos, r.pos) < 300; });
          out.insert(out.begin(), std::move(r));
        }
      }
    }
    if (meant.size() > most) meant.resize(most);
    out.insert(out.begin() + static_cast<std::ptrdiff_t>(std::min(at, out.size())), meant.begin(), meant.end());
  }
  // A place called just what was typed ("5 Guys") may still be better.
  const auto after = std::stable_partition(out.begin(), out.end(), [&](const Result& r) { return !houses.empty() && r.score < houses.front().score && words(r.name) == asked; });
  out.insert(after, houses.begin(), houses.end());
  if (const auto kind = kindMeant(asked); near && !kind.empty()) {
    std::vector<Result> round;
    for (const double km : {15.0, 60.0}) {
      for (const SearchIndex* ix : indexes)
        for (auto& r : ix->nearby({std::string(kind)}, *near, km * 1000, 10)) round.push_back(std::move(r));
      if (round.size() >= 3) break;
      if (km < 60.0) round.clear();
    }
    std::sort(round.begin(), round.end(), [](const Result& a, const Result& b) { return a.distanceM < b.distanceM; });
    if (round.size() > 10) round.resize(10);
    out.insert(out.begin(), round.begin(), round.end());
  }
  // The same thing from two files (a street in the UK file and its region's).
  std::vector<Result> uniq;
  for (auto& r : out) {
    bool dup = false;
    for (const auto& u : uniq)
      if (u.name == r.name && u.kind == r.kind && distanceM(u.pos, r.pos) < 300) {
        dup = true;
        break;
      }
    if (!dup) uniq.push_back(std::move(r));
    if (uniq.size() >= limit) break;
  }
  return uniq;
}

void writeIndex(const std::string& path, std::vector<EntryIn> entries, std::vector<PostcodeIn> postcodes) {
  writeIndex(path, std::move(entries), std::move(postcodes), {});
}

void writeIndex(const std::string& path, std::vector<EntryIn> entries, std::vector<PostcodeIn> postcodes,
                std::vector<HouseStreetIn> houses) {
  // Strings, shared.
  std::string blob;
  std::unordered_map<std::string, uint32_t> offsets;
  auto intern = [&](const std::string& s) {
    auto it = offsets.find(s);
    if (it != offsets.end()) return it->second;
    const auto off = static_cast<uint32_t>(blob.size());
    blob += s;
    blob.push_back('\0');
    offsets.emplace(s, off);
    return off;
  };
  intern("");
  std::vector<std::pair<uint32_t, uint32_t>> wordRows;  // (word offset, entry)
  std::string ent;
  ent.reserve(entries.size() * kEntry);
  for (size_t i = 0; i < entries.size(); ++i) {
    const EntryIn& e = entries[i];
    char b[kEntry] = {};
    const int32_t lat = static_cast<int32_t>(std::lround(e.pos.lat * 1e6)),
                  lon = static_cast<int32_t>(std::lround(e.pos.lon * 1e6));
    const uint32_t name = intern(e.name), ctx = intern(e.context);
    std::memcpy(b, &lat, 4);
    std::memcpy(b + 4, &lon, 4);
    std::memcpy(b + 8, &name, 4);
    std::memcpy(b + 12, &ctx, 4);
    b[16] = static_cast<char>(e.kind);
    b[17] = static_cast<char>(e.importance);
    ent.append(b, kEntry);
    std::unordered_set<std::string> once;
    for (const std::string& w : words(e.name))
      if (once.insert(w).second) wordRows.emplace_back(intern(w), static_cast<uint32_t>(i));
  }
  std::sort(wordRows.begin(), wordRows.end(), [&](const auto& a, const auto& b) {
    const int c = std::strcmp(blob.c_str() + a.first, blob.c_str() + b.first);
    return c != 0 ? c < 0 : a.second < b.second;
  });
  std::sort(postcodes.begin(), postcodes.end(), [](const PostcodeIn& a, const PostcodeIn& b) { return a.compact < b.compact; });
  postcodes.erase(std::unique(postcodes.begin(), postcodes.end(),
                              [](const PostcodeIn& a, const PostcodeIn& b) { return a.compact == b.compact; }),
                  postcodes.end());
  const std::string houseSection = houses.empty() ? "" : packHouses(std::move(houses), intern, postcodes);

  std::ofstream f(path, std::ios::binary | std::ios::trunc);
  if (!f) throw std::runtime_error("Cannot write " + path);
  size_t at = 0;
  auto put = [&](const void* p, size_t n) {
    f.write(static_cast<const char*>(p), static_cast<std::streamsize>(n));
    at += n;
  };
  auto pad = [&] {
    static const char zeros[8] = {};
    put(zeros, align8(at) - at);
  };
  const uint32_t counts[8] = {static_cast<uint32_t>(entries.size()), static_cast<uint32_t>(wordRows.size()),
                              static_cast<uint32_t>(blob.size()), static_cast<uint32_t>(postcodes.size()),
                              static_cast<uint32_t>(houseSection.size()), 0, 0, 0};
  put(kMagic, 8);
  put(counts, sizeof counts);
  pad();
  put(ent.data(), ent.size());
  pad();
  for (const auto& w : wordRows) {
    put(&w.first, 4);
    put(&w.second, 4);
  }
  pad();
  put(blob.data(), blob.size());
  pad();
  for (const auto& p : postcodes) {
    char code[8];
    std::memset(code, ' ', 8);
    std::memcpy(code, p.compact.data(), std::min<size_t>(8, p.compact.size()));
    const int32_t lat = static_cast<int32_t>(std::lround(p.pos.lat * 1e6)),
                  lon = static_cast<int32_t>(std::lround(p.pos.lon * 1e6));
    put(code, 8);
    put(&lat, 4);
    put(&lon, 4);
  }
  pad();
  put(houseSection.data(), houseSection.size());
  if (!f) throw std::runtime_error("Could not finish writing " + path);
}

}  // namespace dm::search
