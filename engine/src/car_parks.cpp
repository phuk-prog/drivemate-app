#include "dm/car_parks.hpp"

#include <fcntl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <map>

namespace dm {
namespace {

template <typename T>
T get(const uint8_t* p) {
  T v;
  std::memcpy(&v, p, sizeof v);
  return v;
}

constexpr double kDeg = 111'195.0;

struct Flat {
  LatLon o;
  double kx;
  explicit Flat(LatLon at) : o(at), kx(kDeg * std::cos(at.lat * 3.14159265358979323846 / 180)) {}
  std::pair<double, double> to(LatLon p) const { return {(p.lon - o.lon) * kx, (p.lat - o.lat) * kDeg}; }
  LatLon back(double x, double y) const { return {o.lat + y / kDeg, o.lon + x / kx}; }
};

// Along `line` from its start; past the end: the end.
LatLon alongLine(const std::vector<LatLon>& line, double m) {
  for (size_t i = 0; i + 1 < line.size(); ++i) {
    const double l = distanceM(line[i], line[i + 1]);
    if (m <= l && l > 0) return {line[i].lat + (line[i + 1].lat - line[i].lat) * m / l, line[i].lon + (line[i + 1].lon - line[i].lon) * m / l};
    m -= l;
  }
  return line.back();
}

}  // namespace

bool CarPark::holds(LatLon p) const {
  bool in = false;
  for (size_t i = 0, j = corners.size() - 1; i < corners.size(); j = i++) {
    const LatLon &a = corners[i], &b = corners[j];
    if ((a.lat > p.lat) != (b.lat > p.lat) && p.lon < (b.lon - a.lon) * (p.lat - a.lat) / (b.lat - a.lat) + a.lon) in = !in;
  }
  return in;
}

double CarPark::offM(LatLon p) const {
  if (corners.empty()) return 1e9;
  if (corners.size() < 3) return distanceM(p, corners[0]);
  if (holds(p)) return 0;
  const Flat f(p);
  double best = 1e9;
  for (size_t i = 0, j = corners.size() - 1; i < corners.size(); j = i++) {
    const auto [ax, ay] = f.to(corners[j]);
    const auto [bx, by] = f.to(corners[i]);
    const double dx = bx - ax, dy = by - ay, l2 = dx * dx + dy * dy, t = l2 > 0 ? std::clamp(-(ax * dx + ay * dy) / l2, 0.0, 1.0) : 0.0;
    best = std::min(best, std::hypot(ax + dx * t, ay + dy * t));
  }
  return best;
}

CarParks::~CarParks() {
  if (map_ && map_ != MAP_FAILED) munmap(map_, size_);
  if (fd_ >= 0) close(fd_);
}

std::shared_ptr<const CarParks> CarParks::open(const std::string& path) {
  auto c = std::shared_ptr<CarParks>(new CarParks());
  c->fd_ = ::open(path.c_str(), O_RDONLY | O_CLOEXEC);
  struct stat st {};
  if (c->fd_ < 0 || fstat(c->fd_, &st) != 0 || st.st_size < 24) return nullptr;
  c->size_ = static_cast<size_t>(st.st_size);
  c->map_ = mmap(nullptr, c->size_, PROT_READ, MAP_SHARED, c->fd_, 0);
  if (c->map_ == MAP_FAILED) return nullptr;
  const auto* p = static_cast<const uint8_t*>(c->map_);
  if (std::memcmp(p, "DMPARK01", 8) != 0) return nullptr;
  c->cells_ = get<int32_t>(p + 12);
  c->cell_ = get<int32_t>(p + 16);
  if (c->cells_ < 0 || c->cell_ < 100 || 20 + static_cast<size_t>(c->cells_) * 12 + 4 > c->size_) return nullptr;
  c->keys_ = p + 20;
  c->starts_ = c->keys_ + static_cast<size_t>(c->cells_) * 8;
  c->blob_ = c->starts_ + (static_cast<size_t>(c->cells_) + 1) * 4;
  if (static_cast<size_t>(c->blob_ - p) + static_cast<uint32_t>(get<int32_t>(c->starts_ + static_cast<size_t>(c->cells_) * 4)) > c->size_) return nullptr;  // cut short
  return c;
}

std::vector<CarPark> CarParks::in(double south, double west, double north, double east) const {
  std::vector<CarPark> out;
  const auto row = [&](double d, double from) { return static_cast<int64_t>(std::floor((d + from) * 1e6 / cell_)); };
  for (int64_t y = row(south, 90) - 1; y <= row(north, 90) + 1; ++y) {
    const int64_t from = y << 32 | (row(west, 180) - 1), to = y << 32 | (row(east, 180) + 1);
    int32_t lo = 0, hi = cells_;
    while (lo < hi) {
      const int32_t mid = lo + (hi - lo) / 2;
      if (get<int64_t>(keys_ + int64_t(mid) * 8) < from) lo = mid + 1;
      else hi = mid;
    }
    for (; lo < cells_; ++lo) {
      const int64_t key = get<int64_t>(keys_ + int64_t(lo) * 8);
      if (key > to) break;
      const uint8_t* last = static_cast<const uint8_t*>(map_) + size_;
      const uint8_t* p = blob_ + static_cast<uint32_t>(get<int32_t>(starts_ + int64_t(lo) * 4));
      const uint8_t* end = blob_ + static_cast<uint32_t>(get<int32_t>(starts_ + int64_t(lo) * 4 + 4));
      if (end > last || p > end) continue;
      const auto varint = [&] {
        uint32_t v = 0;
        for (int shift = 0; p < end && shift < 35; shift += 7) {
          const uint8_t b = *p++;
          v |= static_cast<uint32_t>(b & 127) << shift;
          if ((b & 128) == 0) break;
        }
        return v;
      };
      const auto zigzag = [&] {
        const uint32_t v = varint();
        return static_cast<int32_t>(v >> 1) ^ -static_cast<int32_t>(v & 1);
      };
      int64_t cy = (key >> 32) * cell_, cx = (key & 0xFFFFFFFF) * cell_;
      while (p < end) {
        CarPark c;
        const uint32_t w = varint(), letters = varint();
        if (letters > static_cast<uint32_t>(end - p)) break;
        c.who = static_cast<CarPark::Who>(std::min(w & 3u, 2u));
        c.kind = static_cast<CarPark::Kind>(w >> 2 & 3);
        c.fee = static_cast<int>(w >> 4 & 3);
        c.entrance = (w & 64) != 0;
        if (c.entrance && w >= 128) c.in = (w & 128) != 0, c.out = (w & 256) != 0, c.leadsM = 10.0 * (w >> 9);
        c.name.assign(reinterpret_cast<const char*>(p), letters);
        p += letters;
        const uint32_t n = varint();
        if (n == 0 || n > static_cast<uint32_t>(end - p)) break;
        double s = 90, l = 180, t = -90, r = -180;
        for (uint32_t k = 0; k < n; ++k) {
          cy += zigzag(), cx += zigzag();
          const LatLon q{static_cast<double>(cy) / 1e6 - 90, static_cast<double>(cx) / 1e6 - 180};
          s = std::min(s, q.lat), t = std::max(t, q.lat), l = std::min(l, q.lon), r = std::max(r, q.lon);
          c.corners.push_back(q);
        }
        if (t < south || s > north || r < west || l > east) continue;
        const Flat f(c.corners[0]);
        double twice = 0;
        for (size_t i = 0, j = c.corners.size() - 1; i < c.corners.size(); j = i++) {
          const auto [ax, ay] = f.to(c.corners[j]);
          const auto [bx, by] = f.to(c.corners[i]);
          twice += ax * by - bx * ay;
        }
        c.groundM2 = std::fabs(twice) / 2;
        out.push_back(std::move(c));
      }
    }
  }
  return out;
}

std::vector<ParkGate> CarParks::gates(const RoutingCore& core, const CarPark& park) const {
  std::vector<ParkGate> out;
  if (park.corners.size() < 3) return out;
  double s = 90, w = 180, n = -90, e = -180;
  for (const LatLon& c : park.corners) s = std::min(s, c.lat), n = std::max(n, c.lat), w = std::min(w, c.lon), e = std::max(e, c.lon);
  const double pad = 30 / kDeg;
  const std::vector<CarPark> round = in(s - pad, w - 2 * pad, n + pad, e + 2 * pad);
  const auto same = [&](const CarPark& c) { return c.corners.size() == park.corners.size() && c.corners[0].lat == park.corners[0].lat && c.corners[0].lon == park.corners[0].lon; };
  // Another part of the same car park, or a neighbour's that is only reached from here.
  const auto inAnother = [&](LatLon p) { return std::any_of(round.begin(), round.end(), [&](const CarPark& c) { return !c.entrance && c.corners.size() >= 3 && c.who == park.who && !same(c) && c.holds(p); }); };
  std::vector<int> ends;  // for each way in, the end of its road that is inside
  const auto put = [&](ParkGate g, int end) {
    for (ParkGate& o : out)
      if (distanceM(o.at, g.at) < 9) {
        if (g.in && !o.in) o.within = g.within, o.bearingDeg = g.bearingDeg;
        o.in = o.in || g.in, o.out = o.out || g.out;
        return;
      }
    out.push_back(g);
    ends.push_back(end);
  };
  constexpr double kIn = 7.0;  // so far beyond the outline a car is in it
  const Flat f(park.corners[0]);
  // The roads inside, joined up: some ways in lead to a corner of it only.
  std::map<std::pair<int64_t, int64_t>, int> spots;
  std::vector<int> part;
  std::vector<double> length;
  const auto root = [&](int v) {
    while (part[static_cast<size_t>(v)] != v) v = part[static_cast<size_t>(v)];
    return v;
  };
  const auto spot = [&](LatLon p) {
    const auto [it, fresh] = spots.try_emplace({std::llround(p.lat * 1e6), std::llround(p.lon * 1e6)}, static_cast<int>(part.size()));
    if (fresh) part.push_back(it->second), length.push_back(0);
    return it->second;
  };
  struct Near {
    double offM = 1e9;
    ParkGate g;
  } closest;
  for (const int32_t i : core.piecesIn(s - pad, w - 2 * pad, n + pad, e + 2 * pad)) {
    RoutingCore::SegmentInfo road;
    if (!core.segment(i, &road) || road.points.size() < 2 || !road.connected || (!road.along && !road.back)) continue;
    double done = 0, whole = 0;
    for (size_t k = 0; k + 1 < road.points.size(); ++k) whole += distanceM(road.points[k], road.points[k + 1]);
    if (park.holds(alongLine(road.points, whole / 2))) {
      const int a = root(spot(road.points.front())), b = root(spot(road.points.back()));
      length[static_cast<size_t>(a)] += whole;
      if (a != b) part[static_cast<size_t>(b)] = a, length[static_cast<size_t>(a)] += length[static_cast<size_t>(b)];
    }
    for (size_t k = 0; k + 1 < road.points.size(); ++k) {
      const auto [ax, ay] = f.to(road.points[k]);
      const auto [bx, by] = f.to(road.points[k + 1]);
      const double dx = bx - ax, dy = by - ay, l = std::hypot(dx, dy);
      if (l <= 0) continue;
      for (size_t a = 0, b = park.corners.size() - 1; a < park.corners.size(); b = a++) {
        const auto [px, py] = f.to(park.corners[b]);
        const auto [qx, qy] = f.to(park.corners[a]);
        const double ex = qx - px, ey = qy - py, c = dx * ey - dy * ex;
        if (std::fabs(c) < 1e-9) continue;
        const double t = ((px - ax) * ey - (py - ay) * ex) / c, u = ((px - ax) * dy - (py - ay) * dx) / c;
        if (t < 0 || t > 1 || u < 0 || u > 1) continue;
        const double at = done + l * t;
        const LatLon before = alongLine(road.points, std::max(0.0, at - 1.0)), after = alongLine(road.points, at + 1.0);
        const bool from = park.holds(before), to = park.holds(after);
        if (from == to) continue;  // it only touches a corner, or runs along the edge
        ParkGate g;
        g.at = f.back(ax + dx * t, ay + dy * t);
        g.in = to ? road.along : road.back;
        g.out = to ? road.back : road.along;
        g.bearingDeg = to ? bearingDeg(before, after) : bearingDeg(after, before);
        g.within = alongLine(road.points, to ? at + kIn : std::max(0.0, at - kIn));
        // A piece of road can be shorter than that.
        if (distanceM(g.within, g.at) < kIn - 1 && !park.holds(g.within)) g.within = g.at;
        if (inAnother(alongLine(road.points, to ? std::max(0.0, at - 4) : at + 4))) continue;
        put(g, spot(to ? road.points.back() : road.points.front()));
      }
      done += l;
    }
    // The road that comes closest, where none goes in: the map stops at the gate.
    for (const LatLon& p : {road.points.front(), road.points.back()})
      if (const double off = park.offM(p); off < closest.offM) closest = {off, {p, p, 0, true, true, 0, false}};
  }
  for (size_t i = 0; i < out.size(); ++i) out[i].leadsM = length[static_cast<size_t>(root(ends[i]))];
  // Those in the file that no road of ours goes through.
  for (const CarPark& c : round) {
    if (!c.entrance) continue;
    if (c.corners.size() == 2) {
      if (!park.holds(c.corners[1]) && park.offM(c.corners[1]) > 1.5) continue;
      if (std::any_of(out.begin(), out.end(), [&](const ParkGate& g) { return distanceM(g.at, c.corners[0]) < 12; })) continue;
      out.push_back({c.corners[0], c.corners[1], bearingDeg(c.corners[0], c.corners[1]), c.in, c.out, c.leadsM, true});
      continue;
    }
    if (park.offM(c.corners[0]) > 12) continue;
    if (std::any_of(out.begin(), out.end(), [&](const ParkGate& g) { return distanceM(g.at, c.corners[0]) < 20; })) continue;
    out.push_back({c.corners[0], c.corners[0], 0, true, false, -1, true});
  }
  if (std::none_of(out.begin(), out.end(), [](const ParkGate& g) { return g.in; }) && closest.offM < 30) out.push_back(closest.g);
  return out;
}

std::vector<CarParks::Choice> CarParks::forPlace(const RoutingCore& core, LatLon place, LatLon from, double maxM) const {
  constexpr double kBesideM = 90.0, kLeastM2 = 350.0;
  std::vector<Choice> out;
  const double lat = maxM / kDeg, lon = lat / std::max(0.2, std::cos(place.lat * 3.14159265358979323846 / 180));
  for (CarPark& c : in(place.lat - lat, place.lon - lon, place.lat + lat, place.lon + lon)) {
    if (c.entrance || c.who == CarPark::Private || c.kind == CarPark::Street || (c.corners.size() >= 3 && c.kind == CarPark::Ground && c.groundM2 < kLeastM2)) continue;
    Choice x;
    x.offM = c.offM(place);
    if (x.offM > maxM || c.corners.size() < 3) continue;
    x.own = x.offM <= (c.who == CarPark::Customers ? kBesideM : kBesideM / 2);
    if (c.who == CarPark::Customers && !x.own) continue;  // somebody else's
    x.park = std::move(c);
    out.push_back(std::move(x));
  }
  // The likeliest first: near, and large. A shop's own car park is larger than the staff's round the back.
  const auto worth = [](const Choice& c) { return c.offM - 1.2 * std::min(60.0, std::sqrt(c.park.groundM2)) + (c.own ? 0 : 60); };
  std::sort(out.begin(), out.end(), [&](const Choice& a, const Choice& b) { return worth(a) < worth(b); });
  if (out.size() > 4) out.resize(4);
  for (Choice& c : out) {
    c.ways = gates(core, c.park);
    c.ways.erase(std::remove_if(c.ways.begin(), c.ways.end(), [](const ParkGate& g) { return !g.in; }), c.ways.end());
    double most = 0;
    for (const ParkGate& g : c.ways) most = std::max(most, g.leadsM);
    // Nor is a way to a bay or two of a large one worth showing.
    c.ways.erase(std::remove_if(c.ways.begin(), c.ways.end(), [&](const ParkGate& g) { return g.leadsM >= 0 && g.leadsM < 0.1 * most; }), c.ways.end());
    std::vector<std::pair<double, ParkGate>> timed;
    for (const ParkGate& g : c.ways) {
      double s = 1e9;
      try {
        const auto r = core.routes(from, g.within, RouteOptions{});
        if (!r.empty()) s = r[0].seconds + r[0].endShortM;
      } catch (const RoutingError&) {
      }
      // One that leads to a corner of it is only taken when there is nothing else.
      timed.push_back({s + (g.sure ? 0 : 600) + (g.leadsM >= 0 && g.leadsM < 0.3 * most ? 900 : 0), g});
    }
    std::sort(timed.begin(), timed.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
    c.ways.clear();
    for (const auto& [s, g] : timed)
      if (s < 1e8 && c.ways.size() < 4) c.ways.push_back(g);
  }
  out.erase(std::remove_if(out.begin(), out.end(), [](const Choice& c) { return c.ways.empty(); }), out.end());
  return out;
}

}  // namespace dm
