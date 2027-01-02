#include "dm/way_tags.hpp"

#include <fcntl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

#include <cmath>
#include <cstring>

#include "dm/routing_core.hpp"  // RoutingError

namespace dm {
namespace {

const std::string kEmpty;

template <class T>
T load(const uint8_t* p) {
  T v;
  std::memcpy(&v, p, sizeof v);
  return v;
}

// Appends the UTF-8 for a code point.
void utf8(uint32_t cp, std::string* out) {
  if (cp < 0x80) {
    out->push_back(static_cast<char>(cp));
  } else if (cp < 0x800) {
    out->push_back(static_cast<char>(0xC0 | (cp >> 6)));
    out->push_back(static_cast<char>(0x80 | (cp & 0x3F)));
  } else if (cp < 0x10000) {
    out->push_back(static_cast<char>(0xE0 | (cp >> 12)));
    out->push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
    out->push_back(static_cast<char>(0x80 | (cp & 0x3F)));
  } else {
    out->push_back(static_cast<char>(0xF0 | (cp >> 18)));
    out->push_back(static_cast<char>(0x80 | ((cp >> 12) & 0x3F)));
    out->push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
    out->push_back(static_cast<char>(0x80 | (cp & 0x3F)));
  }
}

int hexValue(char c) {
  if (c >= '0' && c <= '9') return c - '0';
  if (c >= 'a' && c <= 'f') return c - 'a' + 10;
  if (c >= 'A' && c <= 'F') return c - 'A' + 10;
  return -1;
}

bool parseString(std::string_view t, size_t* i, std::string* out) {
  if (*i >= t.size() || t[*i] != '"') return false;
  ++*i;
  out->clear();
  while (*i < t.size()) {
    const char c = t[(*i)++];
    if (c == '"') return true;
    if (c != '\\') {
      out->push_back(c);
      continue;
    }
    if (*i >= t.size()) return false;
    const char e = t[(*i)++];
    switch (e) {
      case '"': out->push_back('"'); break;
      case '\\': out->push_back('\\'); break;
      case '/': out->push_back('/'); break;
      case 'b': out->push_back('\b'); break;
      case 'f': out->push_back('\f'); break;
      case 'n': out->push_back('\n'); break;
      case 'r': out->push_back('\r'); break;
      case 't': out->push_back('\t'); break;
      case 'u': {
        auto hex4 = [&](uint32_t* v) {
          if (*i + 4 > t.size()) return false;
          *v = 0;
          for (int k = 0; k < 4; ++k) {
            const int h = hexValue(t[*i + k]);
            if (h < 0) return false;
            *v = *v * 16 + static_cast<uint32_t>(h);
          }
          *i += 4;
          return true;
        };
        uint32_t cp;
        if (!hex4(&cp)) return false;
        if (cp >= 0xD800 && cp < 0xDC00 && *i + 1 < t.size() && t[*i] == '\\' && t[*i + 1] == 'u') {
          *i += 2;
          uint32_t lo;
          if (!hex4(&lo)) return false;
          cp = 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00);
        }
        utf8(cp, out);
        break;
      }
      default: return false;
    }
  }
  return false;
}

void skipSpace(std::string_view t, size_t* i) {
  while (*i < t.size() && (t[*i] == ' ' || t[*i] == '\n' || t[*i] == '\r' || t[*i] == '\t')) ++*i;
}

}  // namespace

const std::string& Tags::get(std::string_view key) const {
  for (const auto& [k, v] : kv_)
    if (k == key) return v;
  return kEmpty;
}

bool Tags::has(std::string_view key) const {
  for (const auto& [k, v] : kv_)
    if (k == key) return true;
  return false;
}

bool parseFlatJson(std::string_view t, std::vector<std::pair<std::string, std::string>>* out) {
  out->clear();
  size_t i = 0;
  skipSpace(t, &i);
  if (i >= t.size() || t[i++] != '{') return false;
  skipSpace(t, &i);
  if (i < t.size() && t[i] == '}') return true;
  while (i < t.size()) {
    std::string k, v;
    skipSpace(t, &i);
    if (!parseString(t, &i, &k)) return false;
    skipSpace(t, &i);
    if (i >= t.size() || t[i++] != ':') return false;
    skipSpace(t, &i);
    if (!parseString(t, &i, &v)) return false;
    out->emplace_back(std::move(k), std::move(v));
    skipSpace(t, &i);
    if (i >= t.size()) return false;
    if (t[i] == ',') {
      ++i;
      continue;
    }
    if (t[i] == '}') return true;
    return false;
  }
  return false;
}

