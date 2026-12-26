#include "dm/walking.hpp"

#include <fcntl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <functional>
#include <limits>
#include <queue>
#include <unordered_map>

namespace dm {
namespace {

constexpr double kMps = 1.33;          // 3 mph
constexpr double kStairsFactor = 2.2;  // steps take about this much longer
constexpr double kPrivateReachM = 300.0;
constexpr double kSnapM = 150.0;
constexpr int kMotorway = 1, kFerry = 4, kOwners = 64;  // as in the routing core
enum Kind { kPath = 0, kStairs = 1, kRough = 2, kStreet = 3, kRoad = 4 };

template <class T>
T get(const uint8_t* p) {
  T v;
  std::memcpy(&v, p, sizeof v);
  return v;
}

// As the file's maker does it: by way of a millionth of a degree.
int32_t unit(double degrees) { return static_cast<int32_t>(std::floor((std::floor(degrees * 1e6 + 0.5) + 5.0) / 10.0)); }
double degrees(int32_t u) { return u / 1e5; }

struct Spot {
  int32_t y, x;
  bool operator==(const Spot&) const = default;
};
struct SpotHash {
  size_t operator()(const Spot& s) const { return static_cast<size_t>((static_cast<uint64_t>(static_cast<uint32_t>(s.y)) << 32 | static_cast<uint32_t>(s.x)) * 0x9E3779B97F4A7C15ULL >> 16); }
};

}  // namespace

struct WalkPaths::Graph {
  struct Edge {
    int32_t a, b;
    int32_t first, count;  // into shape
    int64_t way;           // of the routing core, or 0
    float metres;
    uint8_t kind;
    bool owners;
  };
  std::vector<LatLon> at;
  std::vector<LatLon> shape;
  std::vector<Edge> edges;
  std::vector<std::vector<int32_t>> of;  // edges at each vertex
  std::unordered_map<Spot, int32_t, SpotHash> known;

