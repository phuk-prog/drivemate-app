#include "dm/search/houses.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstring>
#include <map>
#include <set>
#include <stdexcept>

#include "dm/search/text.hpp"

namespace dm::search {
namespace {

constexpr char kMagic[8] = {'D', 'M', 'H', 'O', 'U', 'S', '0', '1'};
constexpr size_t kHeader = 24, kStreet = 20, kPostcode = 16;
// Most streets read for one search ("12 st" while still typing), so that it stays quick.
constexpr uint32_t kMostStreets = 20000;
// A house further than this from its postcode has the wrong one on the map.
constexpr double kPostcodeReachM = 5000;
// How a house was found (Result::tier): no town was given, its area has the words given, only the start of its
// street's name was, or it is near a place of the name given.
constexpr int kNoArea = 0, kInArea = 1, kTyping = 2, kNearPlace = 3;

template <class T>
T load(const uint8_t* p) {
  T v;
  std::memcpy(&v, p, sizeof v);
  return v;
}

bool digit(char c) { return std::isdigit(static_cast<unsigned char>(c)) != 0; }
bool letter(char c) { return std::isalpha(static_cast<unsigned char>(c)) != 0; }
char upper(char c) { return static_cast<char>(std::toupper(static_cast<unsigned char>(c))); }

std::string trimmed(std::string_view s) {
  while (!s.empty() && s.front() == ' ') s.remove_prefix(1);
  while (!s.empty() && s.back() == ' ') s.remove_suffix(1);
  return std::string(s);
}

// "12" or "12a" at `i`, moving past it.
bool readNumber(std::string_view s, size_t& i, HouseNumber* n) {
  size_t k = i;
  uint32_t v = 0;
  while (k < s.size() && digit(s[k]) && k - i < 5) v = v * 10 + static_cast<uint32_t>(s[k++] - '0');
  if (k == i || v == 0 || (k < s.size() && digit(s[k]))) return false;
  n->number = v;
  n->letter = 0;
  if (k < s.size() && letter(s[k])) n->letter = upper(s[k++]);
  if (k < s.size() && letter(s[k])) return false;  // "12th", "13abcd"
  i = k;
  return true;
}

std::string joined(const std::vector<std::string>& w, size_t from, size_t to) {
  std::string s;
  for (size_t i = from; i < to; ++i) s += (i > from ? " " : "") + w[i];
  return s;
}

std::string keyOf(std::string_view name) {
  const auto w = words(name);
  return joined(w, 0, w.size());
}

void putVar(std::string& out, uint64_t v) {
  for (; v >= 128; v >>= 7) out.push_back(static_cast<char>(v | 128));
  out.push_back(static_cast<char>(v));
}
void putSigned(std::string& out, int64_t v) { putVar(out, (static_cast<uint64_t>(v) << 1) ^ static_cast<uint64_t>(v >> 63)); }

int32_t e5(double deg) { return static_cast<int32_t>(std::lround(deg * 1e5)); }

LatLon median(std::vector<LatLon> p) {
  const auto mid = p.begin() + static_cast<std::ptrdiff_t>(p.size() / 2);
  LatLon m;
  std::nth_element(p.begin(), mid, p.end(), [](const LatLon& a, const LatLon& b) { return a.lat < b.lat; });
  m.lat = mid->lat;
  std::nth_element(p.begin(), mid, p.end(), [](const LatLon& a, const LatLon& b) { return a.lon < b.lon; });
  m.lon = mid->lon;
  return m;
}

// The one nearest the middle of them all: a real address, never a field between two.
LatLon nearestMiddle(const std::vector<LatLon>& p) {
  LatLon mean{0, 0};
  for (const auto& x : p) mean.lat += x.lat / static_cast<double>(p.size()), mean.lon += x.lon / static_cast<double>(p.size());
  return *std::min_element(p.begin(), p.end(), [&](const LatLon& a, const LatLon& b) { return distanceM(a, mean) < distanceM(b, mean); });
}

double awayScore(std::optional<LatLon> near, LatLon at) {
  return 2 * std::log2(1 + (near ? distanceM(*near, at) / 1000 : 50.0));  // as for names (search_index.cpp)
}

// Are the words wanted all among these? The last may still be being typed.
bool allIn(const std::vector<std::string>& want, size_t from, size_t to, const std::vector<std::string>& have) {
  for (size_t i = from; i < to; ++i) {
    const bool last = i + 1 == want.size() && want[i].size() >= 2;
    if (std::none_of(have.begin(), have.end(), [&](const std::string& h) { return h == want[i] || (last && h.compare(0, want[i].size(), want[i]) == 0); }))
      return false;
  }
  return true;
}

}  // namespace

// ---------------------------------------------------------------- reading numbers

std::vector<HouseNumber> houseNumbers(std::string_view text) {
  std::vector<HouseNumber> out;
  auto one = [&](std::string s) {
    for (const char* note : {"(even)", "(odd)", "(evens)", "(odds)"}) {
      const size_t at = s.find(note);
      if (at != std::string::npos && at + std::strlen(note) == s.size()) s = trimmed(std::string_view(s).substr(0, at));
    }
    size_t i = 0;
    HouseNumber a, b;
    if (!readNumber(s, i, &a)) return;
    if (i == s.size()) return out.push_back(a);
    if (s[i] == '/') {
      // "12/3" is flat 3 at number 12 in Scotland.
      if (i + 1 < s.size() && std::isalnum(static_cast<unsigned char>(s[i + 1]))) out.push_back(a);
      return;
    }
    while (i < s.size() && s[i] == ' ') ++i;
    const size_t dash = i;
    while (i < s.size() && (s[i] == '-' || static_cast<unsigned char>(s[i]) >= 0x80)) ++i;  // and the longer dashes
    if (i == dash) return;  // "1 Bridge Cottages": number 1 of something else
    while (i < s.size() && s[i] == ' ') ++i;
    if (i + 1 == s.size() && letter(s[i]) && a.letter) b = {a.number, upper(s[i])};  // "35A-C"
    else if (!readNumber(s, i, &b) || i != s.size()) return;
    if (a.number == b.number) {
      if (b.letter <= a.letter || b.letter - (a.letter ? a.letter : 'A' - 1) > 12) return;
      out.push_back(a);
      for (char c = a.letter ? static_cast<char>(a.letter + 1) : 'A'; c < b.letter; ++c) out.push_back({a.number, c, true});
      out.push_back(b);
      return;
    }
    if (b.number < a.number || b.number - a.number > 200) return;  // "2-1" is a flat; a very wide one is a mistake
    out.push_back(a);
    // Odd and even are across the street from each other, unless it goes from one to the other.
    const uint32_t step = (b.number - a.number) % 2 ? 1 : 2;
    for (uint32_t n = a.number + step; n < b.number; n += step) out.push_back({n, 0, true});
    out.push_back(b);
  };
  std::string part;
  for (size_t i = 0; i <= text.size(); ++i) {
    if (i < text.size() && text[i] != ',' && text[i] != ';' && text[i] != '&') {
      part.push_back(text[i]);
      continue;
    }
    one(trimmed(part));
    part.clear();
  }
  return out;
}

std::string formatHouse(const HouseNumber& n) { return std::to_string(n.number) + (n.letter ? std::string(1, n.letter) : ""); }

std::optional<HouseQuery> houseQuery(std::string_view text) {
  std::vector<std::string> w;
  std::string cur;
  for (const char c : text) {
    if (c != ' ' && c != ',') {
      cur.push_back(c);
    } else if (!cur.empty()) {
      w.push_back(std::move(cur));
      cur.clear();
    }
  }
  if (!cur.empty()) w.push_back(std::move(cur));
  size_t at = 0;
  if (w.size() >= 4) {
    // "Flat 3, 12 High Street": the building is number 12.
    std::string first;
    for (const char c : w[0]) first.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
    if ((first == "flat" || first == "apartment" || first == "apt" || first == "unit") && !houseNumbers(w[2]).empty()) at = 2;
  }
  if (w.size() < at + 2) return std::nullopt;
  const auto n = houseNumbers(w[at]);
  if (n.empty()) return std::nullopt;
  HouseQuery q;
  q.house = n.front();
  size_t end = w.size();
  for (const size_t take : {size_t(2), size_t(1)}) {
    if (end < at + 1 + take) continue;
    const std::string pc = postcodeQuery(take == 2 ? w[end - 2] + w[end - 1] : w[end - 1]);
    // Two words only where they are the two halves: "12 e1 6an", not "12 a1 bs16qf".
    if (pc.empty() || !isFullPostcode(pc) || (take == 2 && w[end - 1].size() != 3)) continue;
    q.postcode = pc;
    end -= take;
    break;
  }
  q.rest = joined(w, at + 1, end);
  if (q.postcode.empty() && std::none_of(q.rest.begin(), q.rest.end(), [](char c) { return letter(c) || static_cast<unsigned char>(c) >= 0x80; }))
    return std::nullopt;
  return q;
}

// ---------------------------------------------------------------- postcodes

std::string_view PostcodeTable::code(uint32_t i) const {
  const std::string_view v(reinterpret_cast<const char*>(base_ + size_t(i) * kPostcode), 8);
  return v.substr(0, v.find(' '));
}

LatLon PostcodeTable::at(uint32_t i) const {
  const uint8_t* p = base_ + size_t(i) * kPostcode;
  return {load<int32_t>(p + 8) / 1e6, load<int32_t>(p + 12) / 1e6};
}

uint32_t PostcodeTable::lowerBound(std::string_view compact) const {
  uint32_t lo = 0, hi = count_;
  while (lo < hi) {
    const uint32_t mid = lo + (hi - lo) / 2;
    if (code(mid) < compact) lo = mid + 1;
    else hi = mid;
  }
  return lo;
}

std::optional<uint32_t> PostcodeTable::find(std::string_view compact) const {
  const uint32_t i = lowerBound(compact);
  if (i < count_ && code(i) == compact) return i;
  return std::nullopt;
}

std::optional<PostcodeTable::Area> PostcodeTable::area(std::string_view compact) const {
  if (!isFullPostcode(compact)) return std::nullopt;
  for (const size_t drop : {size_t(2), size_t(3)}) {
    const std::string_view start = compact.substr(0, compact.size() - drop);
    std::vector<LatLon> in;
    for (uint32_t i = lowerBound(start); i < count_ && code(i).substr(0, start.size()) == start; ++i)
      if (code(i).size() == compact.size()) in.push_back(at(i));  // BT3, not BT36
    if (in.empty()) continue;
    std::string name(start);
    if (drop == 2) name.insert(name.size() - 1, " ");
    return Area{name, nearestMiddle(in)};
  }
  return std::nullopt;
}

// ---------------------------------------------------------------- finding houses

Houses::Houses(const uint8_t* s, size_t bytes, const char* strings, uint32_t stringBytes, PostcodeTable postcodes)
    : strings_(strings), stringBytes_(stringBytes), postcodes_(postcodes) {
  if (bytes < kHeader || std::memcmp(s, kMagic, 8) != 0) throw std::runtime_error("Search file is damaged (houses)");
  streets_ = load<uint32_t>(s + 8);
  dataBytes_ = load<uint32_t>(s + 12);
  houses_ = load<uint32_t>(s + 16);
  if (kHeader + size_t(streets_) * kStreet + dataBytes_ > bytes) throw std::runtime_error("Search file is incomplete (houses)");
  streetBase_ = s + kHeader;
  data_ = streetBase_ + size_t(streets_) * kStreet;
}

Houses::Street Houses::street(uint32_t i) const {
  const uint8_t* p = streetBase_ + size_t(i) * kStreet;
  return {load<uint32_t>(p), load<uint32_t>(p + 4), load<uint32_t>(p + 16), {load<int32_t>(p + 8) / 1e5, load<int32_t>(p + 12) / 1e5}};
}

std::string Houses::key(uint32_t i) const { return keyOf(str(load<uint32_t>(streetBase_ + size_t(i) * kStreet))); }

uint32_t Houses::lowerBound(const std::string& k) const {
  uint32_t lo = 0, hi = streets_;
  while (lo < hi) {
    const uint32_t mid = lo + (hi - lo) / 2;
    if (key(mid) < k) lo = mid + 1;
    else hi = mid;
  }
  return lo;
}

void Houses::each(uint32_t i, const std::function<void(const House&)>& f) const {
  const Street s = street(i);
  const uint8_t* p = data_ + std::min(s.data, dataBytes_);
  const uint8_t* end = data_ + (i + 1 < streets_ ? std::min(street(i + 1).data, dataBytes_) : dataBytes_);
  auto var = [&] {
    uint64_t v = 0;
    for (int shift = 0; p < end && shift < 63; shift += 7) {
      const uint8_t b = *p++;
      v |= uint64_t(b & 127) << shift;
      if (b < 128) break;
    }
    return v;
  };
  auto sign = [&] {
    const uint64_t v = var();
    return static_cast<int64_t>(v >> 1) ^ -static_cast<int64_t>(v & 1);
  };
  int64_t lat = std::lround(s.pos.lat * 1e5), lon = std::lround(s.pos.lon * 1e5), postcode = 0;
  while (p < end) {
    postcode += sign();
    House h;
    h.postcode = static_cast<uint32_t>(postcode);
    for (uint64_t left = var(); left > 0 && p < end; --left) {
      const uint64_t v = var();
      h.n.number += static_cast<uint32_t>(v >> 1);
      h.n.letter = (v & 1) && p < end ? static_cast<char>(*p++) : '\0';
      lat += sign();
      lon += sign();
      h.pos = {static_cast<double>(lat) / 1e5, static_cast<double>(lon) / 1e5};
      f(h);
    }
  }
}

std::vector<Result> Houses::find(const HouseQuery& q, std::optional<LatLon> near, const PlacesCalled& placesCalled, bool* exact) const {
  std::vector<Result> sameNumber, sameHouse;
  // Every house on street `i` with the number. `cost`: how well the rest of the query fits.
  auto look = [&](uint32_t i, double cost, int tier, std::optional<uint32_t> onlyPostcode, const std::function<double(LatLon)>& extra) {
    const Street s = street(i);
    each(i, [&](const House& h) {
      if (h.n.number != q.house.number || (onlyPostcode && h.postcode != *onlyPostcode + 1)) return;
      const bool same = h.n.letter == q.house.letter;
      // For 12, 12A may do, and for 12A, 12; but 12B is somebody else.
      if (!same && h.n.letter && q.house.letter) return;
      Result r;
      r.name = formatHouse(h.n) + " " + str(s.name);
      r.context = str(s.context);
      r.kind = Kind::Address;
      r.pos = h.pos;
      r.tier = tier;
      if (near) r.distanceM = distanceM(*near, h.pos);
      r.score = cost + awayScore(near, h.pos) + (extra ? extra(h.pos) : 0);
      (same ? sameHouse : sameNumber).push_back(std::move(r));
    });
  };
  const std::vector<std::string> w = words(q.rest);
  std::optional<uint32_t> postcode;
  std::optional<LatLon> around;
  if (!q.postcode.empty()) {
    postcode = postcodes_.find(q.postcode);
    if (postcode) around = postcodes_.at(*postcode);
    else if (const auto a = postcodes_.area(q.postcode)) around = a->pos;
    if (!around) return {};
  }
  const double reach = postcode ? kPostcodeReachM : 2 * kPostcodeReachM;

  if (postcode && w.empty()) {
    for (uint32_t i = 0; i < streets_; ++i) {
      const uint8_t* p = streetBase_ + size_t(i) * kStreet;
      const double lat = load<int32_t>(p + 8) / 1e5, lon = load<int32_t>(p + 12) / 1e5;
      if (std::fabs(lat - around->lat) < 0.07 && std::fabs(lon - around->lon) < 0.12) look(i, 0, kNoArea, postcode, nullptr);
    }
  }
  // Which of the words are the street's: as many as there is a street of that name for, and the rest its area.
  std::map<std::string, std::vector<Place>> asked;  // places by name, looked up once
  const auto whole = [](const Result& r) { return r.tier != kTyping; };
  for (size_t k = w.size(); k > 0 && std::none_of(sameHouse.begin(), sameHouse.end(), whole); --k) {
    const std::string name = joined(w, 0, k);
    struct Range {
      std::string key;
      bool start;  // names that start with it, for the word being typed
    };
    std::vector<Range> ranges{{name, false}};
    if (k == w.size() && q.postcode.empty()) {
      const auto alts = typingAlternatives(w.back());
      for (size_t a = 1; a < alts.size(); ++a) ranges.push_back({(k > 1 ? joined(w, 0, k - 1) + " " : "") + alts[a], false});
      if (name.size() >= 3) ranges.push_back({name, true});
    }
    uint32_t read = 0;
    for (const Range& range : ranges) {
      for (uint32_t i = lowerBound(range.key); i < streets_ && read < kMostStreets; ++i, ++read) {
        const std::string is = key(i);
        if (range.start ? is.compare(0, range.key.size(), range.key) != 0 : is != range.key) break;
        if (range.start && is == range.key) continue;
        const Street s = street(i);
        const double typing = range.start ? 8 : 0;
        const int tier = range.start ? kTyping : kNoArea;
        if (around) {
          // The postcode says where; a town typed as well adds nothing.
          if (distanceM(s.pos, *around) < reach) look(i, typing, tier, std::nullopt, [&](LatLon p) { return 2 * std::log2(1 + distanceM(p, *around) / 100); });
          continue;
        }
        if (k == w.size()) {
          look(i, typing, tier, std::nullopt, nullptr);
          continue;
        }
        const std::vector<std::string> area = words(str(s.context));
        if (allIn(w, k, w.size(), area)) {
          look(i, 0, kInArea, std::nullopt, nullptr);
          continue;
        }
        // "Plymouth Devon", or a town whose edge this is although another is nearer: near a place of that name.
        for (size_t to = w.size(); to > k; --to) {
          const std::string place = joined(w, k, to);
          auto known = asked.find(place);
          if (known == asked.end()) known = asked.emplace(place, placesCalled(place)).first;
          double best = 1e18;
          for (const Place& p : known->second) {
            const double d = distanceM(p.pos, s.pos);
            if (d <= p.reachM) best = std::min(best, d);
          }
          const double unknown = to < w.size() ? 4 : 0;
          if (to < w.size() && allIn(w, k, to, area)) best = 0;
          if (best > 1e17) continue;
          look(i, 2 + unknown + std::log2(1 + best / 1000), kNearPlace, std::nullopt, nullptr);
          break;
        }
      }
    }
  }
  *exact = !sameHouse.empty();
  std::vector<Result>& out = *exact ? sameHouse : sameNumber;
  std::sort(out.begin(), out.end(), [](const Result& a, const Result& b) { return a.score < b.score; });
  if (out.size() > 20) out.resize(20);
  return out;
}

std::vector<Result> searchHouses(const std::vector<const SearchIndex*>& indexes, const HouseQuery& q,
                                 std::optional<LatLon> near, bool* sure) {
  std::vector<Result> out;
  bool exact = false;
  for (const SearchIndex* ix : indexes) {
    if (!ix->houses_) continue;
    bool e = false;
    const auto places = [&](const std::string& name) {
      std::vector<Result> found;
      std::string key;
      for (const auto& w : words(name)) key += (key.empty() ? "" : " ") + w;
      ix->placesCalled(key, near, 0, found);
      std::vector<Houses::Place> at;
      for (const Result& p : found) at.push_back({p.pos, p.kind == Kind::City ? 12000.0 : p.kind == Kind::Town ? 6000.0 : 2500.0});
      return at;
    };
    const auto r = ix->houses_->find(q, near, places, &e);
    if (e && !exact) out.clear();
    if (e || !exact) out.insert(out.end(), r.begin(), r.end());
    exact |= e;
  }
  const auto byScore = [](const Result& a, const Result& b) { return a.score < b.score; };
  std::stable_sort(out.begin(), out.end(), byScore);
  // The very house, and no doubt about which street: its town or postcode was given, or it is close by.
  *sure = exact && out.front().tier != kTyping &&
          (!q.postcode.empty() || out.front().tier != kNoArea || !near || out.front().distanceM < 10000);
  if (*sure || (exact && out.front().tier == kTyping)) return out;

  std::optional<LatLon> around;
  if (!q.postcode.empty())
    for (const SearchIndex* ix : indexes) {
      std::vector<Result> p;
      ix->searchPostcodes(q.postcode, near, p);
      if (p.empty()) ix->searchPostcodeArea(q.postcode, near, p);
      if (p.empty()) continue;
      around = p.front().pos;
      p.front().context = "Postcode only" + (p.front().context.empty() ? "" : " \xC2\xB7 " + p.front().context);
      p.front().score = 3 + awayScore(near, p.front().pos);
      out.push_back(p.front());
      break;
    }
  // The street, by the ordinary search: slips put right and all. A house with the number in a street of the same
  // name far off is less likely than the street close by without it, so that is offered first.
  if (!q.rest.empty()) {
    std::vector<Result> streets;
    for (Result& r : searchAll(indexes, q.rest, near, 10)) {
      if (r.kind != Kind::Street || (around && distanceM(*around, r.pos) > kPostcodeReachM)) continue;
      r.context = "Street only" + (r.context.empty() ? "" : " \xC2\xB7 " + r.context);
      r.score = 6 + awayScore(near, r.pos);
      if (exact && r.score >= out.front().score) continue;
      streets.push_back(std::move(r));
      if (streets.size() == (exact ? 1 : 3)) break;
    }
    // In the order the search gave them: it knows which street was meant.
    for (size_t i = 1; i < streets.size(); ++i) streets[i].score = std::max(streets[i].score, streets[i - 1].score);
    out.insert(out.end(), streets.begin(), streets.end());
    std::stable_sort(out.begin(), out.end(), byScore);
  }
  return out;
}

// ---------------------------------------------------------------- building

uint32_t HouseGatherer::id(const std::string& s) {
  const auto [it, added] = ids_.emplace(s, static_cast<uint32_t>(texts_.size()));
  if (added) texts_.push_back(s);
  return it->second;
}

void HouseGatherer::add(const AddressIn& a) {
  std::string pc = postcodeQuery(a.postcode);
  if (!isFullPostcode(pc)) pc.clear();
  const std::string two = pc.substr(0, 2);
  if (two == "BT" || two == "IM" || two == "JE" || two == "GY") byPostcode_[pc].push_back(a.pos);
  if (a.street.empty()) return;
  const auto numbers = houseNumbers(a.number);
  if (numbers.empty()) return;
  const std::string key = keyOf(a.street);
  if (key.empty()) return;
  auto& at = byStreet_[key];
  Rec r{static_cast<int32_t>(std::lround(a.pos.lat * 1e6)), static_cast<int32_t>(std::lround(a.pos.lon * 1e6)), 0, id(a.street), id(a.town), id(pc), 0, false};
  for (const HouseNumber& n : numbers) {
    r.number = n.number;
    r.letter = n.letter;
    r.between = n.between;
    at.push_back(r);
  }
}

std::vector<PostcodeIn> HouseGatherer::postcodes() const {
  std::map<std::string, std::vector<LatLon>> sectors;
  for (const auto& [pc, at] : byPostcode_) sectors[pc.substr(0, pc.size() - 2)].push_back(median(at));
  std::vector<PostcodeIn> out;
  for (const auto& [pc, at] : byPostcode_) {
    const auto& sector = sectors.at(pc.substr(0, pc.size() - 2));
    const LatLon home = median(sector);
    // With three or more, most are right; with fewer, the one nearer the others of its sector is.
    LatLon mid = median(at);
    if (at.size() < 3) mid = *std::min_element(at.begin(), at.end(), [&](const LatLon& a, const LatLon& b) { return distanceM(a, home) < distanceM(b, home); });
    // Typed wrong on the map: far from everything else of its sector.
    if (sector.size() >= 5 && distanceM(mid, home) > 20000) continue;
    std::vector<LatLon> keep;
    for (const auto& p : at)
      if (distanceM(p, mid) < 1500) keep.push_back(p);
    if (keep.empty()) keep.push_back(mid);
    out.push_back({pc, nearestMiddle(keep)});
  }
  std::sort(out.begin(), out.end(), [](const PostcodeIn& a, const PostcodeIn& b) { return a.compact < b.compact; });
  return out;
}

std::vector<HouseStreetIn> HouseGatherer::streets(const std::function<std::string(LatLon)>& areaOf) {
  std::vector<HouseStreetIn> out;
  ids_.clear();
  for (auto& [key, all] : byStreet_) {
    // One street where its houses are within a few hundred yards of each other: squares of about 500 yards that touch.
    std::map<std::pair<int, int>, std::vector<const Rec*>> squares;
    for (const Rec& r : all) squares[{static_cast<int>(std::floor(r.lat / 4000.0)), static_cast<int>(std::floor(r.lon / 7000.0))}].push_back(&r);
    while (!squares.empty()) {
      std::vector<std::pair<int, int>> todo{squares.begin()->first};
      std::vector<const Rec*> part;
      while (!todo.empty()) {
        const auto c = todo.back();
        todo.pop_back();
        const auto it = squares.find(c);
        if (it == squares.end()) continue;
        part.insert(part.end(), it->second.begin(), it->second.end());
        squares.erase(it);
        for (int dy = -1; dy <= 1; ++dy)
          for (int dx = -1; dx <= 1; ++dx) todo.push_back({c.first + dy, c.second + dx});
      }
      // Spelt, and in the town, as most have it.
      auto most = [&](uint32_t Rec::*field) {
        std::map<uint32_t, int> n;
        for (const Rec* r : part) ++n[r->*field];
        const std::string* best = nullptr;
        int count = 0;
        for (const auto& [i, c] : n)
          if (!texts_[i].empty() && (c > count || (c == count && texts_[i] < *best))) best = &texts_[i], count = c;
        return best ? *best : std::string();
      };
      // The same number twice (a shop and its building) is one house; the one that has it to itself, with a postcode, first.
      std::stable_sort(part.begin(), part.end(), [&](const Rec* a, const Rec* b) {
        const auto rank = [&](const Rec* r) { return std::tuple(r->number, r->letter, r->between, texts_[r->postcode].empty(), r->lat, r->lon); };
        return rank(a) < rank(b);
      });
      HouseStreetIn s;
      s.name = most(&Rec::street);
      double lat = 0, lon = 0;
      size_t first = 0;
      for (const Rec* r : part) {
        const HouseNumber n{r->number, r->letter, r->between};
        const LatLon pos{r->lat / 1e6, r->lon / 1e6};
        if (!s.houses.empty() && !(s.houses.back().n == n)) first = s.houses.size();
        bool have = false;
        for (size_t i = first; i < s.houses.size(); ++i) have |= s.houses[i].n == n && distanceM(s.houses[i].pos, pos) < 150;
        if (have) continue;
        s.houses.push_back({n, texts_[r->postcode], pos});
        lat += pos.lat;
        lon += pos.lon;
      }
      const auto count = static_cast<double>(s.houses.size());
      s.context = areaOf({lat / count, lon / count});
      // The address's own town, where it is another one ("Tredegar", not the larger Ebbw Vale beside it).
      const std::string town = most(&Rec::town);
      const auto have = words(s.context), want = words(town);
      if (!want.empty() && std::any_of(want.begin(), want.end(), [&](const std::string& x) { return std::find(have.begin(), have.end(), x) == have.end(); })) {
        const size_t comma = s.context.find(", ");
        s.context = comma == std::string::npos ? town : s.context.substr(0, comma) + ", " + town;
      }
      out.push_back(std::move(s));
    }
    std::vector<Rec>().swap(all);
  }
  byStreet_.clear();
  return out;
}

std::string packHouses(std::vector<HouseStreetIn> streets, const std::function<uint32_t(const std::string&)>& intern,
                       const std::vector<PostcodeIn>& postcodes) {
  std::vector<std::pair<std::string, size_t>> order;
  for (size_t i = 0; i < streets.size(); ++i)
    if (!streets[i].houses.empty()) order.emplace_back(keyOf(streets[i].name), i);
  std::sort(order.begin(), order.end(), [&](const auto& a, const auto& b) {
    if (a.first != b.first) return a.first < b.first;
    const LatLon p = streets[a.second].houses[0].pos, q = streets[b.second].houses[0].pos;
    return std::pair(p.lat, p.lon) < std::pair(q.lat, q.lon);  // the same file from the same map
  });
  auto indexOf = [&](const HouseStreetIn::House& h) -> int64_t {
    if (h.postcode.empty()) return 0;
    const auto it = std::lower_bound(postcodes.begin(), postcodes.end(), h.postcode, [](const PostcodeIn& p, const std::string& c) { return p.compact < c; });
    if (it == postcodes.end() || it->compact != h.postcode || distanceM(it->pos, h.pos) > kPostcodeReachM) return 0;
    return it - postcodes.begin() + 1;
  };
  std::string rows, data;
  uint32_t houses = 0;
  for (const auto& [key, i] : order) {
    const HouseStreetIn& s = streets[i];
    double lat = 0, lon = 0;
    std::map<int64_t, std::vector<const HouseStreetIn::House*>> runs;
    for (const auto& h : s.houses) {
      lat += h.pos.lat / static_cast<double>(s.houses.size());
      lon += h.pos.lon / static_cast<double>(s.houses.size());
      runs[indexOf(h)].push_back(&h);
    }
    int32_t y = e5(lat), x = e5(lon);
    const uint32_t row[5] = {intern(s.name), intern(s.context), static_cast<uint32_t>(y), static_cast<uint32_t>(x), static_cast<uint32_t>(data.size())};
    rows.append(reinterpret_cast<const char*>(row), sizeof row);
    int64_t before = 0;
    for (const auto& [postcode, in] : runs) {
      putSigned(data, postcode - before);
      before = postcode;
      putVar(data, in.size());
      uint32_t n = 0;
      for (const auto* h : in) {
        putVar(data, uint64_t(h->n.number - n) << 1 | (h->n.letter ? 1 : 0));
        if (h->n.letter) data.push_back(h->n.letter);
        putSigned(data, e5(h->pos.lat) - y);
        putSigned(data, e5(h->pos.lon) - x);
        n = h->n.number, y = e5(h->pos.lat), x = e5(h->pos.lon);
        ++houses;
      }
    }
  }
  if (data.size() > UINT32_MAX) throw std::runtime_error("Too many houses for one file");
  std::string out(kMagic, 8);
  const uint32_t head[4] = {static_cast<uint32_t>(order.size()), static_cast<uint32_t>(data.size()), houses, 0};
  out.append(reinterpret_cast<const char*>(head), sizeof head);
  return out + rows + data;
}

}  // namespace dm::search
