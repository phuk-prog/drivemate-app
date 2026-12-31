#include "dm/roadside.hpp"

#include <iterator>
#include <fstream>
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <sstream>
#include <cstdio>
#include <cstring>
#include <type_traits>

#include <fcntl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

namespace dm {
namespace {

constexpr double kCell = 0.01;
constexpr double kNearM = 15.0;      // a camera is pinned to the centre line, so the route passes close by
constexpr double kZoneEndM = 25.0;

int64_t cellKey(int64_t y, int64_t x) { return y * 1000003 + x; }
int64_t cellOf(double v) { return static_cast<int64_t>(std::floor(v / kCell)); }

double angleBetween(double a, double b) { return std::fabs(std::remainder(a - b, 360.0)); }

// "2026-12-26".
bool isDay(const std::string& s) {
  if (s.size() != 10) return false;
  for (size_t i = 0; i < 10; ++i)
    if (i == 4 || i == 7 ? s[i] != '-' : s[i] < '0' || s[i] > '9') return false;
  return true;
}

bool isBlank(const std::string& s) { return s.find_first_not_of(" \r") == std::string::npos; }

}  // namespace

double distanceToPieceM(LatLon p, LatLon a, LatLon b, double* f) {
  const double ky = 111195.0, kx = ky * std::cos(p.lat * 3.14159265358979323846 / 180.0);
  const double ax = (a.lon - p.lon) * kx, ay = (a.lat - p.lat) * ky;
  const double dx = (b.lon - a.lon) * kx, dy = (b.lat - a.lat) * ky;
  const double l2 = dx * dx + dy * dy;
  const double t = l2 > 0 ? std::clamp(-(ax * dx + ay * dy) / l2, 0.0, 1.0) : 0.0;
  if (f) *f = t;
  return std::hypot(ax + dx * t, ay + dy * t);
}

// The squares in order, each with its spots one after another. The same in memory and in the file, which only this phone reads.
struct Roadside::Spots {
  struct Square {
    int64_t key;
    uint32_t first, count;
  };
  struct Head {
    char magic[8];
    uint64_t stamp;
    uint32_t squares, spots, spotBytes, unused;
  };
  static_assert(std::is_trivially_copyable_v<Spot> && sizeof(Head) == 32 && sizeof(Square) == 16);
  static constexpr char kMagic[9] = "DMSPOTS1";

  const Square* squares = nullptr;
  const Spot* spots = nullptr;
  uint32_t squareCount = 0, spotCount = 0;
  std::vector<Square> ownSquares;
  std::vector<Spot> ownSpots;
  void* map = nullptr;
  size_t mapBytes = 0;