namespace {
// Whether a limit in mph can be right. None between 60 and 70 exists, nor any that is no multiple of 5. And 70 is for motorways and dual
// carriageways (Road Traffic Regulation Act 1984 s.86 and Sch. 6, Highway Code 124), whose two sides the map has as two one-way roads. One
// two-way piece tagged 70 is hardly ever such a road, whatever else it is tagged: it is a side road that crosses one, or one side of it taking
// both directions past roadworks (the A5 at Hints, cut to 40). No limit shown is better than one that is too high.
bool possible(int mph, const Tags& way) {
  if (mph % 5 != 0 || mph == 65) return false;
  if (mph <= 60) return true;
  const std::string& highway = way.get("highway");
  const std::string& oneway = way.get("oneway");
  return highway == "motorway" || highway == "motorway_link" || oneway == "yes" || oneway == "1" || oneway == "true" || oneway == "-1" ||
         !way.get("junction").empty();
}
}  // namespace

int speedLimitMph(const Tags& way) {
  // A single static number cannot represent a conditional or variable limit.
  if (!way.get("maxspeed:conditional").empty() || way.get("maxspeed:variable") == "yes" ||
      way.get("maxspeed:type") == "variable") return 0;
  const std::string& m = way.get("maxspeed");
  const std::string& highway = way.get("highway");
  const bool ring = way.get("junction") == "roundabout" || way.get("junction") == "circular";
  if (m.empty()) return highway == "motorway" && !ring ? 70 : 0;
  if (m == "national" || m == "GB:nsl_single") return 60;
  if (m == "GB:nsl_dual") return 70;
  if (m == "GB:motorway") return 70;
  if (m == "GB:nsl_restricted") return 30;
  if (m == "none" || m == "signals" || m == "variable") return 0;
  // "30 mph", "30mph", "50" (km/h, rare in the UK)
  char* end = nullptr;
  const double v = std::strtod(m.c_str(), &end);
  if (end == m.c_str() || !std::isfinite(v) || v <= 0 || v > 130) return 0;
  std::string unit(end);
  unit.erase(0, unit.find_first_not_of(' '));
  unit.erase(unit.find_last_not_of(' ') + 1);
  if (unit == "mph" && v <= 70) return possible(static_cast<int>(std::lround(v)), way) ? static_cast<int>(std::lround(v)) : 0;
  if ((unit.empty() || unit == "km/h") && v <= 113) return static_cast<int>(std::lround(v / 1.609344));
  return 0;
}

int advisedSpeedMph(const Tags& way) {
  const std::string& m = way.get("maxspeed:advisory");
  if (m.empty()) return 0;
  char* end = nullptr;
  const double v = std::strtod(m.c_str(), &end);
  if (end == m.c_str() || std::string_view(end).find("mph") == std::string_view::npos || v < 5 || v > 60 || std::fmod(v, 5.0) != 0.0) return 0;
  const int limit = speedLimitMph(way);
  return limit > 0 && v >= limit ? 0 : static_cast<int>(v);
}

