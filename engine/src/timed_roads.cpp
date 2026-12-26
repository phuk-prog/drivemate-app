#include "dm/timed_roads.hpp"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <numeric>

namespace dm {
namespace {

constexpr int kHoliday = 128, kNotHoliday = 256;
constexpr double kCell = 0.01;  // degrees

std::vector<std::string_view> split(std::string_view s, char by) {
  std::vector<std::string_view> out;
  for (size_t i = 0;;) {
    const size_t j = s.find(by, i);
    out.push_back(s.substr(i, j == s.npos ? s.npos : j - i));
    if (j == s.npos) return out;
    i = j + 1;
  }
}

template <class T>
bool number(std::string_view s, T* out) {
  const auto r = std::from_chars(s.data(), s.data() + s.size(), *out);
  return r.ec == std::errc{} && r.ptr == s.data() + s.size();
}

struct Civil { int year, month, day; };

// Days and dates (Howard Hinnant's algorithms).
Civil civil(int64_t z) {
  z += 719468;
  const int64_t era = (z >= 0 ? z : z - 146096) / 146097;
  const int64_t doe = z - era * 146097;
  const int64_t yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
  const int64_t doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
  const int64_t mp = (5 * doy + 2) / 153;
  const int month = static_cast<int>(mp < 10 ? mp + 3 : mp - 9);
  return {static_cast<int>(yoe + era * 400 + (month <= 2 ? 1 : 0)), month, static_cast<int>(doy - (153 * mp + 2) / 5 + 1)};
}

int weekday(int64_t day) { return static_cast<int>(((day + 3) % 7 + 7) % 7); }  // 0 Monday; 1970-01-01 was a Thursday

int64_t floorDiv(int64_t a, int64_t b) { return a / b - (a % b < 0 ? 1 : 0); }

int64_t cellOf(double lat, double lon) {
  return static_cast<int64_t>(std::floor(lat / kCell)) << 32 ^ static_cast<int64_t>(static_cast<uint32_t>(static_cast<int32_t>(std::floor(lon / kCell))));
}

}  // namespace

int64_t dayOf(int y, int m, int d) {
  y -= m <= 2 ? 1 : 0;
  const int64_t era = (y >= 0 ? y : y - 399) / 400;
  const int64_t yoe = y - era * 400, doy = (153 * (m > 2 ? m - 3 : m + 9) + 2) / 5 + d - 1;
  return era * 146097 + yoe * 365 + yoe / 4 - yoe / 100 + doy - 719468;
}

UkTime UkTime::at(int64_t utcS) {
  const int year = civil(floorDiv(utcS, 86400)).year;
  auto lastSunday = [&](int month) {
    const int64_t end = dayOf(year, month, 31);  // March and October both have 31 days
    return (end - (weekday(end) + 1) % 7) * 86400 + 3600;
  };
  if (utcS >= lastSunday(3) && utcS < lastSunday(10)) utcS += 3600;
  const int64_t day = floorDiv(utcS, 86400);
  return {day, static_cast<int>((utcS - day * 86400) / 60)};
}

Holiday bankHoliday(int64_t day) {
  const Civil c = civil(day);
  const int w = weekday(day), md = c.month * 100 + c.day;
  // Easter Sunday (Butcher).
  const int a = c.year % 19, b = c.year / 100, y = c.year % 100, h = (19 * a + b - b / 4 - (b - (b + 8) / 25 + 1) / 3 + 15) % 30;
  const int l = (32 + 2 * (b % 4) + 2 * (y / 4) - h - y % 4) % 7, m = (a + 11 * h + 22 * l) / 451;
  const int64_t easter = dayOf(c.year, (h + l - 7 * m + 114) / 31, (h + l - 7 * m + 114) % 31 + 1);
  if (md == 1225 || md == 1226 || md == 101 || day == easter - 2) return Holiday::All;
  // At a weekend, the next working days instead.
  if ((md == 1227 || md == 1228) && w < 2) return Holiday::All;
  if (w == 0 && (md == 102 || md == 103)) return Holiday::All;
  if (w == 0 && c.month == 5 && (c.day <= 7 || c.day >= 25)) return Holiday::All;
  // Not in all four nations: Easter Monday, August, 2 January, St Patrick, 12 July, St Andrew.
  if (day == easter + 1 || (w == 0 && c.month == 8 && (c.day <= 7 || c.day >= 25))) return Holiday::Some;
  for (const int d : {102, 317, 712, 1130})
    if (md == d || (w < 2 && day - dayOf(c.year, d / 100, d % 100) <= 3 && day > dayOf(c.year, d / 100, d % 100))) return Holiday::Some;
  return Holiday::No;
}

bool ShutHours::readSpans(std::string_view text, std::vector<Span>* out) {
  for (const auto part : split(text, '+')) {
    const auto f = split(part, ';');
    if (f.size() < 2 || f.size() > 3) return false;
    const auto t = split(f[1], '-');
    Span s;
    if (t.size() != 2 || !number(f[0], &s.days) || !number(t[0], &s.from) || !number(t[1], &s.to)) return false;
    if ((s.days & 255) == 0 || s.days > 511 || s.from < 0 || s.from >= 1440 || s.to < 0 || s.to > 1440) return false;
    if (s.to <= s.from) s.to += 1440;  // past midnight: that night belongs to the day it began
    if (f.size() == 3) {
      const auto d = split(f[2], '-');
      if (d.size() != 2 || !number(d[0], &s.first) || !number(d[1], &s.last) || s.first < 101 || s.last < 101) return false;
    }
    out->push_back(s);
  }
  return true;
}

ShutHours ShutHours::read(std::string_view text) {
  ShutHours h;
  const size_t slash = text.find('/');
  const auto shut = text.substr(0, slash);
  if (shut.empty() && slash == text.npos) return h;
  if (!shut.empty() && !readSpans(shut, &h.shut_)) return h;
  if (slash != text.npos && !readSpans(text.substr(slash + 1), &h.open_)) return h;
  h.always_ = false;
  return h;
}

bool ShutHours::open(int64_t fromUtc, int64_t toUtc) const {
  if (always_ || toUtc < fromUtc || toUtc - fromUtc > 86400) return false;
  const UkTime a = UkTime::at(fromUtc), b = UkTime::at(toUtc);
  // Minutes from the midnight that began the first day. When the clock goes back within it, the hour that comes twice is one.
  const int from = a.minute, to = std::max(from, static_cast<int>(b.day - a.day) * 1440 + b.minute);
  std::vector<std::pair<int, int>> open;
  for (int k = -1; k <= static_cast<int>(b.day - a.day); ++k) {
    const int64_t day = a.day + k;
    const Civil c = civil(day);
    const int md = c.month * 100 + c.day, bit = 1 << weekday(day);
    const Holiday holiday = bankHoliday(day);
    auto inSeason = [&](const Span& s) {
      return s.first == 0 || (s.first <= s.last ? md >= s.first && md <= s.last : md >= s.first || md <= s.last);
    };
    for (const Span& s : shut_) {
      // Shut when it could be: a holiday in one part of the country may be one here or not.
      const bool on = ((s.days & bit) != 0 && !((s.days & kNotHoliday) != 0 && holiday == Holiday::All)) || ((s.days & kHoliday) != 0 && holiday != Holiday::No);
      if (on && inSeason(s) && from < k * 1440 + s.to && to >= k * 1440 + s.from) return false;
    }
    for (const Span& s : open_) {
      const bool on = ((s.days & bit) != 0 && !((s.days & kNotHoliday) != 0 && holiday != Holiday::No)) || ((s.days & kHoliday) != 0 && holiday == Holiday::All);
      if (on && inSeason(s)) open.push_back({k * 1440 + s.from, k * 1440 + s.to});
    }
  }
  if (open_.empty()) return true;
  std::sort(open.begin(), open.end());
  int done = from;
  for (const auto& [x, y] : open) {
    if (x > done) return false;
    done = std::max(done, y);
    if (done > to) return true;
  }
  return false;
}

int TimedRoads::addHours(std::string_view text) {
  const auto [it, fresh] = hoursOf_.try_emplace(std::string(text), static_cast<int>(hours_.size()));
  if (fresh) hours_.push_back(ShutHours::read(text));
  return it->second;
}

std::shared_ptr<TimedRoads> TimedRoads::read(std::string_view text) {
  if (text.substr(0, 4) != "V\t1\t") return nullptr;
  auto out = std::make_shared<TimedRoads>();
  for (size_t i = 0; i < text.size();) {
    size_t j = text.find('\n', i);
    if (j == text.npos) j = text.size();
    const auto f = split(text.substr(i, j - i), '\t');
    i = j + 1;
    if (f[0] == "P" && f.size() >= 9) {
      Piece p;
      if (!number(f[1], &p.way) || !number(f[2], &p.dirs) || !number(f[4], &p.avoid) || !number(f[5], &p.realMs) || !number(f[6], &p.costMs)) continue;
      p.endsThere = f[3].find('d') != f[3].npos;
      int64_t lat = 0, lon = 0;
      bool good = p.dirs >= 1 && p.dirs <= 3 && p.realMs >= 0 && p.costMs >= 0;
      const auto nodes = split(f[8], ' ');
      for (const auto n : nodes) {
        const auto v = split(n, ',');
        int64_t id = 0, a = 0, b = 0;
        if (v.size() != 3 || !number(v[0], &id) || !number(v[1], &a) || !number(v[2], &b)) {
          good = false;
          break;
        }
        lat += a, lon += b;
        // A barrier has its number below zero.
        if (p.nodes.empty()) p.cutA = id < 0;
        p.cutB = id < 0;
        p.nodes.push_back(id < 0 ? -id : id);
        const LatLon at{static_cast<double>(lat) / 1e6, static_cast<double>(lon) / 1e6};
        p.alongM.push_back(p.points.empty() ? 0.0 : p.alongM.back() + distanceM(p.points.back(), at));
        p.points.push_back(at);
      }
      if (!good || p.points.size() < 2) continue;
      p.hours = out->addHours(f[7]);
      out->pieces_.push_back(std::move(p));
    } else if (f[0] == "T" && f.size() >= 7) {
      Turn t;
      int64_t lat = 0, lon = 0;
      if (!number(f[1], &t.node) || !number(f[2], &t.from) || !number(f[3], &t.to) || !number(f[5], &lat) || !number(f[6], &lon)) continue;
      t.place = {static_cast<double>(lat) / 1e6, static_cast<double>(lon) / 1e6};
      t.hours = out->addHours(f[4]);
      out->turns_.push_back(t);
    } else if ((f[0] == "B" || f[0] == "O") && f.size() >= 4) {
      Rule r{};
      int64_t from = 0;
      if (!number(f[1], &r.node) || !number(f[2], &from) || !number(f[3], &r.to)) continue;
      r.only = f[0] == "O";
      out->rules_[from].push_back(r);
    }
  }
  // Which are joined together.
  auto& all = out->pieces_;
  std::vector<int32_t> top(all.size());
  std::iota(top.begin(), top.end(), 0);
  auto find = [&](int32_t x) {
    while (top[static_cast<size_t>(x)] != x) x = top[static_cast<size_t>(x)] = top[static_cast<size_t>(top[static_cast<size_t>(x)])];
    return x;
  };
  for (size_t k = 0; k < all.size(); ++k) {
    const Piece& p = all[k];
    out->ways_.insert(p.way);
    for (const bool last : {false, true}) {
      if (last && p.nodes.back() == p.nodes.front()) continue;
      auto& here = out->at_[last ? p.nodes.back() : p.nodes.front()];
      if (!here.empty() && !(last ? p.cutB : p.cutA)) top[static_cast<size_t>(find(static_cast<int32_t>(k)))] = find(here.front());
      here.push_back(static_cast<int32_t>(k));
    }
    int64_t cell = -1;
    for (size_t n = 0; n < p.points.size(); ++n) {
      const int64_t c = cellOf(p.points[n].lat, p.points[n].lon);
      if (c != cell) out->cells_[c].push_back(static_cast<int32_t>(k));
      cell = c;
    }
  }
  std::unordered_map<int32_t, int> number;
  for (size_t k = 0; k < all.size(); ++k) {
    const auto [it, fresh] = number.try_emplace(find(static_cast<int32_t>(k)), static_cast<int>(out->groups_.size()));
    if (fresh) out->groups_.emplace_back();
    all[k].group = it->second;
    out->groups_[static_cast<size_t>(it->second)].push_back(static_cast<int32_t>(k));
  }
  return out;
}

const std::vector<int32_t>& TimedRoads::at(int64_t node) const {
  static const std::vector<int32_t> none;
  const auto it = at_.find(node);
  return it == at_.end() ? none : it->second;
}

bool TimedRoads::allowed(int64_t node, int64_t fromWay, int64_t toWay) const {
  const auto it = rules_.find(fromWay);
  if (it == rules_.end()) return true;
  bool only = false, named = false;
  for (const Rule& r : it->second) {
    if (r.node != 0 && r.node != node) continue;
    if (r.only) {
      // "Only that one", where the two meet: said without the place, it holds wherever the road is left.
      only = true;
      named |= r.to == toWay;
    } else if (r.to == toWay || r.to == 0) {
      return false;
    }
  }
  return !only || named;
}

std::vector<int32_t> TimedRoads::near(LatLon p, double maxM) const {
  std::vector<int32_t> out;
  const double lat = maxM / 111'000.0 + 0.003, lon = lat / std::max(0.2, std::cos(p.lat * 0.017453292519943295));  // a road may cross a cell without a point in it
  for (double y = std::floor((p.lat - lat) / kCell); y <= std::floor((p.lat + lat) / kCell); ++y)
    for (double x = std::floor((p.lon - lon) / kCell); x <= std::floor((p.lon + lon) / kCell); ++x)
      if (const auto c = cells_.find(cellOf((y + 0.5) * kCell, (x + 0.5) * kCell)); c != cells_.end()) out.insert(out.end(), c->second.begin(), c->second.end());
  std::sort(out.begin(), out.end());
  out.erase(std::unique(out.begin(), out.end()), out.end());
  return out;
}

}  // namespace dm