  Spots() = default;
  Spots(const Spots&) = delete;
  Spots& operator=(const Spots&) = delete;
  ~Spots() {
    if (map) munmap(map, mapBytes);
  }
  static std::shared_ptr<const Spots> of(std::vector<Spot> all) {
    auto s = std::make_shared<Spots>();
    const auto key = [](const Spot& p) { return cellKey(cellOf(p.pos.lat), cellOf(p.pos.lon)); };
    std::stable_sort(all.begin(), all.end(), [&](const Spot& a, const Spot& b) { return key(a) < key(b); });
    for (size_t i = 0; i < all.size(); ++i) {
      const int64_t k = key(all[i]);
      if (s->ownSquares.empty() || s->ownSquares.back().key != k) s->ownSquares.push_back({k, static_cast<uint32_t>(i), 0});
      ++s->ownSquares.back().count;
    }
    s->ownSpots = std::move(all);
    s->squares = s->ownSquares.data(), s->squareCount = static_cast<uint32_t>(s->ownSquares.size());
    s->spots = s->ownSpots.data(), s->spotCount = static_cast<uint32_t>(s->ownSpots.size());
    return s;
  }
  // Those in a square.
  std::pair<const Spot*, const Spot*> in(int64_t key) const {
    const Square* end = squares + squareCount;
    const Square* q = std::lower_bound(squares, end, key, [](const Square& a, int64_t k) { return a.key < k; });
    if (q == end || q->key != key || q->first > spotCount || q->count > spotCount - q->first) return {nullptr, nullptr};
    return {spots + q->first, spots + q->first + q->count};
  }
};

size_t Roadside::spotCount() const { return spots_ ? spots_->spotCount : 0; }

bool Roadside::writeSpots(const std::string& path, uint64_t stamp) const {
  if (!spots_ || spots_->spotCount == 0) return false;
  // Beside it first, then in its place in one go: half a file is never found there.
  const std::string part = path + ".part";
  {
    std::ofstream f(part, std::ios::binary | std::ios::trunc);
    Spots::Head h{};
    std::memcpy(h.magic, Spots::kMagic, 8);
    h.stamp = stamp, h.squares = spots_->squareCount, h.spots = spots_->spotCount, h.spotBytes = sizeof(Spot);
    f.write(reinterpret_cast<const char*>(&h), sizeof h);
    f.write(reinterpret_cast<const char*>(spots_->squares), static_cast<std::streamsize>(h.squares * sizeof(Spots::Square)));
    f.write(reinterpret_cast<const char*>(spots_->spots), static_cast<std::streamsize>(h.spots * sizeof(Spot)));
    f.close();
    if (!f) {
      std::remove(part.c_str());
      return false;
    }
  }
  return std::rename(part.c_str(), path.c_str()) == 0;
}

bool Roadside::useSpots(const std::string& path, uint64_t stamp) {
  const int fd = ::open(path.c_str(), O_RDONLY | O_CLOEXEC);
  if (fd < 0) return false;
  struct stat st {};
  auto s = std::make_shared<Spots>();
  if (fstat(fd, &st) == 0 && st.st_size > static_cast<off_t>(sizeof(Spots::Head))) {
    s->mapBytes = static_cast<size_t>(st.st_size);
    s->map = mmap(nullptr, s->mapBytes, PROT_READ, MAP_PRIVATE, fd, 0);
    if (s->map == MAP_FAILED) s->map = nullptr;
  }
  ::close(fd);
  if (!s->map) return false;
  Spots::Head h;
  std::memcpy(&h, s->map, sizeof h);
  const size_t squares = size_t{h.squares} * sizeof(Spots::Square), spots = size_t{h.spots} * sizeof(Spot);
  if (std::memcmp(h.magic, Spots::kMagic, 8) != 0 || h.stamp != stamp || h.spotBytes != sizeof(Spot) || sizeof h + squares + spots != s->mapBytes) return false;
  const char* at = static_cast<const char*>(s->map) + sizeof h;
  s->squares = reinterpret_cast<const Spots::Square*>(at), s->squareCount = h.squares;
  s->spots = reinterpret_cast<const Spot*>(at + squares), s->spotCount = h.spots;
  spots_ = std::move(s);
  return true;
}

Roadside Roadside::parse(const std::string& text) {
  Roadside r;
  std::vector<Spot> spots;
  std::istringstream in(text);
  std::string line;
  std::vector<std::vector<std::string>> reviewed;
  while (std::getline(in, line)) {
    if (line.size() < 2 || line[1] != '\t') continue;
    if (line[0] == 'L') {
      std::istringstream f(line.substr(2));
      std::string way, first, last, forward, backward;
      if (std::getline(f, way, '\t') && std::getline(f, first, '\t') && std::getline(f, last, '\t') &&
          std::getline(f, forward, '\t') && std::getline(f, backward, '\t'))
        r.lanes_[std::strtoll(way.c_str(), nullptr, 10)] = {std::strtoll(first.c_str(), nullptr, 10),
                                                             std::strtoll(last.c_str(), nullptr, 10),
                                                             forward == "-" ? "" : forward, backward == "-" ? "" : backward};
      continue;
    }
    if (line[0] == 'A') {
      // A  way  first_node  last_node  side  was  now  source  source_date  reviewer  reviewed_on
      if (line.back() == '\r') line.pop_back();
      std::vector<std::string> f;
      std::istringstream fields(line);
      for (std::string v; std::getline(fields, v, '\t');) f.push_back(v);
      if (f.size() == 11 && std::none_of(f.begin(), f.end(), isBlank) && isDay(f[8]) && isDay(f[10])) reviewed.push_back(f);
      continue;
    }
    if (line[0] == 'J' || line[0] == 'T') {
      // J  from  to  lanes  1,2      T  from  to  number  places
      if (line.back() == '\r') line.pop_back();
      std::vector<std::string> f;
      std::istringstream fields(line);
      for (std::string v; std::getline(fields, v, '\t');) f.push_back(v);
      if (f.size() != 5) continue;
      const uint64_t key = pairKey(std::strtoll(f[1].c_str(), nullptr, 10), std::strtoll(f[2].c_str(), nullptr, 10));
      if (line[0] == 'T') {
        r.roadSigns_[key] = {f[3] == "-" ? "" : f[3], f[4] == "-" ? "" : f[4]};
        continue;
      }
      Link l;
      l.count = std::atoi(f[3].c_str());
      std::istringstream each(f[4]);
      for (std::string v; std::getline(each, v, ',');) l.lanes.push_back(std::atoi(v.c_str()));
      r.links_[key] = std::move(l);
      continue;
    }
    if (line[0] == 'O') {
      if (const size_t tab = line.find('\t', 2); tab != std::string::npos) {
        const std::string lanes = line.substr(tab + 1);
        r.oneWay_[std::strtoll(line.c_str() + 2, nullptr, 10)] = lanes == "-" ? "" : lanes;
      }
      continue;
    }
    std::vector<double> v;
    const char* p = line.c_str() + 2;
    for (char* end = nullptr;; p = end) {
      const double x = std::strtod(p, &end);
      if (end == p) break;
      v.push_back(x);
    }
    if (line[0] == 'D' || line[0] == 'N') {
      if (line[0] == 'D' && v.size() >= 2) {
        auto& sign = r.signs_[static_cast<int64_t>(v[0])];
        sign.first = static_cast<int>(v[1]);
        for (size_t k = 2; k < v.size(); ++k) sign.second.push_back(static_cast<int>(v[k]));
      } else if (line[0] == 'N' && v.size() >= 5) {
        r.counts_[static_cast<int64_t>(v[0])] = {static_cast<int64_t>(v[1]), static_cast<int>(v[2]), static_cast<int>(v[3]), v[4]};
      }
    } else if (line[0] == 'C' && v.size() >= 5) {
      const LatLon at{v[0], v[1]};
      r.cells_[cellKey(cellOf(at.lat), cellOf(at.lon))].push_back(static_cast<int>(r.cameras_.size()));
      r.cameras_.push_back({at, v[2], v[3] != 0.0, static_cast<int>(v[4])});
    } else if ((line[0] == 'X' || line[0] == 'R' || line[0] == 'S') && v.size() >= 2) {
      const LatLon at{v[0], v[1]};
      Spot s;
      s.pos = at;
      s.kind = line[0] == 'X' ? Spot::Crossing : line[0] == 'R' ? Spot::RedLight : Spot::School;
      spots.push_back(s);
    } else if (line[0] == 'Y' && v.size() >= 5) {
      if (v[0] < 0 || v[0] >= Spot::kKinds) continue;  // a newer file
      Spot s;
      s.kind = static_cast<Spot::Kind>(static_cast<int>(v[0]));
      s.pos = {v[1], v[2]};
      s.value = static_cast<float>(v[3]);
      s.bearing = static_cast<int16_t>(v[4]);
      spots.push_back(s);
    } else if (line[0] == 'Z' && v.size() >= 5) {
      r.zones_.push_back({{v[0], v[1]}, {v[2], v[3]}, static_cast<int>(v[4])});
    }
  }
  if (!spots.empty()) r.spots_ = Spots::of(std::move(spots));
  // Last, whatever order the files came in: each is weighed against what the map says.
  for (const auto& f : reviewed) {
    const int64_t way = std::strtoll(f[1].c_str(), nullptr, 10), first = std::strtoll(f[2].c_str(), nullptr, 10), last = std::strtoll(f[3].c_str(), nullptr, 10);
    const std::string was = f[5] == "-" ? "" : f[5], now = f[6] == "-" ? "" : f[6];
    if (f[4] == "one") {
      r.reviewed_[way] = {was, now};
    } else if (f[4] == "count") {
      r.counts_[way] = {last, std::atoi(was.c_str()), std::atoi(now.c_str()), 0.0};
    } else if (f[4] == "forward" || f[4] == "backward") {
      const auto it = r.lanes_.find(way);
      Lanes road = it == r.lanes_.end() ? Lanes{first, last, "", ""} : it->second;
      std::string& side = f[4] == "forward" ? road.forward : road.backward;
      if (road.first != first || road.last != last || side != was) continue;  // the map has changed since
      side = now;
      r.lanes_[way] = road;
    }
  }
  return r;
}

Roadside Roadside::read(const std::string& paths) {
  std::string text, path;
  std::istringstream list(paths);
  while (std::getline(list, path, ',')) {
    std::ifstream f(path, std::ios::binary);
    if (!f) throw RoutingError("cannot read " + path);
    text.append(std::istreambuf_iterator<char>(f), {});
    text += '\n';
  }
  return parse(text);
}

const std::string& Roadside::lanesTowards(int64_t way, int64_t node) const {
  static const std::string none;
  const auto it = lanes_.find(way);
  if (it == lanes_.end() || it->second.first == it->second.last) return none;  // a loop has no ends
  if (node == it->second.last) return it->second.forward;
  if (node == it->second.first) return it->second.backward;
  return none;
}

int Roadside::signsPart(int64_t way, int count, int from) const {
  const auto it = signs_.find(way);
  if (it == signs_.end() || it->second.first != count) return 0;
  return std::find(it->second.second.begin(), it->second.second.end(), from) != it->second.second.end() ? 1 : -1;
}

std::vector<double> Roadside::camerasOn(const Route& route, const std::vector<double>& pointAtM) const {
  struct Hit {
    double distance = 1e9, alongM = 0.0;
  };
  std::vector<double> out;
  // The best place for each camera on each pass; a route can pass one twice.
  std::unordered_map<int, Hit> open;
  auto close = [&](int id) {
    out.push_back(open[id].alongM);
    open.erase(id);
  };
  for (size_t i = 0; i + 1 < route.points.size(); ++i) {
    const LatLon a = route.points[i], b = route.points[i + 1];
    const double heading = bearingDeg(a, b);
    for (auto it = open.begin(); it != open.end();) {
      const int id = (it++)->first;
      if (pointAtM[i] > open[id].alongM + 100.0) close(id);
    }
    // One square of slack each way: a camera can be pinned just over an edge.
    const double pad = 0.0003;
    for (int64_t y = cellOf(std::min(a.lat, b.lat) - pad); y <= cellOf(std::max(a.lat, b.lat) + pad); ++y)
      for (int64_t x = cellOf(std::min(a.lon, b.lon) - pad); x <= cellOf(std::max(a.lon, b.lon) + pad); ++x) {
        const auto cell = cells_.find(cellKey(y, x));
        if (cell == cells_.end()) continue;
        for (int id : cell->second) {
          const Camera& c = cameras_[static_cast<size_t>(id)];
          double f;
          const double d = distanceToPieceM(c.pos, a, b, &f);
          if (d > kNearM) continue;
          const double off = angleBetween(heading, c.bearingDeg);
          if (off > 40.0 && (c.oneWay || off < 140.0)) continue;
          Hit& h = open[id];
          if (d < h.distance) h = {d, pointAtM[i] + f * (pointAtM[i + 1] - pointAtM[i])};
        }
      }
  }
  while (!open.empty()) close(open.begin()->first);
  std::sort(out.begin(), out.end());
  // Two cameras on one pole are one warning.
  out.erase(std::unique(out.begin(), out.end(), [](double a, double b) { return b - a < 60.0; }), out.end());
  return out;
}

std::vector<Roadside::Passed> Roadside::spotsOn(const Route& route, const std::vector<double>& pointAtM) const {
  // How near the route must come. Most are on the road itself; a side road's own begin a few metres into it. A camera stands beside it.
  const auto near = [](Spot::Kind k) { return k == Spot::RedLight ? 35.0 : k == Spot::School ? 10.0 : k == Spot::Crossing ? 6.0 : 3.5; };
  // One warning for two tracks, two gates, or a limit that is mapped on several pieces of one road.
  const auto same = [](Spot::Kind k) { return k == Spot::Pedestrian || k == Spot::Narrowing ? 40.0 : k == Spot::Hump ? 1.0 : k == Spot::School || k >= Spot::Steep ? 300.0 : 100.0; };
  std::vector<Passed> all, out;
  if (!spots_ || spots_->spotCount == 0) return out;
  for (size_t i = 0; i + 1 < route.points.size(); ++i) {
    const LatLon a = route.points[i], b = route.points[i + 1];
    const double pad = 0.0006, heading = bearingDeg(a, b);
    for (int64_t y = cellOf(std::min(a.lat, b.lat) - pad); y <= cellOf(std::max(a.lat, b.lat) + pad); ++y)
      for (int64_t x = cellOf(std::min(a.lon, b.lon) - pad); x <= cellOf(std::max(a.lon, b.lon) + pad); ++x) {
        for (auto [at, end] = spots_->in(cellKey(y, x)); at != end; ++at) {
          const Spot& s = *at;
          if (s.kind >= Spot::kKinds) continue;
          if (std::fabs(s.pos.lat - a.lat) > std::fabs(b.lat - a.lat) + pad || std::fabs(s.pos.lon - a.lon) > std::fabs(b.lon - a.lon) + 2 * pad) continue;
          if (s.bearing >= 0 && angleBetween(heading, s.bearing) > 40.0) continue;
          double f;
          const double d = distanceToPieceM(s.pos, a, b, &f);
          if (d <= near(s.kind)) all.push_back({s.kind, pointAtM[i] + f * (pointAtM[i + 1] - pointAtM[i]), s.value, s.pos, d});
        }
      }
  }
  std::sort(all.begin(), all.end(), [](const Passed& p, const Passed& q) { return p.atM < q.atM; });
  struct Last {
    double atM = -1e9, value = 0;
  } last[Spot::kKinds];
  for (const Passed& p : all) {
    Last& l = last[p.kind];
    if (p.atM - l.atM >= same(p.kind) || p.value != l.value) out.push_back(p);
    l = {p.atM, p.value};
  }
  return out;
}

std::vector<std::pair<double, double>> Roadside::zonesOn(const Route& route, const std::vector<double>& pointAtM) const {
  std::vector<std::pair<double, double>> out;
  if (route.points.size() < 2) return out;
  double s = 90, w = 180, n = -90, e = -180;
  for (const LatLon& p : route.points) {
    s = std::min(s, p.lat);
    n = std::max(n, p.lat);
    w = std::min(w, p.lon);
    e = std::max(e, p.lon);
  }
  const double pad = 0.0005;
  for (const Zone& z : zones_) {
    auto inside = [&](LatLon p) { return p.lat > s - pad && p.lat < n + pad && p.lon > w - pad && p.lon < e + pad; };
    if (!inside(z.from) || !inside(z.to)) continue;
    double from = -1, to = -1, bestFrom = kZoneEndM, bestTo = kZoneEndM;
    for (size_t i = 0; i + 1 < route.points.size(); ++i) {
      double f;
      const double len = pointAtM[i + 1] - pointAtM[i];
      const double df = distanceToPieceM(z.from, route.points[i], route.points[i + 1], &f);
      if (df < bestFrom) {
        bestFrom = df;
        from = pointAtM[i] + f * len;
      }
      const double dt = distanceToPieceM(z.to, route.points[i], route.points[i + 1], &f);
      if (dt < bestTo) {
        bestTo = dt;
        to = pointAtM[i] + f * len;
      }
    }
    // Start then end, and straight through: not one end now and the other an hour later.
    if (from >= 0 && to > from + 50.0 && to - from < distanceM(z.from, z.to) * 1.6 + 300.0) out.emplace_back(from, to);
  }
  std::sort(out.begin(), out.end());
  return out;
}

}  // namespace dm
