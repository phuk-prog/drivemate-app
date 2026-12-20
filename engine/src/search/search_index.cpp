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

// Do these words (a name's, maybe with its area's) cover every query word?
// Each query word must start one of them; the last may also be a short form.
bool covers(const std::vector<std::vector<std::string>>& query, const std::vector<std::string>& have) {
  std::vector<bool> used(have.size(), false);
  for (const auto& alts : query) {
    bool found = false;
    for (size_t i = 0; i < have.size() && !found; ++i) {
      if (used[i]) continue;
      for (const auto& a : alts)
        if (have[i].compare(0, a.size(), a) == 0) {
          used[i] = true;
          found = true;
          break;
        }
    }
    if (!found) return false;
  }
  return true;
}

// How well the name alone matches: 0 starts with the query words in order,
// 1 has them in order, 2 has them in any order, -1 not all in the name.
int nameTier(const std::vector<std::vector<std::string>>& q, const std::vector<std::string>& name) {
  if (!covers(q, name)) return -1;
  auto starts = [](const std::string& w, const std::vector<std::string>& alts) {
    for (const auto& a : alts)
      if (w.compare(0, a.size(), a) == 0) return true;
    return false;
  };
  for (size_t s = 0; s + q.size() <= name.size(); ++s) {
    bool ok = true;
    for (size_t k = 0; k < q.size() && ok; ++k) ok = starts(name[s + k], q[k]);
    if (ok) return s == 0 ? 0 : 1;
  }
  return 2;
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

void scoreResult(Result& r, std::optional<LatLon> near, uint8_t importance) {
  if (near) r.distanceM = distanceM(*near, r.pos);
  // Tier first; then nearness (log scale: 1 km vs 2 km matters, 300 vs 310 km not) and kind.
  const double km = r.distanceM < 0 ? 50.0 : r.distanceM / 1000.0;
  r.score = r.tier * 100.0 + std::log2(1.0 + km) * 2.0 + kindWeight(r.kind) * 2.0 - importance / 64.0;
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

void SearchIndex::searchNames(std::string_view query, std::optional<LatLon> near, std::vector<Result>& out) const {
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
  for (size_t i = 0; i < q.size(); ++i)
    for (const auto& a : q[i]) {
      const auto r = wordRange(a);
      ways[i].ranges.push_back(r);
      ways[i].size += r.second - r.first;
    }
  std::vector<size_t> order(q.size());
  for (size_t i = 0; i < order.size(); ++i) order[i] = i;
  std::sort(order.begin(), order.end(), [&](size_t a, size_t b) { return ways[a].size < ways[b].size; });

  std::unordered_set<uint32_t> seen;
  for (size_t oi = 0; oi < order.size(); ++oi) {
    const Way& w = ways[order[oi]];
    if (w.size == 0) continue;
    uint32_t read = 0;
    for (const auto& r : w.ranges) {
      for (uint32_t k = r.first; k < r.second && read < kScanCap; ++k, ++read) {
        const uint32_t e = load<uint32_t>(wordBase_ + size_t(k) * kWord + 4);
        if (e >= entries_ || !seen.insert(e).second) continue;
        const Row rw = row(entryBase_, e);
        const std::vector<std::string> nameWords = words(str(rw.name));
        int tier = nameTier(q, nameWords);
        if (tier < 0) {
          // Not all in the name: the rest may name the area ("high st bristol").
          std::vector<std::string> both = nameWords;
          const auto ctx = words(str(rw.context));
          both.insert(both.end(), ctx.begin(), ctx.end());
          if (!covers(q, both)) continue;
          tier = 3;
        }
        Result res;
        res.name = str(rw.name);
        res.context = str(rw.context);
        res.kind = static_cast<Kind>(rw.kind);
        res.pos = {rw.lat / 1e6, rw.lon / 1e6};
        res.tier = tier;
        scoreResult(res, near, rw.importance);
        // The whole name typed ("bedminster"): the place itself before streets named after it.
        if (tier == 0 && nameWords.size() == qw.size()) res.score -= 4;
        out.push_back(std::move(res));
      }
    }
    // Enough good matches from the rarest word: stop.
    if (out.size() >= 50) break;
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
      scoreResult(r, near, 128);
      if (!full) r.score = 50 + n;  // keep postcode order
      out.push_back(std::move(r));
      ++n;
    }
    if (n > 0 || full) break;
  }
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
  std::sort(out.begin(), out.end(), [](const Result& a, const Result& b) { return a.score < b.score; });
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
