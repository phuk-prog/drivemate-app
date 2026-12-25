#include "dm/search/search_index.hpp"

#include <fcntl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <fstream>
#include <map>
#include <span>
#include <stdexcept>
#include <unordered_map>
#include <unordered_set>

#include "dm/search/text.hpp"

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
// *lastExact when the last query word matched a whole word.
using Words = std::span<const std::string>;
bool covers(const std::vector<std::vector<std::string>>& query, Words have, bool* lastExact) {
  if (have.size() > 64) have = have.first(64);
  uint64_t used = 0;
  *lastExact = true;
  for (size_t k = 0; k < query.size(); ++k) {
    const bool last = k + 1 == query.size();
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
int nameTier(const std::vector<std::vector<std::string>>& q, Words name, bool* lastExact) {
  if (!covers(q, name, lastExact)) return -1;
  for (size_t s = 0; s + q.size() <= name.size(); ++s) {
    bool ok = true;
    for (size_t k = 0; k < q.size() && ok; ++k) {
      bool e;
      ok = wordMatches(name[s + k], q[k], k + 1 == q.size(), &e);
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
  return s;
}

SearchIndex::~SearchIndex() {
  if (map_) munmap(map_, size_);
  if (fd_ >= 0) ::close(fd_);
}

const char* SearchIndex::str(uint32_t off) const { return off < stringBytes_ ? strings_ + off : ""; }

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
  bool telling = false;  // a word that is not just "road" or "street" is in the file
  for (size_t i = 0; i < q.size(); ++i) {
    for (const auto& a : q[i]) {
      // Only the last word can be the start of a longer one.
      const auto r = i + 1 == q.size() ? wordRange(a) : wholeWordRange(a);
      ways[i].ranges.push_back(r);
      ways[i].size += r.second - r.first;
    }
    telling |= ways[i].size > 0 && !isRoadWord(qw[i]);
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
  // Used again for every name read: the name's words, then what it is and its area's when they are needed.
  std::vector<std::string> have, more;
  const auto append = [&](size_t n, std::string_view text) {
    const size_t m = words(text, more);
    if (have.size() < n + m) have.resize(n + m);
    for (size_t i = 0; i < m; ++i) have[n + i] = more[i];
    return n + m;
  };
  for (size_t oi = 0; oi < order.size(); ++oi) {
    const Way& w = ways[order[oi]];
    if (w.size == 0) continue;
    // "road" is in half a million names, and the other words have been tried.
    if (telling && isRoadWord(qw[order[oi]]) && (order[oi] + 1 < q.size() || !found.empty())) continue;
    uint32_t read = 0;
    for (const auto& r : w.ranges) {
      for (uint32_t k = r.first; k < r.second && read < kScanCap; ++k, ++read) {
        if (budget && (*budget)-- <= 1) {
          *budget = 0;
          return keep();
        }
        const uint32_t e = load<uint32_t>(wordBase_ + size_t(k) * kWord + 4);
        if (e >= entries_ || (order.size() > 1 && !seen.insert(e).second)) continue;
        const Row rw = row(entryBase_, e);
        const Kind kind = static_cast<Kind>(rw.kind);
        const size_t nameCount = words(str(rw.name), have);
        const auto [what, area] = whatAndArea(kind, str(rw.context));
        bool lastExact = true;
        int tier = nameTier(q, Words(have.data(), nameCount), &lastExact);
        if (tier < 0 && !what.empty()) {
          // "paddington station": the name and what it is.
          if (covers(q, Words(have.data(), append(nameCount, what)), &lastExact)) tier = 2;
        }
        if (tier < 0) {
          // The rest may name the area ("high st bath").
          if (!covers(q, Words(have.data(), append(nameCount, area)), &lastExact)) continue;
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
      }
    }
    // Enough good matches from the rarest word: stop.
    if (found.size() >= 50) break;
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

void SearchIndex::placesCalled(std::string_view query, std::optional<LatLon> near, std::vector<Result>& out) const {
  const std::vector<std::string> qw = words(query);
  // In by the rarest of the words, each whole.
  uint32_t from = 0, count = ~0u;
  for (const auto& w : qw) {
    const auto r = wordRange(w);
    uint32_t n = 0;
    // Sorted, so the whole word comes before the longer ones.
    while (r.first + n < r.second && n < 4000 && w == str(load<uint32_t>(wordBase_ + size_t(r.first + n) * kWord))) ++n;
    if (n < count) from = r.first, count = n;
  }
  if (qw.empty() || count >= 4000) return;
  for (uint32_t k = from; k < from + count; ++k) {
    const uint32_t e = load<uint32_t>(wordBase_ + size_t(k) * kWord + 4);
    if (e >= entries_) continue;
    const Row rw = row(entryBase_, e);
    if (static_cast<Kind>(rw.kind) > Kind::Locality || words(str(rw.name)) != qw) continue;
    Result res;
    res.name = str(rw.name);
    res.context = str(rw.context);
    res.kind = static_cast<Kind>(rw.kind);
    res.pos = {rw.lat / 1e6, rw.lon / 1e6};
    scoreResult(res, near, rw.importance);
    out.push_back(std::move(res));
  }
}

std::vector<std::string> SearchIndex::corrected(std::string_view query, bool knownToo) const {
  constexpr size_t kMost = 40;
  const std::vector<std::string> qw = words(query);
  std::vector<std::string> out;
  for (size_t i = 0; i < qw.size(); ++i) {
    const std::string& w = qw[i];
    if (w.size() < 3 || std::any_of(w.begin(), w.end(), [](char c) { return c < 'a' || c > 'z'; })) continue;
    const bool typing = i + 1 == qw.size();
    auto known = [&](const std::string& s) {
      const auto r = wordRange(s);
      if (r.first == r.second) return false;
      return typing || s == str(load<uint32_t>(wordBase_ + size_t(r.first) * kWord));
    };
    if (!knownToo && known(w)) continue;
    std::vector<std::string> found;
    auto offer = [&](std::string s) {
      // As the index has it: "south" is kept as "s".
      const auto folded = words(s);
      if (folded.size() != 1) return;
      s = folded.front();
      if (found.size() < kMost && s != w && std::find(found.begin(), found.end(), s) == found.end() && known(s)) found.push_back(std::move(s));
    };
    for (size_t k = 0; k + 1 < w.size(); ++k) {
      std::string s = w;
      std::swap(s[k], s[k + 1]);
      offer(std::move(s));
    }
    for (size_t k = 0; k < w.size(); ++k) offer(w.substr(0, k) + w.substr(k + 1));
    // A letter meant twice, then the key next door, then any letter. The first is hardly ever the wrong one.
    for (size_t k = 0; k < w.size(); ++k) offer(w.substr(0, k) + w[k] + w.substr(k));
    static constexpr std::string_view kRows[] = {"qwertyuiop", "asdfghjkl", "zxcvbnm"};
    for (size_t k = 1; k < w.size(); ++k)
      for (const auto row : kRows) {
        const size_t at = row.find(w[k]);
        if (at == std::string_view::npos) continue;
        if (at > 0) offer(w.substr(0, k) + row[at - 1] + w.substr(k + 1));
        if (at + 1 < row.size()) offer(w.substr(0, k) + row[at + 1] + w.substr(k + 1));
      }
    for (size_t k = 1; k <= w.size(); ++k)
      for (char c = 'a'; c <= 'z'; ++c) {
        offer(w.substr(0, k) + c + w.substr(k));
        if (k < w.size()) offer(w.substr(0, k) + c + w.substr(k + 1));
      }
    for (const auto& s : found) {
      std::string q;
      for (size_t j = 0; j < qw.size(); ++j) q += (j ? " " : "") + (j == i ? s : qw[j]);
      out.push_back(std::move(q));
    }
    if (!knownToo) break;  // one slip
  }
  return out;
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

std::string SearchIndex::nearestPlace(LatLon at) const {
  std::call_once(placesOnce_, [this] {
    for (uint32_t i = 0; i < entries_; ++i) {
      const uint8_t k = entryBase_[size_t(i) * kEntry + 16];
      if (k <= static_cast<uint8_t>(Kind::Village)) places_.push_back(i);
    }
  });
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
  const double dLat = radiusM / 111000.0 * 1e6, dLon = radiusM / (111000.0 * std::cos(near.lat * 3.14159265358979 / 180)) * 1e6;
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

std::vector<Result> searchAll(const std::vector<const SearchIndex*>& indexes, std::string_view query,
                              std::optional<LatLon> near, size_t limit) {
  std::vector<Result> out;
  std::string trimmed(query);
  while (!trimmed.empty() && trimmed.back() == ' ') trimmed.pop_back();
  if (trimmed.size() < 2) return out;
  const std::string pc = postcodeQuery(trimmed);
  for (const SearchIndex* ix : indexes) {
    if (!pc.empty()) ix->searchPostcodes(pc, near, out);
    // A postcode-looking query that is a whole postcode needs nothing else.
    if (pc.empty() || !isFullPostcode(pc)) ix->searchNames(trimmed, near, out);
  }
  if (out.empty()) {
    // Likeliest first, and only so much reading: this runs as each letter is typed.
    uint32_t budget = 20'000;
    for (const SearchIndex* ix : indexes)
      for (const std::string& q : ix->corrected(trimmed)) {
        if (budget == 0 || out.size() >= 50) break;
        ix->searchNames(q, near, out, &budget);
      }
  }
  // Something was found, but nothing called just that ("Fores": every Forest Road there is). A place one slip
  // away whose whole name fits may be what was meant: up to two of them, below the first three.
  std::vector<Result> meant;
  const auto asked = words(trimmed);
  if (pc.empty() && asked.size() <= 4)
    for (const SearchIndex* ix : indexes) ix->placesCalled(trimmed, near, meant);
  const bool exact = !meant.empty();
  meant.clear();
  const auto called = [&](const Result& r, const std::vector<std::string>& w) { return words(r.name) == w; };
  if (pc.empty() && trimmed.size() >= 4 && !asked.empty() && asked.size() <= 4 && !exact && std::none_of(out.begin(), out.end(), [&](const Result& r) { return called(r, asked); })) {
    for (const SearchIndex* ix : indexes)
      for (const std::string& q : ix->corrected(trimmed, true)) ix->placesCalled(q, near, meant);
    std::sort(meant.begin(), meant.end(), [](const Result& a, const Result& b) { return a.score < b.score; });
    if (meant.size() > 2) meant.resize(2);
  }
  std::sort(out.begin(), out.end(), [](const Result& a, const Result& b) { return a.score < b.score; });
  if (!meant.empty()) out.insert(out.begin() + static_cast<std::ptrdiff_t>(std::min<size_t>(3, out.size())), meant.begin(), meant.end());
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
                              static_cast<uint32_t>(blob.size()), static_cast<uint32_t>(postcodes.size()), 0, 0, 0, 0};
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
  if (!f) throw std::runtime_error("Could not finish writing " + path);
}

}  // namespace dm::search