std::unique_ptr<WayTagsFile> WayTagsFile::open(const std::string& path) {
  std::unique_ptr<WayTagsFile> f(new WayTagsFile());
  f->fd_ = ::open(path.c_str(), O_RDONLY | O_CLOEXEC);
  if (f->fd_ < 0) throw RoutingError("Cannot open road details: " + path);
  struct stat st {};
  if (fstat(f->fd_, &st) != 0 || st.st_size < 84) throw RoutingError("Road details are incomplete");
  f->size_ = static_cast<size_t>(st.st_size);
  f->map_ = mmap(nullptr, f->size_, PROT_READ, MAP_SHARED, f->fd_, 0);
  if (f->map_ == MAP_FAILED) throw RoutingError("Cannot map road details");
  const uint8_t* b = static_cast<const uint8_t*>(f->map_);
  const std::string magic(reinterpret_cast<const char*>(b), 8);
  const bool two = magic == "DMWAYS02";
  if (!two && magic != "DMWAYS01") throw RoutingError("Unsupported road details");
  if (two && f->size_ < 104) throw RoutingError("Road details are incomplete");
  f->sourceSha_.assign(reinterpret_cast<const char*>(b + 8), 64);
  f->wayCount_ = load<int32_t>(b + 72);
  f->nodeCount_ = load<int32_t>(b + 76);
  f->setCount_ = load<int32_t>(b + 80);
  if (f->wayCount_ < 0 || f->nodeCount_ < 0 || f->setCount_ < 0) throw RoutingError("Road details are damaged");
  int32_t rel = 0, pairs = 0, ends = 0, places = 0, cells = 0;
  if (two) {
    rel = load<int32_t>(b + 84);
    pairs = load<int32_t>(b + 88);
    ends = load<int32_t>(b + 92);
    places = load<int32_t>(b + 96);
    cells = load<int32_t>(b + 100);
    if (rel < 0 || pairs < 0 || ends < 0 || places < 0 || cells < 0) throw RoutingError("Road details are damaged");
  }
  uint64_t at = two ? 104 : 84;
  auto take = [&](uint64_t bytes) {
    if (at + bytes > f->size_) throw RoutingError("Road details are incomplete");
    const uint64_t here = at;
    at += bytes;
    return here;
  };
  f->wayIds_ = take(uint64_t(f->wayCount_) * 8);
  f->waySets_ = take(uint64_t(f->wayCount_) * 4);
  f->nodeIds_ = take(uint64_t(f->nodeCount_) * 8);
  f->nodeSets_ = take(uint64_t(f->nodeCount_) * 4);
  f->setStarts_ = take((uint64_t(f->setCount_) + 1) * 4);
  f->blob_ = at;
  take(static_cast<uint32_t>(load<int32_t>(b + f->setStarts_ + uint64_t(f->setCount_) * 4)));
  if (two) {
    const uint64_t relStarts = take((uint64_t(rel) + 1) * 4);
    take(static_cast<uint32_t>(load<int32_t>(b + relStarts + uint64_t(rel) * 4)));
    take(uint64_t(pairs) * 12);
    take(uint64_t(ends) * 16);
    take(uint64_t(cells) * 8);
    take((uint64_t(cells) + 1) * 4);
    const uint64_t placeStarts = take((uint64_t(places) + 1) * 4);
    take(static_cast<uint32_t>(load<int32_t>(b + placeStarts + uint64_t(places) * 4)));
  }
  if (at != f->size_) throw RoutingError("Road details are incomplete");
  return f;
}

WayTagsFile::~WayTagsFile() {
  if (map_ && map_ != MAP_FAILED) munmap(map_, size_);
  if (fd_ >= 0) close(fd_);
}

const Tags* WayTagsFile::set(int32_t n) const {
  auto it = parsed_.find(n);
  if (it != parsed_.end()) return it->second.get();
  const uint8_t* b = static_cast<const uint8_t*>(map_);
  const int32_t from = load<int32_t>(b + setStarts_ + uint64_t(n) * 4);
  const int32_t to = load<int32_t>(b + setStarts_ + uint64_t(n) * 4 + 4);
  if (from < 0 || to < from || blob_ + uint64_t(to) > size_) throw RoutingError("Road details are damaged");
  std::vector<std::pair<std::string, std::string>> kv;
  if (!parseFlatJson(std::string_view(reinterpret_cast<const char*>(b + blob_ + from), to - from), &kv))
    throw RoutingError("Road details are damaged");
  auto& slot = parsed_[n];
  slot = std::make_unique<Tags>(std::move(kv));
  return slot.get();
}

const Tags* WayTagsFile::find(int64_t id, uint64_t ids, uint64_t sets, int32_t count) const {
  const uint8_t* b = static_cast<const uint8_t*>(map_);
  int32_t lo = 0, hi = count - 1;
  while (lo <= hi) {
    const int32_t mid = lo + (hi - lo) / 2;
    const int64_t k = load<int64_t>(b + ids + uint64_t(mid) * 8);
    if (k < id) lo = mid + 1;
    else if (k > id) hi = mid - 1;
    else {
      const int32_t s = load<int32_t>(b + sets + uint64_t(mid) * 4);
      if (s < 0 || s >= setCount_) throw RoutingError("Road details are damaged");
      return set(s);
    }
  }
  return nullptr;
}

const Tags* WayTagsFile::way(int64_t id) const { return find(id, wayIds_, waySets_, wayCount_); }
const Tags* WayTagsFile::node(int64_t id) const { return find(id, nodeIds_, nodeSets_, nodeCount_); }

}  // namespace dm
