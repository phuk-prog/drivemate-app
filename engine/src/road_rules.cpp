#include "dm/road_rules.hpp"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstdio>
#include <fstream>

namespace dm {

namespace {

constexpr int kWeek = 7 * 1440;
constexpr int32_t kNeverMs = 4 * 3'600'000;   // shut: only when nothing else gets there
constexpr int32_t kIntoZoneMs = 40 * 60'000;  // rather up to 40 minutes longer than pay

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
T number(std::string_view s, T otherwise = {}) {
  if constexpr (std::is_floating_point_v<T>) {
    // (No from_chars for floating point on Android's library.)
    char buf[32] = {};
    s.copy(buf, sizeof buf - 1);
    char* end = nullptr;
    const double v = std::strtod(buf, &end);
    return end == buf ? otherwise : static_cast<T>(v);
  } else {
    T v{};
    return std::from_chars(s.data(), s.data() + s.size(), v).ec == std::errc{} ? v : otherwise;
  }
}

void readFees(std::string_view s, int* low, int* high) {
  const auto f = split(s, ',');
  for (size_t i = 0; i < 4; ++i) {
    low[i] = high[i] = -1;
    if (i >= f.size() || f[i] == "?") continue;
    const auto range = split(f[i], '-');
    low[i] = number<int>(range.front());
    high[i] = number<int>(range.back());
  }
}

int feeClass(const Vehicle& v) { return v.kind == Vehicle::Lorry ? 3 : v.kind == Vehicle::Van ? 2 : v.kind == Vehicle::Motorbike ? 1 : 0; }

}  // namespace

int vehicleLimitMph(const Vehicle& v, int signMph, bool motorway, bool dual, bool scotland) {
  if (signMph <= 0) return signMph;
  int most = 70;
  switch (v.kind) {
    case Vehicle::Van: most = motorway ? 70 : dual ? 60 : 50; break;
    case Vehicle::Caravan: most = motorway || dual ? 60 : 50; break;
    case Vehicle::Lorry:
      if (v.weightT > 0 && v.weightT <= 7.5) most = motorway ? 70 : dual ? 60 : 50;
      else most = motorway ? 60 : dual ? (scotland ? 50 : 60) : (scotland ? 40 : 50);
      break;
    default: break;
  }
  return std::min(signMph, most);
}

bool lowerLorryLimits(LatLon p) {
  if (p.lon < -5.4) return true;
  if (p.lon < -3.6) return p.lat > 54.63;
  if (p.lon < -3.05) return p.lat > 54.97;
  return p.lat > 54.99 + (p.lon + 3.05) / (3.05 - 2.03) * (55.81 - 54.99);
}

bool spotMatters(const Roadside::Passed& p, const Vehicle& v) {
  using Spot = Roadside::Spot;
  if (p.kind != Spot::Height && p.kind != Spot::Width && p.kind != Spot::Weight) return true;
  if (v.kind == Vehicle::Motorbike) return p.kind == Spot::Height && p.value < 1.9;
  // A car whose size was not given: as big as they come, with something on the roof.
  if (p.kind == Spot::Height) return p.value < (v.heightM > 0 ? v.heightM + 0.25 : 2.2);
  if (p.kind == Spot::Width) return p.value < (v.widthM > 0 ? v.widthM + 0.2 : 2.15);
  return p.value < (v.weightT > 0 ? v.weightT + 0.01 : 2.5);
}

void useVehicle(const Route& route, Guidance& g, const Vehicle& v) {
  g.spots.erase(std::remove_if(g.spots.begin(), g.spots.end(), [&](const Roadside::Passed& p) { return !spotMatters(p, v); }), g.spots.end());
  if (v.kind == Vehicle::Car || v.kind == Vehicle::Motorbike) return;
  for (size_t i = 0; i < g.pieces.size() && i < route.points.size(); ++i) {
    RoadPiece& p = g.pieces[i];
    p.speedLimitMph = vehicleLimitMph(v, p.speedLimitMph, p.motorway, p.dual, v.kind == Vehicle::Lorry && lowerLorryLimits(route.points[i]));
  }
}

Hours::Hours(std::string_view text) {
  if (text.empty()) return;
  for (const auto part : split(text, '+')) {
    const size_t semi = part.find(';'), dash = part.find('-');
    if (semi == part.npos || dash == part.npos) continue;
    const int days = number<int>(part.substr(0, semi)), from = number<int>(part.substr(semi + 1, dash - semi - 1));
    int to = number<int>(part.substr(dash + 1));
    if (to <= from) to += 1440;  // past midnight
    for (int d = 0; d < 7; ++d)
      if (days >> d & 1) spans_.push_back({d * 1440 + from, d * 1440 + to});
  }
  if (spans_.empty()) spans_.push_back({0, kWeek});  // not understood: always
}

bool Hours::within(int from, int to) const {
  if (spans_.empty()) return true;
  for (const Span& s : spans_)
    for (const int shift : {-kWeek, 0, kWeek})
      if (from < s.to + shift && to >= s.from + shift) return true;
  return false;
}

bool RoadRules::Zone::holds(LatLon p) const {
  if (p.lat < south || p.lat > north || p.lon < west || p.lon > east) return false;
  bool in = false;
  for (const auto& r : rings)
    for (size_t i = 0, j = r.size() - 1; i < r.size(); j = i++)
      if ((r[i].lat > p.lat) != (r[j].lat > p.lat) &&
          p.lon < (r[j].lon - r[i].lon) * (p.lat - r[i].lat) / (r[j].lat - r[i].lat) + r[i].lon)
        in = !in;
  return in;
}

bool RoadRules::Zone::open(int day) const {
  if (offFrom == 0) return true;
  const bool off = offFrom <= offTo ? day >= offFrom && day <= offTo : day >= offFrom || day <= offTo;
  return !off;
}

std::shared_ptr<RoadRules> RoadRules::read(std::string_view text) {
  if (text.substr(0, 4) != "V\t1\t") return nullptr;
  auto out = std::make_shared<RoadRules>();
  std::unordered_map<std::string, int> tollIds;
  for (size_t i = 0; i < text.size();) {
    size_t j = text.find('\n', i);
    if (j == text.npos) j = text.size();
    const auto f = split(text.substr(i, j - i), '\t');
    i = j + 1;
    if (f[0] == "V" && f.size() >= 4) {
      out->mapDate_ = f[2];
      out->pricesDate_ = f[3];
    } else if (f[0] == "R" && f.size() >= 7 && !f[2].empty()) {
      Rule r;
      r.way = number<int64_t>(f[1]);
      r.kind = f[2][0];
      r.value = number<float>(f[3]);
      r.classes = number<int>(f[4]);
      r.endsThere = f[5].find('d') != f[5].npos;
      r.hours = Hours(f[6]);
      out->ofWay_.emplace(r.way, static_cast<int32_t>(out->rules_.size()));
      out->rules_.push_back(std::move(r));
    } else if (f[0] == "Z" && f.size() >= 9) {
      Zone z;
      z.name = f[2];
      z.kind = f[3];
      readFees(f[4], z.low, z.high);
      z.hours = Hours(f[5]);
      if (f[6].size() == 9) {
        z.offFrom = number<int>(f[6].substr(0, 4));
        z.offTo = number<int>(f[6].substr(5));
      }
      z.note = f[7];
      for (const auto ring : split(f[8], '|')) {
        auto& r = z.rings.emplace_back();
        for (const auto p : split(ring, ' ')) {
          const size_t comma = p.find(',');
          if (comma == p.npos) continue;
          const LatLon q{number<double>(p.substr(0, comma)), number<double>(p.substr(comma + 1))};
          r.push_back(q);
          z.south = std::min(z.south, q.lat), z.north = std::max(z.north, q.lat);
          z.west = std::min(z.west, q.lon), z.east = std::max(z.east, q.lon);
        }
        if (r.size() < 3) z.rings.pop_back();
      }
      out->zones_.push_back(std::move(z));
    } else if (f[0] == "T" && f.size() >= 6) {
      Toll t;
      t.name = f[2];
      readFees(f[3], t.low, t.high);
      t.hours = Hours(f[4]);
      t.note = f[5];
      tollIds[std::string(f[1])] = static_cast<int>(out->tolls_.size());
      out->tolls_.push_back(std::move(t));
    } else if (f[0] == "W" && f.size() >= 3) {
      if (const auto t = tollIds.find(std::string(f[2])); t != tollIds.end()) out->tollOf_[number<int64_t>(f[1])] = t->second;
    }
  }
  return out;
}

void RoadRules::bind(const RoutingCore& core, const std::string& cache) {
  if (core_ == &core) return;
  bound_.clear();
  gates_.clear();
  const uint64_t stamp = core.stamp() ^ (rules_.size() * 1'000'003ULL + zones_.size()) ^
                         std::hash<std::string>{}(mapDate_ + pricesDate_);
  if (!cache.empty()) {
    std::ifstream f(cache, std::ios::binary);
    uint64_t head[3] = {};
    if (f.read(reinterpret_cast<char*>(head), sizeof head) && head[0] == stamp && head[1] < 50'000'000 && head[2] == zones_.size()) {
      bound_.resize(head[1]);
      bool good = static_cast<bool>(f.read(reinterpret_cast<char*>(bound_.data()), static_cast<std::streamsize>(head[1] * sizeof bound_[0])));
      for (size_t z = 0; good && z < zones_.size(); ++z) {
        uint64_t n = 0;
        good = static_cast<bool>(f.read(reinterpret_cast<char*>(&n), sizeof n)) && n < 1'000'000;
        if (!good) break;
        gates_.emplace_back(n);
        good = static_cast<bool>(f.read(reinterpret_cast<char*>(gates_.back().data()), static_cast<std::streamsize>(n * 4)));
      }
      const int32_t pieces = core.pieces();
      for (const auto& [s, r] : bound_) good &= s >= 0 && s < pieces && r >= 0 && static_cast<size_t>(r) < rules_.size();
      for (const auto& g : gates_)
        for (const int32_t s : g) good &= s >= 0 && s < pieces * 2;
      if (good) {
        core_ = &core;
        return;
      }
    }
    bound_.clear();
    gates_.clear();
  }
  std::vector<int64_t> ways;
  for (const auto& [w, r] : ofWay_) ways.push_back(w);
  std::sort(ways.begin(), ways.end());
  ways.erase(std::unique(ways.begin(), ways.end()), ways.end());
  core.piecesOf(ways, [&](int32_t piece, int64_t way) {
    const auto [a, b] = ofWay_.equal_range(way);
    for (auto i = a; i != b; ++i) bound_.emplace_back(piece, i->second);
  });
  std::sort(bound_.begin(), bound_.end());
  for (const Zone& z : zones_) {
    std::vector<int32_t> in;
    for (const auto& ring : z.rings)
      for (const int32_t p : core.piecesNear(ring)) {
        const auto [a, b] = core.endsOf(p);
        const bool ia = z.holds(a), ib = z.holds(b);
        if (ia != ib) in.push_back(p * 2 + (ib ? 0 : 1));  // the direction that goes in
      }
    std::sort(in.begin(), in.end());
    in.erase(std::unique(in.begin(), in.end()), in.end());
    gates_.push_back(std::move(in));
  }
  core_ = &core;
  if (cache.empty()) return;
  // Written beside and put in place, so that a half-written one is never read.
  const std::string part = cache + ".part";
  {
    std::ofstream f(part, std::ios::binary | std::ios::trunc);
    const uint64_t head[3] = {stamp, bound_.size(), gates_.size()};
    f.write(reinterpret_cast<const char*>(head), sizeof head);
    f.write(reinterpret_cast<const char*>(bound_.data()), static_cast<std::streamsize>(bound_.size() * sizeof bound_[0]));
    for (const auto& g : gates_) {
      const uint64_t n = g.size();
      f.write(reinterpret_cast<const char*>(&n), sizeof n);
      f.write(reinterpret_cast<const char*>(g.data()), static_cast<std::streamsize>(n * 4));
    }
    if (!f.flush()) return;
  }
  std::rename(part.c_str(), cache.c_str());
}

bool RoadRules::applies(const Rule& r, const Vehicle& v) {
  if ((r.classes & v.kind) == 0) return false;
  switch (r.kind) {
    case 'H': return v.heightM > 0 && v.heightM > r.value - 0.001;
    case 'W': return v.widthM > 0 && v.widthM > r.value - 0.001;
    case 'L': return v.lengthM > 0 && v.lengthM > r.value + 0.001;
    case 'T': return v.weightT > 0 && v.weightT > r.value + 0.001;
    // The weight on one axle, where the driver has not given it: a lorry's heaviest is about 40% of a small one, and never above 11.5 t.
    case 'A': return (v.axleT > 0 ? v.axleT : std::min(11.5, v.weightT * 0.4)) > r.value + 0.001;
    case 'X': return true;
    default: return false;
  }
}

std::shared_ptr<const LiveRoads> RoadRules::roads(const Vehicle& v, LatLon from, int minute) const {
  if (!core_) return nullptr;
  auto out = std::make_shared<LiveRoads>();
  out->core = core_->identity();
  auto put = [&](int32_t state, int32_t ms) {
    int32_t& have = out->ruleMs[state];
    have = std::max(have, ms);
  };
  // The roads that are open only at times are not in the map proper: which of them this vehicle must keep off.
  if (core_->timed())
    for (const Rule& r : rules_)
      if (applies(r, v) && (r.hours.always() || (r.classes & Vehicle::Car) == 0) && core_->timed()->has(r.way)) out->shutWays.insert(r.way);
  for (const auto& [piece, index] : bound_) {
    const Rule& r = rules_[static_cast<size_t>(index)];
    if ((r.classes & v.kind) == 0) continue;
    const auto [real, at] = core_->pieceInfo(piece);
    double times = 0;
    if (r.kind == 'S') {
      // How much longer a way round is worth, as a part of the time on it: more for what is hard to pass or reverse with.
      const bool big = v.kind == Vehicle::Caravan || v.kind == Vehicle::Lorry;
      times = r.value > 2 ? 6.0 : r.value > 1 ? (big ? 7.0 : v.kind == Vehicle::Van ? 1.5 : 0.6) : big ? 3.0 : v.kind == Vehicle::Van ? 0.8 : 0.3;
      if (v.kind == Vehicle::Motorbike) continue;
    } else if (!applies(r, v)) {
      continue;
    } else if (!r.hours.always()) {
      // When the car could be there: between the straight line at 60 mph and twice that way at 25.
      const double d = distanceM(from, at);
      const int early = minute + static_cast<int>(d / 27.0 / 60.0), late = minute + static_cast<int>(d * 1.6 / 11.0 / 60.0) + 5;
      if (!r.hours.within(early, late)) continue;
    }
    const int32_t ms = r.kind == 'S' ? static_cast<int32_t>(real * times) : r.endsThere ? static_cast<int32_t>(std::min(real * 25.0, 1.5e6)) : kNeverMs;
    put(piece * 2, ms);
    put(piece * 2 + 1, ms);
  }
  for (size_t z = 0; z < zones_.size() && z < gates_.size(); ++z) {
    const Zone& zone = zones_[z];
    const bool banned = zone.kind == "ban";
    if (zone.kind != "all" && v.clean) continue;
    if (!banned && (!v.avoidZones || zone.high[feeClass(v)] == 0)) continue;
    const double d = distanceM(from, {(zone.south + zone.north) / 2, (zone.west + zone.east) / 2});
    if (!zone.hours.within(minute + static_cast<int>(d / 27.0 / 60.0), minute + static_cast<int>(d * 1.6 / 11.0 / 60.0) + 5)) continue;
    for (const int32_t s : gates_[z]) put(s, banned ? kNeverMs : kIntoZoneMs);
  }
  return out->ruleMs.empty() && out->shutWays.empty() ? nullptr : out;
}

std::vector<RoadRules::Charge> RoadRules::charges(const Route& r, const Vehicle& v, int minute, int day) const {
  std::vector<Charge> out;
  const int c = feeClass(v);
  std::vector<double> along(r.points.size(), 0.0);
  for (size_t i = 1; i < r.points.size(); ++i) along[i] = along[i - 1] + distanceM(r.points[i - 1], r.points[i]);
  auto when = [&](size_t i) { return (minute + static_cast<int>((i < r.elapsedS.size() ? r.elapsedS[i] : 0.0) / 60.0)) % kWeek; };
  for (const Zone& z : zones_) {
    if ((z.kind != "all" && v.clean) || (z.high[c] == 0 && z.kind != "ban") || !z.open(day)) continue;
    for (size_t i = 0; i < r.points.size(); ++i) {
      if (!z.holds(r.points[i]) || !z.hours.within(when(i), when(i))) continue;
      out.push_back({z.name, z.note, z.low[c], z.high[c], z.kind == "ban", along[i]});
      break;
    }
  }
  std::vector<char> paid(tolls_.size(), 0);
  for (size_t i = 0; i < r.ways.size(); ++i) {
    const auto t = tollOf_.find(r.ways[i]);
    if (t == tollOf_.end() || paid[static_cast<size_t>(t->second)]) continue;
    const Toll& toll = tolls_[static_cast<size_t>(t->second)];
    if (toll.high[c] == 0 || !toll.hours.within(when(i), when(i))) continue;
    paid[static_cast<size_t>(t->second)] = 1;
    out.push_back({toll.name, toll.note, toll.low[c], toll.high[c], false, i < along.size() ? along[i] : 0.0});
  }
  return out;
}

std::vector<RoadRules::Passed> RoadRules::passed(const Route& r, const Vehicle& v, int minute) const {
  std::vector<Passed> out;
  double at = 0;
  int64_t last = 0;
  for (size_t i = 0; i < r.ways.size() && i + 1 < r.points.size(); ++i) {
    if (r.ways[i] != last) {
      last = r.ways[i];
      const auto [a, b] = ofWay_.equal_range(last);
      for (auto k = a; k != b; ++k) {
        const Rule& rule = rules_[static_cast<size_t>(k->second)];
        const int now = (minute + static_cast<int>((i < r.elapsedS.size() ? r.elapsedS[i] : 0.0) / 60.0)) % kWeek;
        if (!applies(rule, v) || !rule.hours.within(now - 5, now + 10)) continue;
        // One sign over a road drawn in several pieces is one limit.
        if (!out.empty() && out.back().kind == rule.kind && out.back().value == rule.value && at - out.back().atM < 500.0) continue;
        out.push_back({at, rule.kind, rule.value, rule.endsThere});
      }
    }
    at += distanceM(r.points[i], r.points[i + 1]);
  }
  return out;
}

std::shared_ptr<const LiveRoads> together(std::shared_ptr<const LiveRoads> live, std::shared_ptr<const LiveRoads> rules) {
  if (!rules || (rules->ruleMs.empty() && rules->shutWays.empty())) return live;
  if (!live || (live->extraMs.empty() && live->shutWays.empty()) || live->core != rules->core) return rules;
  auto out = std::make_shared<LiveRoads>(*live);
  out->ruleMs = rules->ruleMs;
  out->shutWays.insert(rules->shutWays.begin(), rules->shutWays.end());
  return out;
}

}  // namespace dm