  int32_t vertex(LatLon p) {
    const auto [it, fresh] = known.try_emplace(Spot{unit(p.lat), unit(p.lon)}, static_cast<int32_t>(at.size()));
    if (fresh) at.push_back(p), of.emplace_back();
    return it->second;
  }
  void add(const std::vector<LatLon>& line, int64_t way, int kind, bool owners) {
    double m = 0;
    for (size_t i = 1; i < line.size(); ++i) m += distanceM(line[i - 1], line[i]);
    const int32_t a = vertex(line.front()), b = vertex(line.back());
    if (a == b && m < 1.0) return;
    const auto n = static_cast<int32_t>(edges.size());
    edges.push_back({a, b, static_cast<int32_t>(shape.size()), static_cast<int32_t>(line.size()), way, static_cast<float>(m), static_cast<uint8_t>(kind), owners});
    shape.insert(shape.end(), line.begin(), line.end());
    of[static_cast<size_t>(a)].push_back(n);
    if (b != a) of[static_cast<size_t>(b)].push_back(n);
  }
};

WalkPaths::~WalkPaths() {
  if (map_ && map_ != MAP_FAILED) munmap(map_, size_);
  if (fd_ >= 0) close(fd_);
}

std::unique_ptr<WalkPaths> WalkPaths::open(const std::string& path) {
  auto w = std::unique_ptr<WalkPaths>(new WalkPaths());
  w->fd_ = ::open(path.c_str(), O_RDONLY | O_CLOEXEC);
  struct stat st {};
  if (w->fd_ < 0 || fstat(w->fd_, &st) != 0 || st.st_size < 32) return nullptr;
  w->size_ = static_cast<size_t>(st.st_size);
  w->map_ = mmap(nullptr, w->size_, PROT_READ, MAP_SHARED, w->fd_, 0);
  if (w->map_ == MAP_FAILED) return nullptr;
  const auto* b = static_cast<const uint8_t*>(w->map_);
  if (std::memcmp(b, "DMWALK01", 8) != 0) return nullptr;
  w->cells_ = get<int32_t>(b + 12);
  w->notOnFootCount_ = get<int32_t>(b + 16);
  w->cell_ = get<int32_t>(b + 20);
  if (w->cells_ < 0 || w->notOnFootCount_ < 0 || w->cell_ <= 0) return nullptr;
  const uint64_t cells = static_cast<uint64_t>(w->cells_), roads = static_cast<uint64_t>(w->notOnFootCount_), head = 28 + cells * 8 + (cells + 1) * 4 + roads * 8;
  if (head > w->size_) return nullptr;
  w->keys_ = b + 28;
  w->starts_ = w->keys_ + cells * 8;
  w->notOnFoot_ = w->starts_ + (cells + 1) * 4;
  w->blob_ = b + head;
  if (head + static_cast<uint64_t>(static_cast<uint32_t>(get<int32_t>(w->starts_ + cells * 4))) != w->size_) return nullptr;
  madvise(w->map_, w->size_, MADV_RANDOM);
  return w;
}

void WalkPaths::load(Graph& g, const RoutingCore& core, double south, double west, double north, double east) const {
  const auto row = [&](double lat) { return (static_cast<int64_t>(unit(lat)) + 9'000'000) / cell_; };
  const auto col = [&](double lon) { return (static_cast<int64_t>(unit(lon)) + 18'000'000) / cell_; };
  std::vector<LatLon> line;
  for (int64_t y = row(south) - 1; y <= row(north) + 1; ++y) {
    // The cells of a row lie together.
    const int64_t from = y << 32 | (col(west) - 1), to = y << 32 | (col(east) + 1);
    int32_t lo = 0, hi = cells_;
    while (lo < hi) {
      const int32_t mid = lo + (hi - lo) / 2;
      if (get<int64_t>(keys_ + int64_t(mid) * 8) < from) lo = mid + 1;
      else hi = mid;
    }
    for (; lo < cells_; ++lo) {
      const int64_t key = get<int64_t>(keys_ + int64_t(lo) * 8);
      if (key > to) break;
      const uint8_t* p = blob_ + static_cast<uint32_t>(get<int32_t>(starts_ + int64_t(lo) * 4));
      const uint8_t* end = blob_ + static_cast<uint32_t>(get<int32_t>(starts_ + int64_t(lo) * 4 + 4));
      const uint8_t* last = static_cast<const uint8_t*>(map_) + size_;
      if (end > last || p > end) continue;
      auto varint = [&]() {
        uint32_t v = 0;
        for (int shift = 0; p < end && shift < 35; shift += 7) {
          const uint8_t c = *p++;
          v |= static_cast<uint32_t>(c & 127) << shift;
          if ((c & 128) == 0) break;
        }
        return v;
      };
      auto zigzag = [&]() {
        const uint32_t v = varint();
        return static_cast<int32_t>(v >> 1) ^ -static_cast<int32_t>(v & 1);
      };
      int32_t cy = static_cast<int32_t>((key >> 32) * cell_ - 9'000'000), cx = static_cast<int32_t>((key & 0xFFFFFFFF) * cell_ - 18'000'000);
      while (p < end) {
        const uint32_t h = varint();
        const uint32_t n = (h >> 2) + 2;
        if (n > 100000) break;
        line.clear();
        int32_t ay = cy, ax = cx;
        for (uint32_t k = 0; k < n; ++k) {
          ay += zigzag(), ax += zigzag();
          if (k == 0) cy = ay, cx = ax;
          line.push_back({degrees(ay), degrees(ax)});
        }
        g.add(line, 0, static_cast<int>(h & 3), false);
      }
    }
  }
  auto forbidden = [&](int64_t way) {
    int32_t lo = 0, hi = notOnFootCount_;
    while (lo < hi) {
      const int32_t mid = lo + (hi - lo) / 2;
      if (get<int64_t>(notOnFoot_ + int64_t(mid) * 8) < way) lo = mid + 1;
      else hi = mid;
    }
    return lo < notOnFootCount_ && get<int64_t>(notOnFoot_ + int64_t(lo) * 8) == way;
  };
  RoutingCore::SegmentInfo s;
  for (const int32_t piece : core.piecesIn(south, west, north, east)) {
    if (!core.segment(piece, &s) || (s.avoid & (kMotorway | kFerry)) != 0 || forbidden(s.way)) continue;
    // A path may join at any point of it.
    for (size_t i = 1; i < s.points.size(); ++i) g.add({s.points[i - 1], s.points[i]}, s.way, kRoad, (s.avoid & kOwners) != 0);
  }
}

bool WalkPaths::route(const RoutingCore& core, const TagSource* tags, LatLon from, LatLon to, const Options& o, WalkRoute* out) const {
  const double straight = distanceM(from, to);
  if (!(straight <= kFurthestM)) return false;
  Graph g;
  // Room for a way round: a river, a railway.
  const double room = std::max(500.0, straight * 0.5) / 111'000.0, wide = room / std::max(0.3, std::cos(from.lat * 0.017453292519943295));
  load(g, core, std::min(from.lat, to.lat) - room, std::min(from.lon, to.lon) - wide, std::max(from.lat, to.lat) + room, std::max(from.lon, to.lon) + wide);

  auto seconds = [&](const Graph::Edge& e) {
    if (e.kind == kStairs) return o.noStairs ? 1e9 : e.metres / kMps * kStairsFactor + 3.0;
    return e.metres / kMps * (e.kind == kRough ? 1.15 : 1.0);
  };
  auto usable = [&](const Graph::Edge& e) {
    if (e.kind == kStairs && o.noStairs) return false;
    if (!e.owners) return true;
    const LatLon p = g.at[static_cast<size_t>(e.a)];
    return distanceM(p, from) < kPrivateReachM || distanceM(p, to) < kPrivateReachM;
  };
  // The parts of the network that hang together: a path inside a locked garden is no place to start from.
  std::vector<int32_t> part(g.at.size(), -1);
  std::vector<int> size;
  for (size_t v = 0; v < g.at.size(); ++v) {
    if (part[v] >= 0) continue;
    std::vector<int32_t> todo{static_cast<int32_t>(v)};
    part[v] = static_cast<int32_t>(size.size());
    size.push_back(0);
    while (!todo.empty()) {
      const int32_t x = todo.back();
      todo.pop_back();
      ++size.back();
      for (const int32_t k : g.of[static_cast<size_t>(x)]) {
        const auto& e = g.edges[static_cast<size_t>(k)];
        if (!usable(e)) continue;
        for (const int32_t y : {e.a, e.b})
          if (part[static_cast<size_t>(y)] < 0) part[static_cast<size_t>(y)] = part[v], todo.push_back(y);
      }
    }
  }
  struct On { int32_t edge = -1; int k = 0; LatLon place; double off = kSnapM, before = 0; };  // before: metres along the edge
  auto nearest = [&](LatLon p, int wanted, int least = 40) {
    On best;
    const double lat = kSnapM / 110'000.0, lon = lat / std::max(0.3, std::cos(p.lat * 0.017453292519943295));
    for (size_t i = 0; i < g.edges.size(); ++i) {
      const auto& e = g.edges[i];
      const int32_t in = part[static_cast<size_t>(e.a)];
      if (!usable(e) || (wanted >= 0 ? in != wanted : size[static_cast<size_t>(in)] < least) || e.kind == kStairs) continue;
      double gone = 0;
      for (int k = 1; k < e.count; ++k) {
        const LatLon a = g.shape[static_cast<size_t>(e.first + k - 1)], b = g.shape[static_cast<size_t>(e.first + k)];
        const double leg = distanceM(a, b);
        if (std::min(a.lat, b.lat) - lat < p.lat && std::max(a.lat, b.lat) + lat > p.lat && std::min(a.lon, b.lon) - lon < p.lon && std::max(a.lon, b.lon) + lon > p.lon)
          if (const auto q = projectOntoSegment(p, a, b); q.distanceM < best.off) best = {static_cast<int32_t>(i), k, q.point, q.distanceM, gone + q.fraction * leg};
        gone += leg;
      }
    }
    return best;
  };
  On a = nearest(from, -1);
  if (a.edge < 0) a = nearest(from, -1, 2);  // in the country a few lanes may be all there is
  if (a.edge < 0) return false;
  // On the same network, unless there is none of it near.
  const On b = nearest(to, part[static_cast<size_t>(g.edges[static_cast<size_t>(a.edge)].a)]);
  if (b.edge < 0) return false;

  const auto &ea = g.edges[static_cast<size_t>(a.edge)], &eb = g.edges[static_cast<size_t>(b.edge)];
  const double rateA = seconds(ea) / std::max(0.1f, ea.metres), rateB = seconds(eb) / std::max(0.1f, eb.metres);
  std::vector<double> cost(g.at.size(), 1e18);
  std::vector<int32_t> by(g.at.size(), -1);
  using Item = std::pair<double, int32_t>;
  std::priority_queue<Item, std::vector<Item>, std::greater<>> queue;
  auto left = [&](int32_t v) { return distanceM(g.at[static_cast<size_t>(v)], b.place) / kMps; };
  auto put = [&](int32_t v, double c, int32_t edge) {
    if (c >= cost[static_cast<size_t>(v)]) return;
    cost[static_cast<size_t>(v)] = c, by[static_cast<size_t>(v)] = edge;
    queue.push({c + left(v), v});
  };
  put(ea.a, a.before * rateA, -1);
  put(ea.b, (ea.metres - a.before) * rateA, -1);
  double best = 1e18;
  int32_t end = -1;
  if (a.edge == b.edge) best = std::fabs(a.before - b.before) * rateA;
  while (!queue.empty()) {
    const auto [f, v] = queue.top();
    queue.pop();
    if (f >= best) break;
    const double c = cost[static_cast<size_t>(v)];
    if (f > c + left(v) + 1e-6) continue;
    if (v == eb.a && c + b.before * rateB < best) best = c + b.before * rateB, end = v;
    if (v == eb.b && c + (eb.metres - b.before) * rateB < best) best = c + (eb.metres - b.before) * rateB, end = v;
    for (const int32_t k : g.of[static_cast<size_t>(v)]) {
      const auto& e = g.edges[static_cast<size_t>(k)];
      if (!usable(e)) continue;
      put(e.a == v ? e.b : e.a, c + seconds(e), k);
    }
  }
  if (best >= 1e17) return false;

  // The line, and what each bit of it is.
  *out = WalkRoute{};
  struct Bit { int64_t way; int kind; };
  std::vector<Bit> bits;  // between points
  std::vector<int> choices;  // at each point: how many ways meet there
  auto add = [&](LatLon p, const Graph::Edge& e, int meet) {
    if (!out->points.empty()) {
      if (distanceM(out->points.back(), p) < 0.2) {
        choices.back() = std::max(choices.back(), meet);
        return;
      }
      bits.push_back({e.way, e.kind});
    }
    out->points.push_back(p);
    choices.push_back(meet);
  };
  auto shapeOf = [&](const Graph::Edge& e, int k) { return g.shape[static_cast<size_t>(e.first + k)]; };
  auto meeting = [&](int32_t v) { return static_cast<int>(g.of[static_cast<size_t>(v)].size()); };
  add(a.place, ea, 1);
  if (end < 0) {
    if (a.before <= b.before) for (int k = a.k; k < b.k; ++k) add(shapeOf(ea, k), ea, 2);
    else for (int k = a.k - 1; k >= b.k; --k) add(shapeOf(ea, k), ea, 2);
  } else {
    std::vector<int32_t> path;
    int32_t v = end;
    while (by[static_cast<size_t>(v)] >= 0) {
      path.push_back(by[static_cast<size_t>(v)]);
      const auto& e = g.edges[static_cast<size_t>(path.back())];
      v = e.a == v ? e.b : e.a;
    }
    if (v == ea.b && (ea.a != ea.b || ea.metres - a.before < a.before)) for (int k = a.k; k < ea.count; ++k) add(shapeOf(ea, k), ea, k + 1 == ea.count ? meeting(v) : 2);
    else for (int k = a.k - 1; k >= 0; --k) add(shapeOf(ea, k), ea, k == 0 ? meeting(v) : 2);
    for (auto it = path.rbegin(); it != path.rend(); ++it) {
      const auto& e = g.edges[static_cast<size_t>(*it)];
      const bool on = e.a == v;
      v = on ? e.b : e.a;
      for (int k = 1; k < e.count; ++k) add(shapeOf(e, on ? k : e.count - 1 - k), e, k + 1 == e.count ? meeting(v) : 2);
    }
    if (v == eb.a && (eb.a != eb.b || b.before <= eb.metres - b.before)) for (int k = 1; k < b.k; ++k) add(shapeOf(eb, k), eb, 2);
    else for (int k = eb.count - 2; k >= b.k; --k) add(shapeOf(eb, k), eb, 2);
  }
  add(b.place, eb, 1);
  if (out->points.size() < 2) out->points.push_back(b.place), bits.push_back({eb.way, eb.kind}), choices.push_back(1);
  out->startShortM = a.off;
  out->endShortM = b.off;

  // What to do on the way.
  const auto& pts = out->points;
  std::vector<double> along(pts.size(), 0.0);
  for (size_t i = 1; i < pts.size(); ++i) along[i] = along[i - 1] + distanceM(pts[i - 1], pts[i]);
  out->metres = along.back();
  out->seconds = best;
  auto nameOf = [&](const Bit& x) -> std::string {
    if (x.kind == kRoad) {
      const Tags* t = tags ? tags->way(x.way) : nullptr;
      return t && !t->get("name").empty() ? t->get("name") : "the road";
    }
    return x.kind == kStairs ? "the steps" : x.kind == kStreet ? "the pedestrian street" : "the path";
  };
  // The direction over some metres: paths are drawn with many small corners.
  auto bearing = [&](size_t i, bool ahead) {
    size_t k = i;
    if (ahead) while (k + 1 < pts.size() && along[k] - along[i] < 12.0) ++k;
    else while (k > 0 && along[i] - along[k] < 12.0) --k;
    return ahead ? bearingDeg(pts[i], pts[k]) : bearingDeg(pts[k], pts[i]);
  };
  static const char* kWinds[] = {"north", "north-east", "east", "south-east", "south", "south-west", "west", "north-west"};
  out->steps.push_back({0.0, 0.0, std::string("Go ") + kWinds[static_cast<int>(std::lround(bearing(0, true) / 45.0)) % 8] + (nameOf(bits.front()).starts_with("the ") ? "" : " on " + nameOf(bits.front()))});
  for (size_t i = 1; i + 1 < pts.size(); ++i) {
    const Bit &was = bits[i - 1], &now = bits[i];
    if (now.kind == kStairs) out->stairs = true;
    const double turn = std::remainder(bearing(i, true) - bearing(i, false), 360.0);
    const std::string name = nameOf(now);
    std::string text;
    if (now.kind == kStairs && was.kind != kStairs) text = "Take the steps";
    else if (std::fabs(turn) >= 40.0 && choices[i] >= 3) {
      text = std::fabs(turn) > 150.0 ? "Turn back" : turn > 0 ? "Turn right" : "Turn left";
      text += (name == nameOf(was) && was.kind == now.kind ? " along " : " onto ") + name;
    } else if (was.kind != now.kind && (was.kind == kRoad || now.kind == kRoad) && was.kind != kStairs) text = "Go on along " + name;
    if (text.empty()) continue;
    // Two corners a few steps apart, as where a crossing leaves the pavement, are one thing to say: the last.
    if (out->steps.size() > 1 && along[i] - out->steps.back().atM < 12.0) out->steps.pop_back();
    if (out->steps.size() > 1 && out->steps.back().text == text && along[i] - out->steps.back().atM < 25.0) continue;
    out->steps.push_back({along[i], turn, text});
  }
  out->steps.push_back({out->metres, 0.0, out->endShortM > 25.0 ? "It is close by, where the paths on the map end" : "You are there"});
  return true;
}

}  // namespace dm
