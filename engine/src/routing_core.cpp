#include "dm/routing_core.hpp"

#include "dm/energy.hpp"
#include "dm/terrain.hpp"

#include <fcntl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <deque>
#include <functional>
#include <limits>
#include <mutex>
#include <numbers>
#include <optional>
#include <queue>
#include <tuple>
#include <unordered_set>

namespace dm {
namespace {

constexpr int kSegmentBytes = 20;
constexpr int kGate = 16;          // a gate: used only when there is no way without one
constexpr int kPrivate = 32;       // private: to leave from or get to a place on it, never to pass through
constexpr int kOwners = 64;        // private proper, as against "access only"
constexpr int64_t kOwnersMs = 3'600'000;
constexpr double kPrivateSlackM = 25.0;
constexpr int kPrivateSettleLimit = 20000;
constexpr double kSnapRadiusM = 350.0;
constexpr double kHeadingSlackM = 40.0;
constexpr int kNearerTries = 6;
constexpr double kCutOffM[] = {1000.0, 5000.0, 25000.0};
constexpr int kOutwardTries = 40;
constexpr double kOutwardStepM = 300.0;
constexpr double kAlternativeStretch = 1.25;
constexpr double kAlternativeShared = 0.7;
constexpr double kAlternativeSlackS = 60.0;  // a short trip's alternative may be a minute slower
constexpr int32_t kClosedMs = 4 * 3'600'000;  // a closed road: only when nothing else gets there
constexpr int kMainRoadPart = 1000;  // a network bigger than this many states is a real road network

// The previous app's distance (haversine, R = 6371000 m). Kept identical so the
// two engines snap and measure alike.
double dist(LatLon a, LatLon b) {
  constexpr double r = std::numbers::pi / 180.0;
  const double lat1 = a.lat * r, lat2 = b.lat * r, dLat = lat2 - lat1, dLon = (b.lon - a.lon) * r;
  const double v = std::sin(dLat / 2) * std::sin(dLat / 2) +
                   std::cos(lat1) * std::cos(lat2) * std::sin(dLon / 2) * std::sin(dLon / 2);
  return 2 * 6371000.0 * std::atan2(std::sqrt(v), std::sqrt(std::max(0.0, 1 - v)));
}

int64_t javaRound(double x) { return static_cast<int64_t>(std::floor(x + 0.5)); }

template <class T>
T load(const uint8_t* p) {
  T v;
  std::memcpy(&v, p, sizeof v);
  return v;
}

}  // namespace

struct RoutingCore::Impl {
  // ---------------------------------------------------------------- the file
  int fd = -1;
  void* map = nullptr;
  size_t size = 0;
  bool packed = false;   // format 4
  int pointBytes = 16, arcBytes = 16;
  int32_t baseLat = 0, baseLon = 0;
  bool mapOrderKnown = false;
  int32_t segmentCount = 0, pointCount = 0, wayCount = 0, upCount = 0, downCount = 0;
  int32_t cellCount = 0, cellEntries = 0, cellSize = 1, copyCount = 0, partCount = 0;
  int64_t states = 0;
  const uint8_t *segments = nullptr, *points = nullptr, *wayIds = nullptr, *copyBase = nullptr, *parts = nullptr,
                *partSizes = nullptr, *upFirst = nullptr, *upArcs = nullptr, *downFirst = nullptr,
                *downArcs = nullptr, *moveFirst = nullptr, *moveArcs = nullptr, *cellKeys = nullptr,
                *cellFirst = nullptr, *cellSegments = nullptr;
  std::unordered_map<int32_t, std::vector<int32_t>> copies;  // base state -> its copy states

  ~Impl() {
    if (map && map != MAP_FAILED) munmap(map, size);
    if (fd >= 0) close(fd);
  }

  int32_t i32(const uint8_t* base, int64_t i) const { return load<int32_t>(base + i * 4); }

  int32_t firstPoint(int32_t seg) const { return load<int32_t>(segments + int64_t(seg) * kSegmentBytes); }
  int32_t length(int32_t seg) const { return firstPoint(seg + 1) - firstPoint(seg); }
  int64_t way(int32_t seg) const {
    return load<int64_t>(wayIds + int64_t(load<int32_t>(segments + int64_t(seg) * kSegmentBytes + 4)) * 8);
  }
  int32_t cost(int32_t seg) const { return load<int32_t>(segments + int64_t(seg) * kSegmentBytes + 8); }
  int32_t realMs(int32_t seg) const { return load<int32_t>(segments + int64_t(seg) * kSegmentBytes + 12); }
  int32_t segFlags(int32_t seg) const { return load<int32_t>(segments + int64_t(seg) * kSegmentBytes + 16); }
  int32_t avoidFlags(int32_t seg) const { return static_cast<int32_t>(static_cast<uint32_t>(segFlags(seg)) >> 8); }
  int32_t base(int32_t state) const {
    return state < segmentCount * 2 ? state : i32(copyBase, state - int64_t(segmentCount) * 2);
  }
  int32_t segmentOf(int32_t state) const { return static_cast<int32_t>(static_cast<uint32_t>(base(state)) >> 1); }
  bool open(int32_t state) const { return ((segFlags(state >> 1) >> (state & 1)) & 1) != 0; }
  bool isPrivate(int32_t state) const { return (avoidFlags(segmentOf(state)) & kPrivate) != 0; }
  bool isOwners(int32_t state) const { return (avoidFlags(segmentOf(state)) & kOwners) != 0; }
  int32_t part(int32_t state) const { return i32(parts, state); }

  int32_t pointLat(int32_t i) const {
    if (pointBytes == 12) return baseLat + static_cast<int32_t>(load<uint64_t>(points + int64_t(i) * 12) & 0xFFFFFF);
    return load<int32_t>(points + int64_t(i) * 16);
  }
  int32_t pointLon(int32_t i) const {
    if (pointBytes == 12)
      return baseLon + static_cast<int32_t>((load<uint64_t>(points + int64_t(i) * 12) >> 24) & 0xFFFFFF);
    return load<int32_t>(points + int64_t(i) * 16 + 4);
  }
  int64_t nodeId(int32_t i) const {
    if (pointBytes == 16) return load<int64_t>(points + int64_t(i) * 16 + 8);
    const uint64_t lo = load<uint64_t>(points + int64_t(i) * 12) >> 48;
    const uint64_t hi = static_cast<uint64_t>(load<uint32_t>(points + int64_t(i) * 12 + 8)) << 16;
    return static_cast<int64_t>(lo | hi);
  }
  LatLon point(int32_t i) const { return {pointLat(i) / 1e6, pointLon(i) / 1e6}; }
  int32_t pointOf(int32_t state, int32_t k) const {
    const int32_t seg = segmentOf(state);
    return firstPoint(seg) + ((base(state) & 1) != 0 ? length(seg) - 1 - k : k);
  }

  // Arcs.
  int32_t arcTo(const uint8_t* a, int64_t i) const { return load<int32_t>(a + i * arcBytes); }
  int32_t arcWeight(const uint8_t* a, int64_t i) const { return load<int32_t>(a + i * arcBytes + 4); }
  int32_t arcMid(const uint8_t* a, int64_t i) const {
    return packed ? (load<int32_t>(a + i * arcBytes + 8) & 0x1FFFFFF) - 1 : load<int32_t>(a + i * arcBytes + 8);
  }
  int32_t arcFlags(const uint8_t* a, int64_t i) const {
    return packed ? static_cast<int32_t>(load<uint32_t>(a + i * arcBytes + 8) >> 25)
                  : load<int32_t>(a + i * arcBytes + 12);
  }
  int32_t moveTo(int64_t i) const { return load<int32_t>(moveArcs + i * 8); }
  int32_t moveMs(int64_t i) const { return load<int32_t>(moveArcs + i * 8 + 4); }

  // ---------------------------------------------------------------- the grid
  int32_t cell(int64_t key) const {
    int32_t lo = 0, hi = cellCount - 1;
    while (lo <= hi) {
      const int32_t mid = static_cast<int32_t>((static_cast<uint32_t>(lo) + static_cast<uint32_t>(hi)) >> 1);
      const int64_t k = load<int64_t>(cellKeys + int64_t(mid) * 8);
      if (k < key) lo = mid + 1;
      else if (k > key) hi = mid - 1;
      else return mid;
    }
    return -1;
  }

  std::vector<double> along(int32_t seg) const {
    const int32_t n = length(seg), first = firstPoint(seg);
    std::vector<double> d(n, 0.0);
    LatLon prev = point(first);
    for (int32_t i = 1; i < n; ++i) {
      const LatLon p = point(first + i);
      d[i] = d[i - 1] + dist(prev, p);
      prev = p;
    }
    return d;
  }

  // ---------------------------------------------------------------- ends
  struct Snap {
    int32_t state = 0, k = 0;  // starts on the piece from point k, or ends on the piece to point k
    double metres = 0.0, done = 0.0;
    LatLon place;  // the nearest place on that road, between its points
    bool atPoint = false;  // place is the point k itself
  };

  std::vector<Snap> snaps(LatLon p, bool origin, int32_t avoid, double radius) const {
    const int64_t y = (javaRound(p.lat * 1e6) + 90'000'000LL) / cellSize;
    const int64_t x = (javaRound(p.lon * 1e6) + 180'000'000LL) / cellSize;
    const int reachY = static_cast<int>(radius / (cellSize * .111)) + 1;
    const int reachX = static_cast<int>(radius / (cellSize * .111 * std::cos(p.lat * std::numbers::pi / 180.0))) + 1;
    std::unordered_set<int32_t> seen;
    std::vector<Snap> out;
    for (int64_t cy = y - reachY; cy <= y + reachY; ++cy)
      for (int64_t cx = x - reachX; cx <= x + reachX; ++cx) {
        const int32_t c = cell(cy << 32 | cx);
        if (c < 0) continue;
        for (int32_t i = i32(cellFirst, c), end = i32(cellFirst, int64_t(c) + 1); i < end; ++i) {
          const int32_t seg = i32(cellSegments, i);
          if (!seen.insert(seg).second || (avoidFlags(seg) & avoid) != 0) continue;
          for (int direction = 0; direction < 2; ++direction) {
            const int32_t state = seg * 2 + direction, n = length(seg);
            if (!open(state)) continue;
            // The nearest place on the road, not its nearest drawn point: a straight road has few of those,
            // and one on another road may be nearer.
            int32_t best = -1;
            double nearest = radius;
            LatLon place;
            const auto d = along(seg);
            const double total = d[n - 1];
            auto from0 = [&](int32_t k) { return direction != 0 ? total - d[n - 1 - k] : d[k]; };
            double done = 0;
            for (int32_t k = 0; k + 1 < n; ++k) {
              const LatLon a = point(pointOf(state, k)), b = point(pointOf(state, k + 1));
              const auto q = projectOntoSegment(p, a, b);
              if (q.distanceM >= nearest) continue;
              const double at = from0(k) + q.fraction * (from0(k + 1) - from0(k));
              // At the very end of a road the car is starting on the next one (and has arrived by the one before).
              if (total > 2.0 && (origin ? total - at : at) < 1.0) continue;
              nearest = q.distanceM;
              best = k;
              place = {a.lat + (b.lat - a.lat) * q.fraction, a.lon + (b.lon - a.lon) * q.fraction};
              done = total <= 0 ? 0 : at / total;
            }
            if (best < 0) continue;
            // At one of its points: from that point, or to it.
            const LatLon before = point(pointOf(state, best)), after = point(pointOf(state, best + 1));
            bool exactly = false;
            if (dist(place, before) < 0.5 && (origin || best > 0)) {
              if (!origin) --best;
              exactly = true;
              place = before;
            } else if (dist(place, after) < 0.5 && (!origin || best + 2 < n)) {
              if (origin) ++best;
              exactly = true;
              place = after;
            }
            out.push_back({state, origin ? best : best + 1, nearest, done, place, exactly});
          }
        }
      }
    std::stable_sort(out.begin(), out.end(), [](const Snap& a, const Snap& b) {
      return a.metres != b.metres ? a.metres < b.metres : a.state < b.state;
    });
    if (out.empty()) throw RoutingError("No road within " + std::to_string(javaRound(radius)) + " m");
    return out;
  }

  std::vector<Snap> within(LatLon p, bool origin, int32_t avoid, double radius) const {
    try {
      return snaps(p, origin, avoid, radius);
    } catch (const RoutingError&) {
      return {};
    }
  }

  bool mainRoad(const Snap& s) const { return i32(partSizes, part(s.state)) > kMainRoadPart; }

  std::vector<Snap> preferPublic(const std::vector<Snap>& all) const {
    for (const Snap& s : all) {
      if (s.metres > all[0].metres + kPrivateSlackM) break;
      if (isPrivate(s.state) || !mainRoad(s)) continue;
      std::vector<Snap> open;
      for (const Snap& o : all)
        if (!isPrivate(o.state)) open.push_back(o);
      return open;
    }
    return all;
  }

  // The roads that go the car's way, the likeliest first: near it, and pointing as it does.
  std::vector<Snap> ahead(const std::vector<Snap>& starts, double heading) const {
    std::vector<std::pair<double, Snap>> ways;
    for (const Snap& s : starts) {
      if (s.metres > starts[0].metres + kHeadingSlackM) break;
      const double turned = bearingDiffDeg(bearingDeg(point(pointOf(s.state, s.k)), point(pointOf(s.state, s.k + 1))), heading);
      if (turned <= 80.0) ways.push_back({s.metres + turned / 5.0, s});
    }
    std::stable_sort(ways.begin(), ways.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
    std::vector<Snap> out;
    for (const auto& w : ways) out.push_back(w.second);
    return out;
  }

  std::vector<Snap> at(const std::vector<Snap>& all, const Snap& chosen) const {
    std::vector<Snap> out, openOnes;
    bool leads = false;
    for (const Snap& s : all)
      if (dist(s.place, chosen.place) < 0.5) {
        out.push_back(s);
        if (!isPrivate(s.state)) {
          openOnes.push_back(s);
          leads |= mainRoad(s);
        }
      }
    return leads ? openOnes : out;
  }

  std::vector<Snap> nextNearest(const std::vector<Snap>& all, const std::vector<Snap>& mainRoads) const {
    double limit = std::numeric_limits<double>::max();
    for (const Snap& s : mainRoads) limit = std::min(limit, s.metres);
    std::vector<Snap> out;
    for (const Snap& s : all) {
      if (s.metres >= limit || static_cast<int>(out.size()) >= kNearerTries) break;
      const bool had = dist(s.place, all[0].place) < 0.5 ||
                       std::any_of(out.begin(), out.end(), [&](const Snap& o) { return dist(o.place, s.place) < 0.5; });
      if (!had) out.push_back(s);
    }
    return out;
  }

  std::vector<Snap> near(LatLon p, bool origin, int32_t avoid) const {
    auto close = within(p, origin, avoid, kSnapRadiusM);
    if (!close.empty()) return close;
    for (double r : kCutOffM) {
      auto wide = within(p, origin, avoid, r);
      if (!wide.empty()) return wide;
    }
    return snaps(p, origin, avoid, kSnapRadiusM);
  }

  // ---------------------------------------------------------------- search
  struct Label {
    int64_t distance;
    int32_t parent, arc;  // reached from; arc index used (-1: a start or end road)
    bool settled = false;
  };
  using QItem = std::pair<int64_t, int32_t>;
  struct Side {
    std::unordered_map<int32_t, Label> labels;
    std::priority_queue<QItem, std::vector<QItem>, std::greater<QItem>> queue;
    int64_t lowestSeed = 0;
    Side() { labels.reserve(4096); }
    bool offer(int32_t state, int64_t distance, int32_t parent, int32_t arc) {
      auto it = labels.find(state);
      if (it != labels.end() && it->second.distance <= distance) return false;
      labels[state] = Label{distance, parent, arc, false};
      queue.push({distance, state});
      return true;
    }
  };
  struct Found {
    Side forward, backward;
    std::unordered_map<int32_t, int64_t> meetings;
    std::unordered_map<int32_t, Snap> starts, ends;
    int64_t best = std::numeric_limits<int64_t>::max();
    int32_t bestState = -1;
    int settled = 0;
    std::unordered_map<int32_t, std::vector<int32_t>> lead, tail;
    std::vector<int32_t> direct;
    bool hasDirect = false;
  };

  int64_t leftOf(const Snap& s) const { return javaRound(cost(segmentOf(s.state)) * (1 - s.done)); }

  Found search(const std::vector<Snap>& starts, const std::vector<Snap>& ends, int32_t avoid, double stretch) const {
    Found f;
    std::vector<Snap> arrivals = ends;
    for (const Snap& s : ends) {
      auto it = copies.find(s.state);
      if (it == copies.end()) continue;
      for (int32_t copy : it->second) {
        arrivals.push_back(s);
        arrivals.back().state = copy;
      }
    }
    for (const Snap& s : arrivals) {
      f.ends[s.state] = s;
      if (!isPrivate(s.state)) f.backward.offer(s.state, -leftOf(s), -1, -1);
    }
    for (const Snap& s : starts) {
      const int64_t left = leftOf(s);
      auto endIt = f.ends.find(s.state);
      f.starts[s.state] = s;
      if (endIt != f.ends.end() && endIt->second.done < s.done) {
        // The destination is behind the start on the same road: drive on and come round to it.
        for (int32_t i = i32(moveFirst, s.state), e = i32(moveFirst, int64_t(s.state) + 1); i < e; ++i) {
          const int32_t next = moveTo(i);
          if ((avoidFlags(segmentOf(next)) & avoid) == 0) f.forward.offer(next, left + moveMs(i), -2 - s.state, -1);
        }
      } else if (!isPrivate(s.state)) {
        f.forward.offer(s.state, left, -1, -1);
      }
    }
    for (const Snap& s : starts)
      if (isPrivate(s.state)) leave(f, s, avoid);
    for (const Snap& s : arrivals)
      if (isPrivate(s.state)) arrive(f, s, avoid);
    for (Side* side : {&f.forward, &f.backward})
      for (const auto& [state, l] : side->labels) side->lowestSeed = std::min(side->lowestSeed, l.distance);

    bool live[2] = {true, true};
    int turn = 0;
    while (live[0] || live[1]) {
      turn ^= 1;
      if (!live[turn]) turn ^= 1;
      const bool forwards = turn == 0;
      Side& side = forwards ? f.forward : f.backward;
      Side& other = forwards ? f.backward : f.forward;
      if (side.queue.empty()) {
        live[turn] = false;
        continue;
      }
      const QItem head = side.queue.top();
      if (f.best != std::numeric_limits<int64_t>::max() &&
          head.first + other.lowestSeed >= static_cast<int64_t>(static_cast<double>(f.best) * stretch)) {
        live[turn] = false;
        continue;
      }
      side.queue.pop();
      const int32_t state = head.second;
      Label& label = side.labels[state];
      if (label.settled || head.first > label.distance) continue;
      label.settled = true;
      ++f.settled;
      auto backIt = other.labels.find(state);
      if (backIt != other.labels.end()) {
        const int64_t total = label.distance + backIt->second.distance;
        if (total >= 0) {
          auto m = f.meetings.find(state);
          if (m == f.meetings.end() || total < m->second) f.meetings[state] = total;
          if (total < f.best) {
            f.best = total;
            f.bestState = state;
          }
        }
      }
      // Stall: a higher road already reaches this one more cheaply.
      const uint8_t* arcs = forwards ? downArcs : upArcs;
      const uint8_t* first = forwards ? downFirst : upFirst;
      bool stalled = false;
      const int64_t dist0 = label.distance;
      for (int32_t i = i32(first, state), e = i32(first, int64_t(state) + 1); i < e; ++i) {
        if ((arcFlags(arcs, i) & avoid) != 0) continue;
        auto h = side.labels.find(arcTo(arcs, i));
        if (h != side.labels.end() && h->second.distance + arcWeight(arcs, i) < dist0) {
          stalled = true;
          break;
        }
      }
      if (stalled) continue;
      arcs = forwards ? upArcs : downArcs;
      first = forwards ? upFirst : downFirst;
      for (int32_t i = i32(first, state), e = i32(first, int64_t(state) + 1); i < e; ++i) {
        if ((arcFlags(arcs, i) & avoid) != 0) continue;
        side.offer(arcTo(arcs, i), dist0 + arcWeight(arcs, i), state, i);
      }
    }
    return f;
  }

  static std::vector<int32_t> chain(const std::unordered_map<int32_t, int32_t>& from, int32_t first, int32_t last) {
    std::vector<int32_t> out;
    for (int32_t s = last; s != first; s = from.at(s)) out.push_back(s);
    out.push_back(first);
    std::reverse(out.begin(), out.end());
    return out;
  }

  static void direct(Found& f, int64_t total, const std::vector<int32_t>& path) {
    if (total < 0 || total >= f.best) return;
    f.best = total;
    f.bestState = path.back();
    f.direct = path;
    f.hasDirect = true;
  }

  // From a start on a private road: along private roads to the first public ones.
  void leave(Found& f, const Snap& start, int32_t avoid) const {
    std::unordered_map<int32_t, int64_t> distance;
    std::unordered_map<int32_t, int32_t> from;
    std::priority_queue<QItem, std::vector<QItem>, std::greater<QItem>> queue;
    const int64_t left = leftOf(start);
    auto same = f.ends.find(start.state);
    if (same != f.ends.end() && same->second.done >= start.done)
      direct(f, left - javaRound(cost(segmentOf(start.state)) * (1 - same->second.done)), {start.state});
    distance[start.state] = left;
    queue.push({left, start.state});
    for (int settled = 0; !queue.empty() && settled < kPrivateSettleLimit; ++settled) {
      const QItem head = queue.top();
      queue.pop();
      const int32_t state = head.second;
      if (head.first > distance[state]) continue;
      for (int32_t i = i32(moveFirst, state), e = i32(moveFirst, int64_t(state) + 1); i < e; ++i) {
        const int32_t next = moveTo(i);
        if ((avoidFlags(segmentOf(next)) & avoid & ~kPrivate) != 0) continue;
        int64_t d = head.first + moveMs(i);
        if (isOwners(next) && !isOwners(state) && !isOwners(start.state)) d += kOwnersMs;
        if (!isPrivate(next)) {
          if (f.forward.offer(next, d, -1, -1)) f.lead[next] = chain(from, start.state, state);
          continue;
        }
        auto end = f.ends.find(next);
        if (end != f.ends.end()) {
          auto path = chain(from, start.state, state);
          path.push_back(next);
          direct(f, d - javaRound(cost(segmentOf(next)) * (1 - end->second.done)), path);
        }
        auto dn = distance.find(next);
        if (next != start.state && (dn == distance.end() || d < dn->second)) {
          distance[next] = d;
          from[next] = state;
          queue.push({d, next});
        }
      }
    }
  }

  // To an end on a private road: back along private roads to the public ones that lead in.
  void arrive(Found& f, const Snap& end, int32_t avoid) const {
    std::unordered_map<int32_t, int64_t> distance;
    std::unordered_map<int32_t, int32_t> onward;
    std::priority_queue<QItem, std::vector<QItem>, std::greater<QItem>> queue;
    const int64_t past = -leftOf(end);
    distance[end.state] = past;
    queue.push({past, end.state});
    for (int settled = 0; !queue.empty() && settled < kPrivateSettleLimit; ++settled) {
      const QItem head = queue.top();
      queue.pop();
      const int32_t state = head.second;
      if (head.first > distance[state]) continue;
      for (int32_t before : predecessors(state)) {
        if ((avoidFlags(segmentOf(before)) & avoid & ~kPrivate) != 0) continue;
        for (int32_t i = i32(moveFirst, before), e = i32(moveFirst, int64_t(before) + 1); i < e; ++i) {
          if (moveTo(i) != state) continue;
          int64_t d = head.first + moveMs(i);
          if (isOwners(state) && !isOwners(before) && !isOwners(end.state)) d += kOwnersMs;
          if (!isPrivate(before)) {
            if (f.backward.offer(before, d, -1, -1)) {
              std::vector<int32_t> path;
              for (int32_t s = state;;) {
                path.push_back(s);
                auto o = onward.find(s);
                if (o == onward.end()) break;
                s = o->second;
              }
              f.tail[before] = path;
            }
          } else {
            auto dn = distance.find(before);
            if (before != end.state && (dn == distance.end() || d < dn->second)) {
              distance[before] = d;
              onward[before] = state;
              queue.push({d, before});
            }
          }
        }
      }
    }
  }

  std::vector<int32_t> predecessors(int32_t state) const {
    const int32_t first = pointOf(state, 0);
    const int64_t id = nodeId(first);
    const int64_t y = (pointLat(first) + 90'000'000LL) / cellSize, x = (pointLon(first) + 180'000'000LL) / cellSize;
    std::vector<int32_t> out;
    const int32_t c = cell(y << 32 | x);
    if (c < 0) return out;
    std::unordered_set<int32_t> seen;
    for (int32_t i = i32(cellFirst, c), end = i32(cellFirst, int64_t(c) + 1); i < end; ++i) {
      const int32_t seg = i32(cellSegments, i);
      if (!seen.insert(seg).second) continue;
      for (int32_t before = seg * 2; before < seg * 2 + 2; ++before) {
        if (!open(before) || nodeId(pointOf(before, length(seg) - 1)) != id) continue;
        out.push_back(before);
        auto it = copies.find(before);
        if (it != copies.end()) out.insert(out.end(), it->second.begin(), it->second.end());
      }
    }
    return out;
  }

  // ---------------------------------------------------------------- back to roads
  int64_t arcBetween(const uint8_t* arcs, const uint8_t* first, int32_t state, int32_t target, int32_t weight,
                     int32_t flags) const {
    for (int32_t i = i32(first, state), e = i32(first, int64_t(state) + 1); i < e; ++i)
      if (arcTo(arcs, i) == target && arcWeight(arcs, i) == weight && arcFlags(arcs, i) == flags) return i;
    return -1;
  }

  void unpack(int32_t from, int32_t to, int32_t weight, int32_t middle, int32_t flags,
              std::vector<int32_t>& out) const {
    struct A { int32_t from, to, weight, mid, flags; };
    std::vector<A> todo{{from, to, weight, middle, flags}};
    while (!todo.empty()) {
      const A a = todo.back();
      todo.pop_back();
      if (a.mid == -1) {
        out.push_back(a.to);
        continue;
      }
      const int32_t m = a.mid;
      bool found = false;
      A first{}, second{};
      for (int32_t i = i32(downFirst, m), e = i32(downFirst, int64_t(m) + 1); i < e && !found; ++i) {
        if (arcTo(downArcs, i) != a.from) continue;
        const int32_t w = arcWeight(downArcs, i), fl = arcFlags(downArcs, i);
        for (int32_t f2 = 0; f2 < 64; ++f2) {
          if ((fl | f2) != a.flags) continue;
          const int64_t j = arcBetween(upArcs, upFirst, m, a.to, a.weight - w, f2);
          if (j < 0) continue;
          first = {a.from, m, w, arcMid(downArcs, i), fl};
          second = {m, a.to, a.weight - w, arcMid(upArcs, j), f2};
          found = true;
          break;
        }
      }
      if (!found) throw RoutingError("Broken shortcut in routing core");
      todo.push_back(second);
      todo.push_back(first);
    }
  }

  std::vector<int32_t> statesOf(const Found& f, int32_t meet) const {
    if (f.hasDirect && meet == f.bestState) return f.direct;
    std::vector<std::array<int32_t, 3>> up;
    int32_t state = meet;
    const Label* label = &f.forward.labels.at(state);
    while (label->arc >= 0) {
      up.push_back({label->parent, state, label->arc});
      state = label->parent;
      label = &f.forward.labels.at(state);
    }
    std::vector<int32_t> out;
    if (label->parent <= -2) out.push_back(-2 - label->parent);
    if (label->parent == -1) {
      auto l = f.lead.find(state);
      if (l != f.lead.end()) out.insert(out.end(), l->second.begin(), l->second.end());
    }
    out.push_back(state);
    for (auto it = up.rbegin(); it != up.rend(); ++it) {
      const int32_t i = (*it)[2];
      unpack((*it)[0], (*it)[1], arcWeight(upArcs, i), arcMid(upArcs, i), arcFlags(upArcs, i), out);
    }
    state = meet;
    label = &f.backward.labels.at(state);
    while (label->arc >= 0) {
      const int32_t i = label->arc;
      unpack(state, label->parent, arcWeight(downArcs, i), arcMid(downArcs, i), arcFlags(downArcs, i), out);
      state = label->parent;
      label = &f.backward.labels.at(state);
    }
    auto t = f.tail.find(state);
    if (t != f.tail.end()) out.insert(out.end(), t->second.begin(), t->second.end());
    return out;
  }

  void junction(Route& route, int32_t from, int32_t taken, int at) const {
    std::vector<int32_t> out;  // insertion-ordered set
    auto add = [&](int32_t b) {
      if (std::find(out.begin(), out.end(), b) == out.end()) out.push_back(b);
    };
    for (int32_t i = i32(moveFirst, from), e = i32(moveFirst, int64_t(from) + 1); i < e; ++i) {
      const int32_t next = moveTo(i);
      if (segmentOf(next) != segmentOf(from)) add(base(next));
    }
    add(base(taken));
    std::vector<int32_t> accessOnly;
    if (!isPrivate(from)) {
      for (int32_t b : out)
        if (b != base(taken) && isPrivate(b) && !isOwners(b)) accessOnly.push_back(b);
      out.erase(std::remove_if(out.begin(), out.end(), [&](int32_t b) { return b != base(taken) && isPrivate(b); }),
                out.end());
    }
    route.choices[at] = static_cast<int>(out.size());
    std::vector<int32_t> shown = out;
    shown.insert(shown.end(), accessOnly.begin(), accessOnly.end());
    const auto exitOf = [&](int32_t b) {
      const LatLon from0 = point(pointOf(b, 0));
      LatLon to0 = point(pointOf(b, 1));
      double gone = distanceM(from0, to0);
      for (int32_t k = 2; k < length(b >> 1) && gone < 25.0; ++k) {
        const LatLon next = point(pointOf(b, k));
        const double leg = distanceM(to0, next);
        const double f = leg > 0 ? std::min(1.0, (25.0 - gone) / leg) : 1.0;
        gone += leg;
        to0 = {to0.lat + (next.lat - to0.lat) * f, to0.lon + (next.lon - to0.lon) * f};
      }
      return RouteExit{way(b >> 1), bearingDeg(from0, to0), std::find(accessOnly.begin(), accessOnly.end(), b) != accessOnly.end()};
    };
    std::vector<RouteExit> others;
    for (int32_t b : shown)
      if (b != base(taken) && length(b >> 1) > 1) others.push_back(exitOf(b));
    // A state that follows a ban through connecting roads is a copy of the plain one, less the banned move.
    if (base(from) != from)
      for (int32_t i = i32(moveFirst, base(from)), e = i32(moveFirst, int64_t(base(from)) + 1); i < e; ++i) {
        const int32_t b = base(moveTo(i));
        if (segmentOf(b) != segmentOf(from) && b != base(taken) && length(b >> 1) > 1 && !isPrivate(b) && std::find(shown.begin(), shown.end(), b) == shown.end())
          route.barred[at].push_back(exitOf(b));
      }
    route.exits[at] = others;
  }

  Route build(const Found& f, const std::vector<int32_t>& states) const {
    Route route;
    route.settled = f.settled;
    for (size_t i = 0; i < states.size(); ++i) {
      const int32_t state = states[i], seg = segmentOf(state), n = length(seg);
      const Snap* start = i == 0 ? &f.starts.at(state) : nullptr;
      const Snap* end = i == states.size() - 1 ? &f.ends.at(state) : nullptr;
      const int32_t from = start ? start->k : 0;
      const int32_t to = end ? std::max(end->k, start ? from + 1 : 1) : n - 1;
      LatLon prev = start ? start->place : point(pointOf(state, from));
      if (i == 0) {
        route.points.push_back(prev);
        route.nodeIds.push_back(start->atPoint ? nodeId(pointOf(state, from)) : 0);
        route.elapsedS.push_back(0.0);
      } else {
        junction(route, states[i - 1], state, static_cast<int>(route.points.size()) - 1);
      }
      double metres = 0.0;
      const int64_t w = way(seg);
      const auto whole = along(seg);
      const double secondsPerMetre = whole[n - 1] > 0 ? realMs(seg) / 1000.0 / whole[n - 1] : 0.0;
      for (int32_t k = from + 1; k <= to; ++k) {
        const int32_t index = pointOf(state, k);
        const bool last = end && k == to;
        const LatLon p = last ? end->place : point(index);
        metres += dist(prev, p);
        prev = p;
        route.points.push_back(p);
        route.nodeIds.push_back(last && !end->atPoint ? 0 : nodeId(index));
        route.ways.push_back(w);
        route.elapsedS.push_back(route.seconds + secondsPerMetre * metres);
      }
      route.metres += metres;
      route.seconds += secondsPerMetre * metres;
    }
    alsoSeen(route);
    return route;
  }

  // Route::seen. The core has neither as a move, and a road that is shut at times it does not have at all.
  void alsoSeen(Route& route) const {
    for (size_t i = 1; i + 1 < route.points.size(); ++i) {
      const int at = static_cast<int>(i);
      const int64_t node = route.nodeIds[i];
      if (node == 0) continue;
      const LatLon here = route.points[i];
      const double on = bearingDeg(here, route.points[i + 1]), back = bearingDeg(here, route.points[i - 1]);
      std::vector<RouteExit> more;
      auto add = [&](int64_t w, LatLon next) {
        const double way = bearingDeg(here, next);
        if (bearingDiffDeg(way, on) < 1.0 || bearingDiffDeg(way, back) < 1.0) return;  // the route itself
        for (const auto* known : {&route.exits, &route.barred})
          if (const auto it = known->find(at); it != known->end())
            for (const RouteExit& e : it->second)
              if (e.way == w) return;
        more.push_back({w, way, false});
      };
      if (route.choices.count(at)) {
        const Door door = doorAt(node, here);
        for (const Snap& s : door.out) {
          const int64_t w = way(segmentOf(s.state));
          // Where another road comes in as well, this is that road going on across ours: through the middle of a roundabout, no exit of it.
          const bool across = std::any_of(door.in.begin(), door.in.end(), [&](const Snap& x) {
            return way(segmentOf(x.state)) != w && bearingDiffDeg(bearingDeg(here, point(pointOf(x.state, x.k - 1))), back) > 1.0;
          });
          if (!across) add(w, point(pointOf(s.state, s.k + 1)));
          else if (std::remainder(bearingDeg(here, point(pointOf(s.state, s.k + 1))) - on, 360.0) > 1.0) route.crossed.insert(at);  // to the right of ours: into the island
        }
      }
      if (timed)
        for (const int32_t t : timed->at(node)) {
          const auto& p = timed->pieces()[static_cast<size_t>(t)];
          const size_t n = p.points.size();
          if (n < 2 || (p.avoid & kPrivate) != 0) continue;
          if (p.nodes.front() == node && (p.dirs & 1)) add(p.way, p.points[1]);
          if (p.nodes.back() == node && (p.dirs & 2)) add(p.way, p.points[n - 2]);
        }
      if (!more.empty()) route.seen[at] = std::move(more);
    }
  }

  // ---------------------------------------------------------------- when the nearest road is cut off
  const Snap* joined(const std::vector<Snap>& all, int32_t wantedPart) const {
    const Snap* any = nullptr;
    for (const Snap& s : all)
      if (!isPrivate(s.state) && mainRoad(s)) {
        if (wantedPart < 0 || part(s.state) == wantedPart) return &s;
        if (!any) any = &s;
      }
    return any;
  }

  Found nearestJoined(LatLon from, LatLon to, const std::vector<Snap>& starts, const std::vector<Snap>& ends,
                      int32_t avoid, double stretch) const {
    for (double radius : kCutOffM) {
      const auto wideStarts = within(from, true, avoid & ~kPrivate, radius);
      const auto wideEnds = within(to, false, avoid & ~kPrivate, radius);
      const Snap* a = joined(wideStarts, -1);
      const Snap* b = joined(wideEnds, a ? part(a->state) : -1);
      if (b) a = joined(wideStarts, part(b->state));
      if (b) {
        Found f = search(at(starts, starts[0]), at(wideEnds, *b), avoid, stretch);
        if (f.bestState >= 0) return f;
      }
      if (a) {
        Found f = search(at(wideStarts, *a), at(ends, ends[0]), avoid, stretch);
        if (f.bestState >= 0) return f;
      }
      if (a && b) {
        Found f = search(at(wideStarts, *a), at(wideEnds, *b), avoid, stretch);
        if (f.bestState >= 0) return f;
      }
    }
    Found f = outward(to, true, starts, ends, avoid, stretch);
    return f.bestState >= 0 ? f : outward(from, false, starts, ends, avoid, stretch);
  }

  Found outward(LatLon p, bool toEnd, const std::vector<Snap>& starts, const std::vector<Snap>& ends, int32_t avoid,
                double stretch) const {
    const auto all = within(p, !toEnd, avoid & ~kPrivate, kCutOffM[2]);
    std::vector<LatLon> tried;
    for (const Snap& s : all) {
      if (static_cast<int>(tried.size()) >= kOutwardTries) break;
      if (isPrivate(s.state) || !mainRoad(s)) continue;
      const LatLon here = s.place;
      bool close = false;
      for (const LatLon& t : tried) close |= dist(t, here) < kOutwardStepM;
      if (close) continue;
      tried.push_back(here);
      Found f = toEnd ? search(at(starts, starts[0]), at(all, s), avoid, stretch)
                      : search(at(all, s), at(ends, ends[0]), avoid, stretch);
      if (f.bestState >= 0) return f;
    }
    return Found();
  }

  // ---------------------------------------------------------------- alternatives
  void alternatives(const Found& f, const std::vector<int32_t>& best, int wanted, std::vector<Route>& out,
                    const LiveRoads* live = nullptr) const {
    std::vector<std::pair<int64_t, int32_t>> others;
    for (const auto& [state, total] : f.meetings)
      if (total <= f.best * kAlternativeStretch) others.push_back({total, state});
    std::sort(others.begin(), others.end());
    std::vector<std::unordered_set<int32_t>> taken{std::unordered_set<int32_t>(best.begin(), best.end())};
    std::unordered_set<int32_t> covered(best.begin(), best.end());
    int tried = 0;
    for (const auto& [total, state] : others) {
      if (static_cast<int>(out.size()) >= wanted || tried >= 40) return;
      if (covered.count(state)) continue;
      ++tried;
      const auto states = statesOf(f, state);
      covered.insert(states.begin(), states.end());
      std::unordered_set<int32_t> segs;
      bool loop = false;
      for (int32_t s : states) loop |= !segs.insert(segmentOf(s)).second;
      if (loop) continue;
      bool different = true;
      for (const auto& other : taken) {
        int64_t shared = 0, all = 0;
        for (int32_t s : states) {
          all += cost(segmentOf(s));
          if (other.count(s)) shared += cost(segmentOf(s));
        }
        different &= shared <= all * kAlternativeShared;
      }
      if (!different) continue;
      // The search bounds alternatives by its own cost (which includes turn
      // penalties); the driver sees real minutes, so bound those too.
      Route r = build(f, states);
      if (r.seconds > out.front().seconds * kAlternativeStretch + kAlternativeSlackS) continue;
      if (live && !live->empty() && live->core == this) {
        priceLive(r, states, *live);
        // The way round the trouble may well be this one: not twice.
        if (std::any_of(out.begin(), out.end(), [&](const Route& have) { return have.nodeIds == r.nodeIds; })) continue;
      }
      taken.emplace_back(states.begin(), states.end());
      out.push_back(std::move(r));
    }
  }

  // ---------------------------------------------------------------- live trouble
  // What a road costs more than usual now, on entering it.
  int32_t extraMs(const LiveRoads& live, int32_t state) const {
    return liveMs(live, state) + (live.ruleMs.empty() ? 0 : ruleMs(live, state));
  }
  int32_t liveMs(const LiveRoads& live, int32_t state) const {
    const auto it = live.extraMs.find(base(state));
    return it == live.extraMs.end() ? 0 : it->second;
  }
  int32_t ruleMs(const LiveRoads& live, int32_t state) const {
    const auto it = live.ruleMs.find(base(state));
    return it == live.ruleMs.end() ? 0 : it->second;
  }

  // The usual cost from the end of a state to the destination, from the hierarchy:
  // exact without the delays, so never too much with them. That makes the search
  // below exact and keeps it to roads that could be on the answer.
  struct ToEnd {
    const Impl& m;
    int32_t avoid;
    std::unordered_map<int32_t, int64_t> back, known;
    static constexpr int64_t kNone = std::numeric_limits<int64_t>::max() / 4;

    ToEnd(const Impl& impl, const std::unordered_map<int32_t, int64_t>& goals, int32_t avoidMask) : m(impl), avoid(avoidMask) {
      std::priority_queue<QItem, std::vector<QItem>, std::greater<QItem>> queue;
      for (const auto& [state, cost] : goals) {
        back[state] = cost;
        queue.push({cost, state});
      }
      while (!queue.empty()) {
        const auto [d, state] = queue.top();
        queue.pop();
        if (d > back[state]) continue;
        for (int32_t i = m.i32(m.downFirst, state), e = m.i32(m.downFirst, int64_t(state) + 1); i < e; ++i) {
          if ((m.arcFlags(m.downArcs, i) & avoid) != 0) continue;
          const int32_t next = m.arcTo(m.downArcs, i);
          const int64_t nd = d + m.arcWeight(m.downArcs, i);
          const auto it = back.find(next);
          if (it == back.end() || nd < it->second) {
            back[next] = nd;
            queue.push({nd, next});
          }
        }
      }
    }
    // Every arc here goes up the hierarchy, so this ends; the stack is ours, not the thread's.
    int64_t from(int32_t state) {
      std::vector<int32_t> todo{state};
      while (!todo.empty()) {
        const int32_t s = todo.back();
        if (known.count(s)) {
          todo.pop_back();
          continue;
        }
        bool ready = true;
        const auto b = back.find(s);
        int64_t best = b == back.end() ? kNone : b->second;
        for (int32_t i = m.i32(m.upFirst, s), e = m.i32(m.upFirst, int64_t(s) + 1); i < e; ++i) {
          if ((m.arcFlags(m.upArcs, i) & avoid) != 0) continue;
          const int32_t next = m.arcTo(m.upArcs, i);
          const auto k = known.find(next);
          if (k == known.end()) {
            todo.push_back(next);
            ready = false;
          } else if (k->second < kNone) {
            best = std::min(best, k->second + m.arcWeight(m.upArcs, i));
          }
        }
        if (!ready) continue;
        known[s] = best;
        todo.pop_back();
      }
      return known[state];
    }
  };

  struct LivePath {
    std::vector<int32_t> states;
    int64_t cost = -1;
    int settled = 0;
  };

  // The quickest way from any of `starts` (cost so far) to any of `goals` (cost to
  // take off or add there) with the delays. `plain`: without the hierarchy's help, for the check.
  LivePath liveSearch(const std::unordered_map<int32_t, int64_t>& starts, const std::unordered_map<int32_t, int64_t>& goals,
                      const LiveRoads& live, int32_t avoid, bool plain, int effort) const {
    LivePath out;
    ToEnd toEnd(*this, goals, avoid);
    auto left = [&](int32_t s) { return plain ? int64_t{0} : toEnd.from(s); };
    std::unordered_map<int32_t, Label> labels;
    std::priority_queue<QItem, std::vector<QItem>, std::greater<QItem>> queue;
    for (const auto& [s, d] : starts) {
      const int64_t h = left(s);
      if (h >= ToEnd::kNone) continue;
      labels[s] = {d, -1, -1, false};
      queue.push({d + h, s});
    }
    int64_t best = std::numeric_limits<int64_t>::max();
    int32_t bestState = -1;
    const int limit = plain ? std::numeric_limits<int>::max() : effort;
    while (!queue.empty() && out.settled < limit) {
      const auto [key, state] = queue.top();
      queue.pop();
      // A goal's own cost can be below zero (part of its road is not driven): allow for it when plain.
      if (key - (plain ? 3'600'000 : 0) >= best) break;
      Label& l = labels[state];
      if (l.settled) continue;
      l.settled = true;
      ++out.settled;
      const int64_t d = l.distance;
      const auto g = goals.find(state);
      if (g != goals.end() && d + g->second < best) {
        best = d + g->second;
        bestState = state;
      }
      for (int32_t i = i32(moveFirst, state), e = i32(moveFirst, int64_t(state) + 1); i < e; ++i) {
        const int32_t next = moveTo(i);
        if ((avoidFlags(segmentOf(next)) & avoid) != 0) continue;
        const int64_t nd = d + moveMs(i) + extraMs(live, next);
        const auto it = labels.find(next);
        if (it != labels.end() && it->second.distance <= nd) continue;
        const int64_t h = left(next);
        if (h >= ToEnd::kNone) continue;
        labels[next] = {nd, state, i, false};
        queue.push({nd + h, next});
      }
    }
    if (bestState < 0) return out;
    out.cost = best;
    for (int32_t s = bestState; s >= 0; s = labels[s].parent) out.states.push_back(s);
    std::reverse(out.states.begin(), out.states.end());
    return out;
  }

  // The same trip with the delays, for a search already done. Empty when the usual way is still the quickest.
  LivePath around(const Found& f, const std::vector<int32_t>& usual, const LiveRoads& live, int32_t avoid, bool plain,
                  int effort, int64_t* usualCost) const {
    // Only the public part can change: private roads at either end stay as they are.
    size_t a = 0, b = usual.size();
    while (a < b && isPrivate(usual[a])) ++a;
    while (b > a && isPrivate(usual[b - 1])) --b;
    LivePath none;
    if (b - a < 2) return none;
    int64_t along = 0, gate = 0;
    bool trouble = false;
    for (size_t i = a + 1; i < b; ++i) {
      for (int32_t k = i32(moveFirst, usual[i - 1]), e = i32(moveFirst, int64_t(usual[i - 1]) + 1); k < e; ++k)
        if (moveTo(k) == usual[i]) {
          along += moveMs(k);
          break;
        }
      const int32_t extra = extraMs(live, usual[i]);
      along += extra;
      trouble |= extra > 0;
      gate |= avoidFlags(segmentOf(usual[i])) & kGate;
    }
    if (!trouble && !plain) return none;
    std::unordered_map<int32_t, int64_t> starts, goals;
    if (a == 0) {
      for (const auto& [s, snap] : f.starts)
        if (!isPrivate(s)) starts[s] = leftOf(snap);
    } else {
      starts[usual[a]] = 0;
    }
    if (b == usual.size()) {
      for (const auto& [s, snap] : f.ends)
        if (!isPrivate(s)) goals[s] = -leftOf(snap);
    } else {
      goals[usual[b - 1]] = 0;
    }
    // Starting on the destination's own road: nothing to go round.
    for (const auto& [s, d] : starts)
      if (goals.count(s)) return none;
    const auto firstCost = starts.find(usual[a]), lastCost = goals.find(usual[b - 1]);
    if (firstCost == starts.end() || lastCost == goals.end()) return none;
    along += firstCost->second + lastCost->second;
    if (usualCost) *usualCost = along;
    LivePath p = liveSearch(starts, goals, live, avoid | (gate ? 0 : kGate), plain, effort);
    if (p.cost < 0 || (!plain && p.cost >= along)) return none;
    p.states.insert(p.states.begin(), usual.begin(), usual.begin() + static_cast<std::ptrdiff_t>(a));
    p.states.insert(p.states.end(), usual.begin() + static_cast<std::ptrdiff_t>(b), usual.end());
    return p;
  }

  void priceLive(Route& r, const std::vector<int32_t>& states, const LiveRoads& live) const {
    for (size_t i = 1; i < states.size(); ++i) {
      if (live.closed.count(base(states[i]))) r.closed = true;
      else r.liveDelayS += liveMs(live, states[i]) / 1000.0;
    }
  }

  std::shared_ptr<const LiveRoads> liveRoads(const std::vector<LiveLine>& lines) const {
    auto out = std::make_shared<LiveRoads>();
    out->core = this;
    constexpr double kOffM = 15.0, kStepM = 20.0;
    for (const LiveLine& line : lines) {
      if (line.points.size() < 2 || (!line.closed && line.delayS <= 0)) continue;
      std::unordered_map<int32_t, int> hits, timedHits;
      int samples = 0;
      for (size_t i = 1; i < line.points.size(); ++i) {
        const LatLon a = line.points[i - 1], b = line.points[i];
        const double d = dist(a, b);
        if (d < 0.05) continue;
        const double heading = bearingDeg(a, b);
        const int n = std::max(1, static_cast<int>(std::lround(d / kStepM)));
        for (int k = 0; k < n; ++k) {
          const double f = (k + 0.5) / n;
          const LatLon p{a.lat + (b.lat - a.lat) * f, a.lon + (b.lon - a.lon) * f};
          ++samples;
          const int32_t s = roadUnder(p, heading, kOffM);
          if (s >= 0) ++hits[s];
          if (line.closed && timed)
            for (const int32_t t : timed->near(p, kOffM)) {
              const auto& pts = timed->pieces()[static_cast<size_t>(t)].points;
              for (size_t j = 1; j < pts.size(); ++j) {
                const double turn = bearingDiffDeg(bearingDeg(pts[j - 1], pts[j]), heading);
                if ((turn > 35.0 && turn < 145.0) || projectOntoSegment(p, pts[j - 1], pts[j]).distanceM > kOffM) continue;
                ++timedHits[t];
                break;
              }
            }
        }
      }
      if (line.closed && timed)
        for (const auto& [k, n] : timedHits)
          if (n * kStepM >= std::min(40.0, timed->pieces()[static_cast<size_t>(k)].alongM.back() * 0.5)) out->shutWays.insert(timed->pieces()[static_cast<size_t>(k)].way);
      for (const auto& [s, n] : hits) {
        const auto whole = along(s >> 1);
        const double covered = n * kStepM;
        // Touching the end of a road is not being on it.
        if (covered < std::min(40.0, whole.back() * 0.5)) continue;
        if (line.closed) {
          out->closed.insert(s);
          out->extraMs[s] = kClosedMs;
        } else if (!out->closed.count(s)) {
          // Two reports of one queue are not two queues: the worse one counts.
          const auto ms = static_cast<int32_t>(std::min(3600.0, line.delayS * n / samples) * 1000);
          int32_t& have = out->extraMs[s];
          have = std::max(have, ms);
        }
      }
    }
    return out;
  }

  // The road and direction a car at `p` going `heading` is on, or -1.
  int32_t roadUnder(LatLon p, double heading, double maxM) const {
    const int64_t y = (javaRound(p.lat * 1e6) + 90'000'000LL) / cellSize;
    const int64_t x = (javaRound(p.lon * 1e6) + 180'000'000LL) / cellSize;
    int32_t best = -1;
    double nearest = maxM;
    std::unordered_set<int32_t> seen;
    for (int64_t cy = y - 1; cy <= y + 1; ++cy)
      for (int64_t cx = x - 1; cx <= x + 1; ++cx) {
        const int32_t c = cell(cy << 32 | cx);
        if (c < 0) continue;
        for (int32_t i = i32(cellFirst, c), end = i32(cellFirst, int64_t(c) + 1); i < end; ++i) {
          const int32_t seg = i32(cellSegments, i);
          if (!seen.insert(seg).second) continue;
          const int32_t first = firstPoint(seg), n = length(seg);
          for (int32_t k = 0; k + 1 < n; ++k) {
            const LatLon a = point(first + k), b = point(first + k + 1);
            const auto q = projectOntoSegment(p, a, b);
            if (q.distanceM >= nearest) continue;
            const double way = bearingDeg(a, b);
            for (int direction = 0; direction < 2; ++direction) {
              if (!open(seg * 2 + direction) || bearingDiffDeg(direction ? way + 180.0 : way, heading) > 35.0) continue;
              nearest = q.distanceM;
              best = seg * 2 + direction;
            }
          }
        }
      }
    return best;
  }

  // ---------------------------------------------------------------- roads that are open only at times
  std::shared_ptr<const TimedRoads> timed;
  mutable std::mutex gainMutex;
  mutable std::unordered_map<int, int64_t> gains;  // per group of them: the most it can save, in search ms

  // The core's roads through one of its points: a trip can end at it on `in`, and set off from it on `out`.
  struct Door {
    std::vector<Snap> in, out;
  };
  Door doorAt(int64_t node, LatLon p) const {
    Door door;
    const int64_t y = (javaRound(p.lat * 1e6) + 90'000'000LL) / cellSize, x = (javaRound(p.lon * 1e6) + 180'000'000LL) / cellSize;
    std::unordered_set<int32_t> seen;
    const int32_t c = cell(y << 32 | x);
    if (c < 0) return door;
    for (int32_t i = i32(cellFirst, c), end = i32(cellFirst, int64_t(c) + 1); i < end; ++i) {
      const int32_t seg = i32(cellSegments, i);
      if (!seen.insert(seg).second || (avoidFlags(seg) & kPrivate) != 0) continue;
      const int32_t first = firstPoint(seg), n = length(seg);
      for (int32_t k = 0; k < n; ++k) {
        if (nodeId(first + k) != node) continue;
        const auto d = along(seg);
        const double total = d[static_cast<size_t>(n - 1)];
        for (int back = 0; back < 2; ++back) {
          const int32_t state = seg * 2 + back, at = back ? n - 1 - k : k;
          if (!open(state) || total <= 0) continue;
          const double gone = d[static_cast<size_t>(k)] / total;
          const Snap s{state, at, 0.0, back ? 1 - gone : gone, point(first + k), true};
          if (at > 0) door.in.push_back(s);
          if (at + 1 < n) door.out.push_back(s);
        }
      }
    }
    return door;
  }

  // One step of a trip over them: a piece, or a part of one at either end of the trip, or only a turn.
  struct Hop {
    int32_t piece = -1, turn = -1;
    bool back = false;
    double from = 0, to = 1;  // the part of the piece, the way it is driven
    int64_t enter = 0, leave = 0;  // nodes; 0: none, the trip starts or ends on it
    std::vector<Snap> in, out;     // the core's roads there, those it may come from and go to
    int64_t cost = 0;
    Found fwd, bwd;
    bool reached = false, reaches = false;
  };
  static constexpr int64_t kDoorMs = 4000, kNoWay = std::numeric_limits<int64_t>::max() / 4;

  int64_t wayOf(const Hop& h) const { return h.piece >= 0 ? timed->pieces()[static_cast<size_t>(h.piece)].way : 0; }

  // A piece driven whole, one way; false when it is not driven that way.
  bool wholeHop(int32_t piece, bool back, Hop* h) const {
    const auto& p = timed->pieces()[static_cast<size_t>(piece)];
    if ((p.dirs & (back ? 2 : 1)) == 0) return false;
    h->piece = piece;
    h->back = back;
    h->cost = p.costMs;
    h->enter = (back ? p.cutB : p.cutA) ? 0 : back ? p.nodes.back() : p.nodes.front();
    h->leave = (back ? p.cutA : p.cutB) ? 0 : back ? p.nodes.front() : p.nodes.back();
    if (h->enter)
      for (const Snap& s : doorAt(h->enter, back ? p.points.back() : p.points.front()).in)
        if (timed->allowed(h->enter, way(segmentOf(s.state)), p.way)) h->in.push_back(s);
    if (h->leave)
      for (const Snap& s : doorAt(h->leave, back ? p.points.front() : p.points.back()).out)
        if (timed->allowed(h->leave, p.way, way(segmentOf(s.state)))) h->out.push_back(s);
    return true;
  }

  bool follows(const Hop& a, const Hop& b) const {
    return a.piece >= 0 && b.piece >= 0 && a.piece != b.piece && a.leave != 0 && a.leave == b.enter && timed->allowed(a.leave, wayOf(a), wayOf(b));
  }

  static int64_t across(const Found& a, const Found& b) {
    int64_t best = kNoWay;
    const bool less = a.forward.labels.size() < b.backward.labels.size();
    const auto &few = less ? a.forward.labels : b.backward.labels, &many = less ? b.backward.labels : a.forward.labels;
    for (const auto& [state, l] : few)
      if (const auto it = many.find(state); it != many.end() && l.distance + it->second.distance >= 0) best = std::min(best, l.distance + it->second.distance);
    return best;
  }
  const Found& from(Hop& h, int32_t avoid) const {
    if (!h.reaches) h.fwd = search(h.out, {}, avoid, 1.0), h.reaches = true;
    return h.fwd;
  }
  const Found& into(Hop& h, int32_t avoid) const {
    if (!h.reached) h.bwd = search({}, h.in, avoid, 1.0), h.reached = true;
    return h.bwd;
  }

  // The most that going through this group can save against the way round it, were it all open. Worked out once.
  int64_t gainOf(int g) const {
    {
      std::lock_guard<std::mutex> l(gainMutex);
      if (const auto it = gains.find(g); it != gains.end()) return it->second;
    }
    std::vector<Hop> hops;
    for (const int32_t p : timed->group(g))
      for (const bool back : {false, true}) {
        Hop h;
        if (wholeHop(p, back, &h)) hops.push_back(std::move(h));
      }
    int64_t gain = 0;
    const int32_t avoid = kPrivate | kGate;
    for (size_t i = 0; i < hops.size(); ++i) {
      if (hops[i].in.empty()) continue;
      std::vector<int64_t> d(hops.size(), kNoWay);
      std::priority_queue<std::pair<int64_t, size_t>, std::vector<std::pair<int64_t, size_t>>, std::greater<>> queue;
      queue.push({d[i] = hops[i].cost + 2 * kDoorMs, i});
      while (!queue.empty()) {
        const auto [c, k] = queue.top();
        queue.pop();
        if (c > d[k]) continue;
        if (!hops[k].out.empty() && hops[k].leave != hops[i].enter) {
          // From the one place to the other by the core: `in` ends where it starts.
          std::vector<Snap> a = doorAt(hops[i].enter, hops[i].in.front().place).out, b = doorAt(hops[k].leave, hops[k].out.front().place).in;
          const Found round = a.empty() || b.empty() ? Found() : search(a, b, avoid, 1.0);
          gain = std::max(gain, round.bestState < 0 ? int64_t{3'600'000} : round.best - c);
        }
        for (size_t n = 0; n < hops.size(); ++n)
          if (follows(hops[k], hops[n]) && c + hops[n].cost < d[n]) queue.push({d[n] = c + hops[n].cost, n});
      }
    }
    std::lock_guard<std::mutex> l(gainMutex);
    return gains[g] = gain;
  }

  // The time in which the car could be there, after `soon` and before `late` seconds of plain driving time.
  bool openFor(int hours, const RouteOptions& o, double soon, double late) const {
    return timed->hours(hours).open(o.departUtcS + static_cast<int64_t>(soon * 0.9) - 60, o.departUtcS + static_cast<int64_t>(late * 2.0) + 300);
  }

  // The ways out of a place on the route where it joins or leaves one of them, for the directions.
  void junctionAt(Route& r, int at, int64_t node) const {
    const size_t i = static_cast<size_t>(at);
    if (at <= 0 || i + 1 >= r.points.size()) return;
    const LatLon p = r.points[i];
    const double back = bearingDeg(p, r.points[i - 1]), taken = bearingDeg(p, r.points[i + 1]);
    std::vector<RouteExit> ways;
    auto add = [&](int64_t w, const std::function<LatLon(size_t)>& next, size_t n, bool accessOnly) {
      LatLon to = next(1);
      double gone = distanceM(p, to);
      for (size_t k = 2; k < n && gone < 25.0; ++k) {
        const LatLon q = next(k);
        const double leg = distanceM(to, q), f = leg > 0 ? std::min(1.0, (25.0 - gone) / leg) : 1.0;
        gone += leg;
        to = {to.lat + (q.lat - to.lat) * f, to.lon + (q.lon - to.lon) * f};
      }
      const double first = bearingDeg(p, next(1));
      if ((w == r.ways[i] && bearingDiffDeg(first, taken) < 1.0) || (w == r.ways[i - 1] && bearingDiffDeg(first, back) < 1.0)) return;
      ways.push_back({w, bearingDeg(p, to), accessOnly});
    };
    for (const Snap& s : doorAt(node, p).out) {
      const size_t left = static_cast<size_t>(length(segmentOf(s.state)) - s.k);
      add(way(segmentOf(s.state)), [&](size_t k) { return point(pointOf(s.state, s.k + static_cast<int32_t>(k))); }, left, false);
    }
    for (const int32_t t : timed->at(node)) {
      const auto& t0 = timed->pieces()[static_cast<size_t>(t)];
      const size_t n = t0.points.size();
      if (t0.nodes.front() == node && (t0.dirs & 1)) add(t0.way, [&](size_t k) { return t0.points[k]; }, n, false);
      if (t0.nodes.back() == node && (t0.dirs & 2)) add(t0.way, [&](size_t k) { return t0.points[n - 1 - k]; }, n, false);
    }
    r.exits[at] = ways;
    r.choices[at] = static_cast<int>(ways.size()) + 1;
  }

  Route pieceRoute(const Hop& h) const {
    const auto& p = timed->pieces()[static_cast<size_t>(h.piece)];
    Route r;
    const size_t n = p.points.size();
    const double total = p.alongM.back(), a = h.from * total, b = h.to * total;
    auto at = [&](size_t k) { return h.back ? total - p.alongM[n - 1 - k] : p.alongM[k]; };
    auto place = [&](size_t k) { return p.points[h.back ? n - 1 - k : k]; };
    auto between = [&](double m) {
      size_t k = 1;
      while (k + 1 < n && at(k) < m) ++k;
      const double f = at(k) > at(k - 1) ? std::clamp((m - at(k - 1)) / (at(k) - at(k - 1)), 0.0, 1.0) : 0.0;
      return LatLon{place(k - 1).lat + (place(k).lat - place(k - 1).lat) * f, place(k - 1).lon + (place(k).lon - place(k - 1).lon) * f};
    };
    const double each = total > 0 ? p.realMs / 1000.0 / total : 0.0;
    auto put = [&](LatLon q, int64_t node, double m) {
      if (!r.points.empty()) r.ways.push_back(p.way);
      r.points.push_back(q);
      r.nodeIds.push_back(node);
      r.elapsedS.push_back((m - a) * each);
    };
    for (size_t k = 0; k < n; ++k) {
      const double m = at(k);
      if (m < a - 0.01 || m > b + 0.01) continue;
      if (r.points.empty() && m > a + 0.01) put(between(a), 0, a);
      put(place(k), p.nodes[h.back ? n - 1 - k : k], m);
    }
    if (r.points.empty()) put(between(a), 0, a);
    if (r.elapsedS.back() < (b - a) * each - 1e-6 || r.points.size() < 2) put(between(b), 0, b);
    r.metres = b - a;
    r.seconds = (b - a) * each;
    return r;
  }

  // A trip that goes over them where that is quicker, or that starts or ends on one. Empty: as without them.
  // `usual` is the way without, and `usualCost` what it costs.
  std::optional<Route> timedRoute(LatLon origin, LatLon to, const RouteOptions& o, const Found& f, const Route& usual, int64_t usualCost, int32_t avoid) const {
    const TimedRoads& t = *timed;
    avoid |= kGate;
    const bool haveLive = o.live && o.live->core == this;
    // The pieces to think of, and the time the car would be there.
    std::vector<Hop> hops;
    auto offer = [&](Hop h) { hops.push_back(std::move(h)); };
    auto usable = [&](const TimedRoads::Piece& p) { return (p.avoid & avoid) == 0 && !(haveLive && o.live->shutWays.count(p.way)); };
    // Nearer to the place asked for than any other road?
    struct OnOne { int32_t piece = -1; double at = 0, off = 1e9; };
    auto nearest = [&](LatLon p, double nearerThan) {
      OnOne best;
      best.off = std::min(kSnapRadiusM, nearerThan - 3.0);
      for (const int32_t k : t.near(p, std::max(0.0, best.off))) {
        const auto& x = t.pieces()[static_cast<size_t>(k)];
        if (!usable(x) || x.alongM.back() <= 0) continue;
        for (size_t i = 1; i < x.points.size(); ++i) {
          const auto q = projectOntoSegment(p, x.points[i - 1], x.points[i]);
          if (q.distanceM >= best.off) continue;
          best = {k, (x.alongM[i - 1] + q.fraction * (x.alongM[i] - x.alongM[i - 1])) / x.alongM.back(), q.distanceM};
        }
      }
      return best;
    };
    const OnOne first = nearest(origin, dist(origin, usual.points.front())), last = nearest(to, dist(to, usual.points.back()));
    if (first.piece >= 0 && first.piece == last.piece) return std::nullopt;
    std::unordered_map<int, double> groups;  // and when
    if (first.piece >= 0) groups[t.pieces()[static_cast<size_t>(first.piece)].group] = 0.0;
    if (last.piece >= 0) groups[t.pieces()[static_cast<size_t>(last.piece)].group] = usual.seconds;
    std::unordered_map<int32_t, std::pair<double, double>> by;  // pieces beside the way: how far off, and when
    std::vector<std::pair<int, double>> turnsBy;
    double since = 1e9;
    for (size_t i = 0; i < usual.points.size(); ++i) {
      if (i > 0) since += dist(usual.points[i - 1], usual.points[i]);
      if (since < 300.0 && i + 1 < usual.points.size()) continue;
      since = 0;
      for (const int32_t k : t.near(usual.points[i], 1000.0)) {
        const auto& p = t.pieces()[static_cast<size_t>(k)];
        const double off = std::min(dist(usual.points[i], p.points.front()), dist(usual.points[i], p.points.back()));
        const auto [it, fresh] = by.try_emplace(k, std::pair{off, usual.elapsedS[i]});
        if (!fresh && off < it->second.first) it->second = {off, usual.elapsedS[i]};
      }
    }
    std::unordered_map<int, std::pair<double, double>> beside;
    for (const auto& [k, x] : by) {
      const auto [it, fresh] = beside.try_emplace(t.pieces()[static_cast<size_t>(k)].group, x);
      if (!fresh && x.first < it->second.first) it->second = x;
    }
    for (const auto& [g, x] : beside) {
      if (groups.count(g)) continue;
      // Is any of it open then at all?
      bool some = false;
      for (const int32_t k : t.group(g)) some |= usable(t.pieces()[static_cast<size_t>(k)]) && openFor(t.pieces()[static_cast<size_t>(k)].hours, o, x.second, x.second);
      if (!some) continue;
      const int64_t gain = gainOf(g);
      // It must save what it takes to get to it from the usual way.
      if (gain < 5000 || std::max(0.0, x.first - 300.0) / 31.0 * 1000 > static_cast<double>(gain)) continue;
      groups[g] = x.second;
    }
    for (size_t i = 0; i < t.turns().size(); ++i) {
      const auto& x = t.turns()[i];
      size_t best = 0;
      double off = 400.0;
      // (There are a few dozen in the country.)
      for (size_t k = 0; k < usual.points.size(); ++k)
        if (std::fabs(usual.points[k].lat - x.place.lat) > 0.0037) continue;  // 400 m: nearly all of them, without the sum
        else if (const double d = dist(usual.points[k], x.place); d < off) off = d, best = k;
      if (off >= 400.0 || !openFor(x.hours, o, usual.elapsedS[best], usual.elapsedS[best])) continue;
      Hop h;
      h.turn = static_cast<int32_t>(i);
      h.cost = kDoorMs;
      h.enter = h.leave = x.node;
      const Door door = doorAt(x.node, x.place);
      for (const Snap& s : door.in)
        if (way(segmentOf(s.state)) == x.from) h.in.push_back(s);
      for (const Snap& s : door.out)
        if (way(segmentOf(s.state)) == x.to) h.out.push_back(s);
      if (!h.in.empty() && !h.out.empty()) offer(std::move(h));
    }
    if (groups.empty() && hops.empty()) return std::nullopt;
    for (const auto& [g, when] : groups)
      for (const int32_t k : t.group(g)) {
        const auto& p = t.pieces()[static_cast<size_t>(k)];
        if (!usable(p)) continue;
        const bool ends = (first.piece >= 0 && t.pieces()[static_cast<size_t>(first.piece)].group == g) || (last.piece >= 0 && t.pieces()[static_cast<size_t>(last.piece)].group == g);
        if (!openFor(p.hours, o, when, when) && !(ends && p.endsThere)) continue;
        for (const bool back : {false, true}) {
          Hop h;
          if (!wholeHop(k, back, &h)) continue;
          if (k == first.piece) {
            Hop a = h;
            a.from = back ? 1 - first.at : first.at;
            a.cost = static_cast<int64_t>(static_cast<double>(a.cost) * (1 - a.from));
            a.enter = 0;
            a.in.clear();
            offer(std::move(a));
          }
          if (k == last.piece) {
            Hop b = h;
            b.to = back ? 1 - last.at : last.at;
            b.cost = static_cast<int64_t>(static_cast<double>(b.cost) * b.to);
            b.leave = 0;
            b.out.clear();
            offer(std::move(b));
          }
          offer(std::move(h));
        }
      }
    if (hops.empty() || hops.size() > 300) return std::nullopt;

    std::vector<Snap> a, b;
    for (const auto& [s, snap] : f.starts)
      if (s < segmentCount * 2) a.push_back(snap);
    for (const auto& [s, snap] : f.ends)
      if (s < segmentCount * 2) b.push_back(snap);
    Hop begin, finish;
    begin.out = a;
    finish.in = b;

    std::vector<char> refused(hops.size(), 0);
    for (int attempt = 0; attempt < 12; ++attempt) {
      bool startsOn = false, endsOn = false;
      for (size_t i = 0; i < hops.size(); ++i)
        if (!refused[i]) startsOn |= hops[i].from > 0, endsOn |= hops[i].to < 1;
      std::vector<int64_t> d(hops.size(), kNoWay);
      std::vector<int> before(hops.size(), -1);
      std::vector<char> direct(hops.size(), 0), done(hops.size(), 0);
      for (size_t i = 0; i < hops.size(); ++i) {
        if (refused[i]) continue;
        if (hops[i].from > 0) d[i] = hops[i].cost;  // the trip starts on it
        else if (!startsOn && !hops[i].in.empty())
          if (const int64_t c = across(from(begin, avoid), into(hops[i], avoid)); c < kNoWay) d[i] = c + hops[i].cost + kDoorMs;
      }
      int64_t best = kNoWay;
      int end = -1;
      for (;;) {
        size_t i = hops.size();
        for (size_t k = 0; k < hops.size(); ++k)
          if (!done[k] && d[k] < kNoWay && (i == hops.size() || d[k] < d[i])) i = k;
        if (i == hops.size() || d[i] >= best) break;
        done[i] = 1;
        if (hops[i].to < 1) {
          best = d[i], end = static_cast<int>(i);
          break;
        }
        if (!endsOn && !hops[i].out.empty())
          if (const int64_t c = across(from(hops[i], avoid), into(finish, avoid)); c < kNoWay && d[i] + c + kDoorMs < best) best = d[i] + c + kDoorMs, end = static_cast<int>(i);
        for (size_t k = 0; k < hops.size(); ++k) {
          if (done[k] || refused[k] || hops[k].from > 0) continue;
          if (follows(hops[i], hops[k])) {
            if (const int64_t c = d[i] + hops[k].cost; c < d[k]) d[k] = c, before[k] = static_cast<int>(i), direct[k] = 1;
          } else if (!hops[i].out.empty() && !hops[k].in.empty() && hops[i].leave != hops[k].enter) {
            if (hops[i].piece >= 0 && hops[k].piece >= 0 && hops[i].piece == hops[k].piece) continue;
            if (const int64_t c = across(from(hops[i], avoid), into(hops[k], avoid)); c < kNoWay && d[i] + c + hops[k].cost + 2 * kDoorMs < d[k])
              d[k] = d[i] + c + hops[k].cost + 2 * kDoorMs, before[k] = static_cast<int>(i), direct[k] = 0;
          }
        }
      }
      if (end < 0) return std::nullopt;
      const bool must = startsOn || endsOn;
      if (!must && best >= usualCost - 5000) return std::nullopt;

      std::vector<int> path;
      for (int k = end; k >= 0; k = before[static_cast<size_t>(k)]) path.push_back(k);
      std::reverse(path.begin(), path.end());
      // Which of them the trip may use whatever the time, as it starts or ends there.
      std::vector<char> free(path.size(), 0);
      if (hops[static_cast<size_t>(path.front())].from > 0)
        for (size_t k = 0; k < path.size() && (k == 0 || direct[static_cast<size_t>(path[k])]); ++k) {
          if (!t.pieces()[static_cast<size_t>(hops[static_cast<size_t>(path[k])].piece)].endsThere) break;
          free[k] = 1;
        }
      if (hops[static_cast<size_t>(path.back())].to < 1)
        for (size_t k = path.size(); k-- > 0;) {
          if (!t.pieces()[static_cast<size_t>(hops[static_cast<size_t>(path[k])].piece)].endsThere) break;
          free[k] = 1;
          if (!direct[static_cast<size_t>(path[k])]) break;
        }

      Route r;
      int64_t cost = 0;
      bool bad = false;
      auto leg = [&](const std::vector<Snap>& x, const std::vector<Snap>& y) {
        const Found g = search(x, y, avoid, 1.0);
        if (g.bestState < 0) return false;
        const auto states = statesOf(g, g.bestState);
        Route part = build(g, states);
        if (haveLive) {
          priceLive(part, states, *o.live);
          for (size_t i = 1; i < states.size(); ++i) cost += extraMs(*o.live, states[i]);
        }
        cost += g.best + kDoorMs;
        r = joinRoutes(r, part);
        return !part.closed;
      };
      std::vector<std::pair<int, int64_t>> doors;
      auto door = [&](int64_t node) { doors.push_back({static_cast<int>(r.points.size()) - 1, node}); };
      for (size_t k = 0; k < path.size() && !bad; ++k) {
        Hop& h = hops[static_cast<size_t>(path[k])];
        if (k > 0 ? !direct[static_cast<size_t>(path[k])] : !(h.from > 0)) {
          bad = !leg(k > 0 ? hops[static_cast<size_t>(path[k - 1])].out : a, h.in);
          if (bad) break;
        }
        if (h.enter && r.points.size() > 1) door(h.enter);
        const double soon = r.seconds;
        const int fromPoint = std::max(0, static_cast<int>(r.points.size()) - 1);
        cost += h.cost;
        if (h.piece >= 0) r = joinRoutes(r, pieceRoute(h));
        const int hours = h.piece >= 0 ? t.pieces()[static_cast<size_t>(h.piece)].hours : t.turns()[static_cast<size_t>(h.turn)].hours;
        if (!free[k] && !openFor(hours, o, soon, r.seconds)) {
          refused[static_cast<size_t>(path[k])] = 1;
          bad = true;
          break;
        }
        r.timed.push_back({fromPoint, static_cast<int>(r.points.size()) - 1, hours, free[k] != 0});
        if (h.piece >= 0 && h.leave && k + 1 == path.size()) door(h.leave);
        else if (h.piece >= 0 && h.leave && !direct[static_cast<size_t>(path[k + 1])]) door(h.leave);
        if (k + 1 == path.size() && h.to >= 1) bad = !leg(h.out, b);
      }
      if (bad) {
        if (std::any_of(path.begin(), path.end(), [&](int k) { return refused[static_cast<size_t>(k)] != 0; })) continue;
        return std::nullopt;
      }
      if (r.points.size() < 2 || (must ? cost > usualCost + 900'000 : cost >= usualCost - 5000)) return std::nullopt;
      for (const auto& [at, node] : doors) junctionAt(r, at, node);
      return r;
    }
    return std::nullopt;
  }

  // ---------------------------------------------------------------- the shortest way, and the one that takes the least fuel
  // The time already spent and the hierarchy's exact time still to go keep the search to ways that take no longer than `mostMs`; the
  // straight line to the end (and the climb to it) says how much is still to come at the least, which keeps it short. Of two ways to the
  // same place it goes on with the one that is less, so among ways that only just keep to the time it may miss one.
  std::vector<int32_t> lessOf(const Found& f, const std::vector<int32_t>& usual, const RouteOptions& o, int32_t avoid, int64_t usualMs) const {
    size_t a = 0, b = usual.size();
    while (a < b && isPrivate(usual[a])) ++a;
    while (b > a && isPrivate(usual[b - 1])) --b;
    if (b - a < 2) return {};
    const bool fuel = o.goal == RouteGoal::LeastFuel && o.energy;
    constexpr double kPretty = 0.6;
    const bool scenic = o.goal == RouteGoal::Scenic, hilly = fuel || scenic;
    const EnergyModel model = fuel ? *o.energy : EnergyModel{};
    const LiveRoads* live = o.live && o.live->core == this ? o.live.get() : nullptr;
    const auto high = [&](LatLon p) {
      const double h = hilly && o.terrain ? o.terrain->heightM(p) : 0.0;
      return std::isnan(h) ? 0.0 : h;
    };
    struct Piece {
      double cost = 0, speed = 0, in = 0, out = 0;  // its own cost, how fast, and the way it points at either end
      LatLon end;
      double endUp = 0;
    };
    std::unordered_map<int32_t, Piece> pieces;
    const auto piece = [&](int32_t state) -> const Piece& {
      const int32_t key = base(state);
      const auto it = pieces.find(key);
      if (it != pieces.end()) return it->second;
      Piece p;
      const int32_t n = length(key >> 1);
      LatLon prev = point(pointOf(key, 0));
      double metres = 0, since = 0, climb = 0, turned = 0, last = 0, up = high(prev);
      const double from = up;
      for (int32_t k = 1; k < n; ++k) {
        const LatLon at = point(pointOf(key, k));
        const double d = dist(prev, at);
        metres += d, since += d;
        if (k == 1) p.in = bearingDeg(prev, at);
        if (scenic && d > 1.0) {
          const double way = bearingDeg(prev, at);
          if (metres > d) turned += std::min(60.0, std::fabs(std::remainder(way - last, 360.0)));
          last = way;
        }
        if (k == n - 1) p.out = bearingDeg(prev, at);
        prev = at;
        // The heights are 200 m apart: looked at that often, and at the end.
        if (hilly && (since >= 150 || k == n - 1)) {
          const double h = high(at);
          climb += std::max(0.0, h - up);
          up = h, since = 0;
        }
      }
      p.end = prev;
      p.endUp = up;
      p.speed = metres / std::max(0.1, realMs(key >> 1) / 1000.0);
      p.cost = !fuel ? metres : climb > 0 && up < from + climb ? model.joules(metres * 0.5, p.speed, climb) + model.joules(metres * 0.5, p.speed, up - from - climb)
                                                                 : model.joules(metres, p.speed, up - from);
      if (scenic) {
        // How long a metre of this road feels, from kPretty up. The map has no views: only what a road is like to drive.
        const double mph = p.speed * 2.2369;
        double w = (avoidFlags(key >> 1) & 1) != 0 ? 3.0 : mph > 55 ? 2.0 : mph > 45 ? 1.4 : mph > 24 ? 1.0 : 1.7;
        if (w <= 1.4 && metres > 0) {
          w -= 0.25 * std::min(1.0, turned / metres * 1000.0 / 250.0);  // 250 degrees of bends in a kilometre is a winding road
          w -= 0.15 * std::min(1.0, climb / metres / 0.05);
        }
        p.cost = metres * std::max(kPretty, w);
      }
      return pieces.emplace(key, p).first->second;
    };
    const double least = fuel ? model.leastPerMetre() : scenic ? kPretty : 1.0, lift = fuel ? model.massKg * EnergyModel::kG : 0.0;

    std::unordered_map<int32_t, int64_t> goals;
    std::unordered_map<int32_t, double> goalLess;  // the part of its road that is not driven
    if (b == usual.size()) {
      for (const auto& [s, snap] : f.ends)
        if (!isPrivate(s)) goals[s] = -leftOf(snap), goalLess[s] = piece(s).cost * (1 - snap.done);
    } else {
      goals[usual[b - 1]] = 0, goalLess[usual[b - 1]] = 0;
    }
    if (goals.empty()) return {};
    const LatLon to = piece(usual[b - 1]).end;
    const double toUp = piece(usual[b - 1]).endUp;
    // (The ends of the goals' roads are not all the same place, and part of one is not driven: some slack.)
    double slack = 0;
    for (const auto& [s, less] : goalLess) slack = std::max(slack, less + least * dist(piece(s).end, to) + lift * std::fabs(piece(s).endUp - toUp));
    const auto ahead = [&](const Piece& p) { return least * dist(p.end, to) + lift * (toUp - p.endUp) - slack; };

    ToEnd toEnd(*this, goals, avoid);
    struct At {
      double cost;
      int64_t ms;
      int32_t parent;
      bool settled;
    };
    std::unordered_map<int32_t, At> labels;
    using Item = std::pair<double, int32_t>;
    std::priority_queue<Item, std::vector<Item>, std::greater<Item>> queue;
    const auto offer = [&](int32_t s, double cost, int64_t ms, int32_t parent) {
      const auto it = labels.find(s);
      if (it != labels.end() && (it->second.settled || it->second.cost <= cost)) return;
      const int64_t left = toEnd.from(s);
      if (left >= ToEnd::kNone || ms + left > usualMs) return;
      labels[s] = {cost, ms, parent, false};
      queue.push({cost + ahead(piece(s)), s});
    };
    if (a == 0) {
      for (const auto& [s, snap] : f.starts)
        if (!isPrivate(s)) {
          if (goals.count(s)) return {};  // on the destination's own road
          offer(s, piece(s).cost * (1 - snap.done), leftOf(snap), -1);
        }
    } else {
      offer(usual[a], 0, 0, -1);
    }
    double best = std::numeric_limits<double>::max();
    int32_t bestState = -1;
    const int effort = std::clamp(o.liveEffort, 150'000, 400'000);
    for (int settled = 0; !queue.empty() && settled < effort;) {
      const auto [key, state] = queue.top();
      queue.pop();
      if (key >= best) break;
      At& here = labels[state];
      if (here.settled) continue;
      here.settled = true;
      ++settled;
      const At now = here;
      if (const auto g = goalLess.find(state); g != goalLess.end() && now.cost - g->second < best) best = now.cost - g->second, bestState = state;
      const Piece from = piece(state);
      for (int32_t i = i32(moveFirst, state), e = i32(moveFirst, int64_t(state) + 1); i < e; ++i) {
        const int32_t next = moveTo(i);
        if ((avoidFlags(segmentOf(next)) & avoid) != 0) continue;
        const int32_t extra = live ? extraMs(*live, next) : 0;
        if (extra >= 1'200'000) continue;  // shut, or not for this vehicle
        const Piece& p = piece(next);
        double cost = now.cost + p.cost;
        if (fuel) cost += model.corner(from.speed, p.speed, bearingDiffDeg(from.out, p.in)) + model.idleW * extra / 1000.0;
        offer(next, cost, now.ms + moveMs(i) + extra, state);
      }
      if (settled == effort) return {};  // too much to look at: the quickest will have to do
    }
    if (bestState < 0) return {};
    std::vector<int32_t> out;
    for (int32_t s = bestState; s >= 0; s = labels[s].parent) out.push_back(s);
    std::reverse(out.begin(), out.end());
    out.insert(out.begin(), usual.begin(), usual.begin() + static_cast<std::ptrdiff_t>(a));
    out.insert(out.end(), usual.begin() + static_cast<std::ptrdiff_t>(b), usual.end());
    return out;
  }

  static int32_t avoidMask(const RouteOptions& o) {
    return (o.avoidMotorways ? 1 : 0) | (o.avoidTolls ? 2 : 0) | (o.avoidFerries ? 4 : 0) | (o.avoidUnpaved ? 8 : 0);
  }

  std::vector<Route> routes(LatLon from, LatLon to, const RouteOptions& o) const {
    int32_t avoid = avoidMask(o);
    const auto starts = preferPublic(near(from, true, avoid));
    const auto ends = preferPublic(near(to, false, avoid));
    avoid |= kPrivate;
    const double stretch = o.wanted > 1 ? kAlternativeStretch : 1.0;
    Found f;
    bool have = false;
    const std::vector<Snap> ah = std::isfinite(o.headingDeg) ? ahead(starts, o.headingDeg) : std::vector<Snap>();
    if (!ah.empty()) {
      f = search(at(ah, ah[0]), at(ends, ends[0]), avoid | kGate, stretch);
      if (f.bestState < 0) f = search(at(ah, ah[0]), at(ends, ends[0]), avoid, stretch);
      have = f.bestState >= 0;
    }
    if (!have) f = search(at(starts, starts[0]), at(ends, ends[0]), avoid | kGate, stretch);
    if (f.bestState < 0) f = search(at(starts, starts[0]), at(ends, ends[0]), avoid, stretch);
    if (f.bestState < 0) {
      // The nearest road is cut off (a private yard, a one-way pocket): try nearby ends on one connected network.
      std::vector<std::pair<int32_t, Snap>> endParts, startParts;  // first snap per part, in order
      auto addPart = [](std::vector<std::pair<int32_t, Snap>>& v, int32_t p, const Snap& s) {
        for (auto& e : v)
          if (e.first == p) return;
        v.push_back({p, s});
      };
      for (const Snap& s : ends)
        if (mainRoad(s)) addPart(endParts, part(s.state), s);
      for (const Snap& s : starts)
        if (mainRoad(s)) addPart(startParts, part(s.state), s);
      std::vector<Snap> endMain, startMain;
      for (auto& e : endParts) endMain.push_back(e.second);
      for (auto& e : startParts) startMain.push_back(e.second);
      std::vector<std::pair<Snap, Snap>> single;
      for (const Snap& e : nextNearest(ends, endMain)) single.push_back({starts[0], e});
      for (const Snap& s : nextNearest(starts, startMain)) single.push_back({s, ends[0]});
      int tries = 0;
      for (const Snap& e : endMain)
        if (tries++ < 3) single.push_back({starts[0], e});
      tries = 0;
      for (const Snap& s : startMain)
        if (tries++ < 3) single.push_back({s, ends[0]});
      std::stable_sort(single.begin(), single.end(), [](const auto& a, const auto& b) {
        return 2 * a.first.metres + a.second.metres < 2 * b.first.metres + b.second.metres;
      });
      for (const auto& pr : single) {
        f = search(at(starts, pr.first), at(ends, pr.second), avoid, stretch);
        if (f.bestState >= 0) break;
      }
      const Snap* a = nullptr;
      const Snap* b = nullptr;
      double score = std::numeric_limits<double>::max();
      for (const Snap& s : starts)
        for (auto& e : endParts)
          if (e.first == part(s.state) && 2 * s.metres + e.second.metres < score) {
            score = 2 * s.metres + e.second.metres;
            a = &s;
            b = &e.second;
          }
      if (f.bestState < 0 && a) f = search(at(starts, *a), at(ends, *b), avoid, stretch);
      if (f.bestState < 0) f = nearestJoined(from, to, starts, ends, avoid, stretch);
      if (f.bestState < 0) throw RoutingError("No connected route");
      // Now that it is known where the road there ends: still the way the car is going, if that leads to it.
      if (!ah.empty()) {
        std::vector<Snap> reached;
        for (const auto& [state, e] : f.ends) reached.push_back(e);
        Found on = search(at(ah, ah[0]), reached, avoid, stretch);
        if (on.bestState >= 0) f = std::move(on);
      }
    }
    std::vector<Route> out;
    int64_t bestCost = f.best;
    const auto bestStates = statesOf(f, f.bestState);
    out.push_back(build(f, bestStates));
    if (o.live && !o.live->empty() && o.live->core == this) {
      priceLive(out.back(), bestStates, *o.live);
      for (size_t i = 1; i < bestStates.size(); ++i) bestCost += extraMs(*o.live, bestStates[i]);
      const LivePath quick = around(f, bestStates, *o.live, avoid, false, o.liveEffort, nullptr);
      if (!quick.states.empty()) {
        bestCost = std::min(bestCost, quick.cost);
        Route r = build(f, quick.states);
        r.settled += quick.settled;
        priceLive(r, quick.states, *o.live);
        out.insert(out.begin(), std::move(r));
      }
      if (o.wanted == 1) out.resize(1);
    }
    if (o.wanted > 1) alternatives(f, bestStates, o.wanted, out, o.live.get());
    if (timed && o.departUtcS > 0)
      if (auto r = timedRoute(from, to, o, f, out.front(), bestCost, avoid)) {
        out.insert(out.begin(), std::move(*r));
        if (static_cast<int>(out.size()) > std::max(1, o.wanted)) out.pop_back();
      }
    if (o.goal != RouteGoal::Quickest && !out.front().closed) {
      // No more than two fifths longer than the quickest, and ten minutes: a mile saved is not worth an hour in lanes.
      const std::vector<int32_t> way = lessOf(f, bestStates, o, avoid | kGate, bestCost + bestCost * 2 / 5 + 600'000);
      if (!way.empty()) {
        Route r = build(f, way);
        if (o.live && o.live->core == this) priceLive(r, way, *o.live);
        r.goal = o.goal;
        if (way == bestStates) {
          for (Route& x : out)
            if (x.points.size() == r.points.size() && std::fabs(x.metres - r.metres) < 1.0) x.goal = o.goal;  // the quickest is that one too
        } else {
          out.insert(out.begin(), std::move(r));
          if (static_cast<int>(out.size()) > std::max(1, o.wanted)) out.pop_back();
        }
      }
    }
    for (Route& r : out) {
      r.startShortM = dist(from, r.points.front());
      r.endShortM = dist(to, r.points.back());
    }
    return out;
  }

  // A plain search of every move and every road that is open only at times, by the same rules of when one may be used, to set
  // timedRoute against: seconds of driving, or -1. Only for short trips.
  double plainTimed(const Route& usual, const Found& f, const RouteOptions& o, int32_t avoid) const {
    struct At { int32_t hop; double done; };
    std::vector<Hop> hops;
    std::unordered_map<int32_t, std::vector<At>> on;  // from a state, part way along it, on to a hop
    const LatLon mid = usual.points[usual.points.size() / 2];
    const double reach = std::max(3000.0, usual.metres);
    for (size_t k = 0; k < timed->pieces().size(); ++k)
      for (const bool back : {false, true}) {
        Hop h;
        const auto& p = timed->pieces()[k];
        if (dist(p.points.front(), mid) > reach || (p.avoid & avoid) != 0 || !wholeHop(static_cast<int32_t>(k), back, &h)) continue;
        hops.push_back(std::move(h));
      }
    for (size_t i = 0; i < timed->turns().size(); ++i) {
      const auto& x = timed->turns()[i];
      if (dist(x.place, mid) > reach) continue;
      Hop h;
      h.turn = static_cast<int32_t>(i);
      h.cost = 0;
      const Door door = doorAt(x.node, x.place);
      for (const Snap& s : door.in) if (way(segmentOf(s.state)) == x.from) h.in.push_back(s);
      for (const Snap& s : door.out) if (way(segmentOf(s.state)) == x.to) h.out.push_back(s);
      hops.push_back(std::move(h));
    }
    for (size_t i = 0; i < hops.size(); ++i)
      for (const Snap& s : hops[i].in) on[s.state].push_back({static_cast<int32_t>(i), s.done});
    // Labels are for the end of a state, or (below -1) of a hop.
    std::unordered_map<int32_t, std::pair<int64_t, double>> label;
    std::priority_queue<std::tuple<int64_t, double, int32_t>, std::vector<std::tuple<int64_t, double, int32_t>>, std::greater<>> queue;
    auto put = [&](int32_t s, int64_t c, double sec) {
      const auto it = label.find(s);
      if (it != label.end() && it->second.first <= c) return;
      label[s] = {c, sec};
      queue.push({c, sec, s});
    };
    int64_t best = kNoWay;
    double bestS = -1;
    std::unordered_map<int32_t, Snap> goals;
    for (const auto& [s, snap] : f.ends) goals[s] = snap;
    for (const auto& [s, snap] : f.starts)
      if (!isPrivate(s)) put(s, leftOf(snap), realMs(segmentOf(s)) / 1000.0 * (1 - snap.done));
    std::unordered_map<int32_t, double> startDone;
    for (const auto& [s, snap] : f.starts) startDone[s] = snap.done;
    while (!queue.empty()) {
      const auto [c, sec, s] = queue.top();
      queue.pop();
      if (c - 3'600'000 > best) break;
      if (c > label[s].first) continue;
      if (s < -1) {
        const Hop& h = hops[static_cast<size_t>(-2 - s)];
        for (const Snap& x : h.out) put(x.state, c + leftOf(x) + kDoorMs, sec + realMs(segmentOf(x.state)) / 1000.0 * (1 - x.done));
        for (size_t k = 0; k < hops.size(); ++k)
          if (follows(h, hops[k])) {
            const double all = timed->pieces()[static_cast<size_t>(hops[k].piece)].realMs / 1000.0;
            if (openFor(timed->pieces()[static_cast<size_t>(hops[k].piece)].hours, o, sec, sec + all)) put(-2 - static_cast<int32_t>(k), c + hops[k].cost, sec + all);
          }
        continue;
      }
      const int32_t b = base(s);
      if (const auto g = goals.find(b); g != goals.end())
        if (const int64_t total = c - leftOf(g->second); total < best && total >= 0) best = total, bestS = sec - realMs(segmentOf(s)) / 1000.0 * (1 - g->second.done);
      const auto begun = startDone.find(s);
      if (const auto it = on.find(b); it != on.end())
        for (const At& x : it->second) {
          if (begun != startDone.end() && x.done < begun->second) continue;
          const Hop& h = hops[static_cast<size_t>(x.hop)];
          const double soon = sec - realMs(segmentOf(s)) / 1000.0 * (1 - x.done), all = h.piece >= 0 ? timed->pieces()[static_cast<size_t>(h.piece)].realMs / 1000.0 : 0.0;
          const int hours = h.piece >= 0 ? timed->pieces()[static_cast<size_t>(h.piece)].hours : timed->turns()[static_cast<size_t>(h.turn)].hours;
          if (openFor(hours, o, soon, soon + all)) put(-2 - x.hop, c - javaRound(cost(segmentOf(s)) * (1 - x.done)) + h.cost + kDoorMs, soon + all);
        }
      for (int32_t i = i32(moveFirst, s), e = i32(moveFirst, int64_t(s) + 1); i < e; ++i)
        if (const int32_t next = moveTo(i); (avoidFlags(segmentOf(next)) & avoid) == 0) put(next, c + moveMs(i), sec + realMs(segmentOf(next)) / 1000.0);
    }
    return bestS;
  }

  Check check(LatLon from, LatLon to, const RouteOptions& o) const {
    const int32_t avoid = avoidMask(o) | kPrivate;
    auto starts = snaps(from, true, avoid, kSnapRadiusM);
    auto ends = snaps(to, false, avoid, kSnapRadiusM);
    starts = at(starts, starts[0]);
    ends = at(ends, ends[0]);
    Found f = search(starts, ends, avoid, 1.0);
    Check r;
    if (f.bestState >= 0) {
      const auto st = statesOf(f, f.bestState);
      const Snap& first = f.starts.at(st.front());
      const Snap& last = f.ends.at(st.back());
      r.unpacked = leftOf(first) - leftOf(last);
      for (size_t i = 1; i < st.size(); ++i) {
        bool move = false;
        for (int32_t k = i32(moveFirst, st[i - 1]), e = i32(moveFirst, int64_t(st[i - 1]) + 1); k < e; ++k)
          if (moveTo(k) == st[i]) {
            move = true;
            r.unpacked += moveMs(k);
          }
        if (!move || (avoidFlags(segmentOf(st[i])) & avoid) != 0) ++r.wrong;
      }
      r.hierarchy = f.best;
    }
    // Plain search over every move: label = cost to the end of a state.
    std::unordered_map<int32_t, int64_t> distance;
    std::priority_queue<QItem, std::vector<QItem>, std::greater<QItem>> queue;
    std::unordered_map<int32_t, Snap> goals;
    for (const Snap& s : ends) {
      goals[s.state] = s;
      auto it = copies.find(s.state);
      if (it != copies.end())
        for (int32_t c : it->second) goals[c] = s;
    }
    int64_t plain = -1;
    for (const Snap& s : starts) {
      const int64_t left = leftOf(s);
      auto g = goals.find(s.state);
      if (g != goals.end() && g->second.done >= s.done) {
        const int64_t d = left - javaRound(cost(segmentOf(s.state)) * (1 - g->second.done));
        if (plain < 0 || d < plain) plain = d;
      }
      for (int32_t i = i32(moveFirst, s.state), e = i32(moveFirst, int64_t(s.state) + 1); i < e; ++i) {
        const int32_t next = moveTo(i);
        const int64_t d = left + moveMs(i);
        auto dn = distance.find(next);
        if ((avoidFlags(segmentOf(next)) & avoid) == 0 && (dn == distance.end() || d < dn->second)) {
          distance[next] = d;
          queue.push({d, next});
        }
      }
    }
    while (!queue.empty()) {
      const QItem head = queue.top();
      queue.pop();
      const int32_t state = head.second;
      if (head.first > distance[state]) continue;
      if (plain >= 0 && head.first - 3'600'000 > plain) break;
      auto g = goals.find(state);
      if (g != goals.end()) {
        const int64_t total = head.first - javaRound(cost(segmentOf(state)) * (1 - g->second.done));
        if (plain < 0 || total < plain) plain = total;
      }
      for (int32_t i = i32(moveFirst, state), e = i32(moveFirst, int64_t(state) + 1); i < e; ++i) {
        const int32_t next = moveTo(i);
        const int64_t d = head.first + moveMs(i);
        auto dn = distance.find(next);
        if ((avoidFlags(segmentOf(next)) & avoid) == 0 && (dn == distance.end() || d < dn->second)) {
          distance[next] = d;
          queue.push({d, next});
        }
      }
    }
    r.plain = plain;
    return r;
  }
};

// ---------------------------------------------------------------- opening the file

std::unique_ptr<RoutingCore> RoutingCore::open(const std::string& path) {
  auto impl = std::make_unique<Impl>();
  impl->fd = ::open(path.c_str(), O_RDONLY | O_CLOEXEC);
  if (impl->fd < 0) throw RoutingError("Cannot open routing core: " + path);
  struct stat st {};
  if (fstat(impl->fd, &st) != 0 || st.st_size < 44) throw RoutingError("Routing core is incomplete");
  impl->size = static_cast<size_t>(st.st_size);
  impl->map = mmap(nullptr, impl->size, PROT_READ, MAP_SHARED, impl->fd, 0);
  if (impl->map == MAP_FAILED) throw RoutingError("Cannot map routing core");
  const uint8_t* base = static_cast<const uint8_t*>(impl->map);

  const std::string magic(reinterpret_cast<const char*>(base), 8);
  int format = 0;
  if (magic == "DMCORE04") {
    impl->packed = true;
    impl->arcBytes = impl->pointBytes = 12;
    format = 4;
  } else if (magic == "DMCORE03") {
    format = 3;
  } else {
    throw RoutingError("Unsupported routing core");
  }
  const uint8_t* h = base + 8;
  Impl& m = *impl;
  m.segmentCount = load<int32_t>(h);
  m.pointCount = load<int32_t>(h + 4);
  m.wayCount = load<int32_t>(h + 8);
  m.upCount = load<int32_t>(h + 12);
  m.downCount = load<int32_t>(h + 16);
  m.cellCount = load<int32_t>(h + 20);
  m.cellEntries = load<int32_t>(h + 24);
  m.cellSize = load<int32_t>(h + 28);
  m.copyCount = load<int32_t>(h + 32);
  m.states = int64_t(m.segmentCount) * 2 + m.copyCount;
  if (m.segmentCount <= 0 || m.cellSize <= 0 || m.copyCount < 0) throw RoutingError("Routing core is damaged");

  uint64_t at = 44;
  if (m.packed) {
    if (m.size < 56) throw RoutingError("Routing core is incomplete");
    m.baseLat = load<int32_t>(base + 44);
    m.baseLon = load<int32_t>(base + 48);
    m.mapOrderKnown = (load<int32_t>(base + 52) & 1) != 0;
    at = 56;
  }
  auto take = [&](uint64_t bytes) {
    if (at + bytes > m.size) throw RoutingError("Routing core is incomplete");
    const uint8_t* p = base + at;
    at += bytes;
    return p;
  };
  m.segments = take((uint64_t(m.segmentCount) + 1) * kSegmentBytes);
  m.points = take(uint64_t(m.pointCount) * m.pointBytes);
  m.wayIds = take(uint64_t(m.wayCount) * 8);
  m.copyBase = take(uint64_t(m.copyCount) * 4);
  for (int32_t i = 0; i < m.copyCount; ++i) m.copies[m.i32(m.copyBase, i)].push_back(m.segmentCount * 2 + i);
  m.parts = take(uint64_t(m.states) * 4);
  m.partCount = load<int32_t>(take(4));
  m.partSizes = take(uint64_t(m.partCount) * 4);
  m.upFirst = take((uint64_t(m.states) + 1) * 4);
  m.upArcs = take(uint64_t(m.upCount) * m.arcBytes);
  m.downFirst = take((uint64_t(m.states) + 1) * 4);
  m.downArcs = take(uint64_t(m.downCount) * m.arcBytes);
  m.moveFirst = take((uint64_t(m.states) + 1) * 4);
  m.moveArcs = take(uint64_t(static_cast<uint32_t>(m.i32(m.moveFirst, m.states))) * 8);
  m.cellKeys = take(uint64_t(m.cellCount) * 8);
  m.cellFirst = take((uint64_t(m.cellCount) + 1) * 4);
  m.cellSegments = take(uint64_t(m.cellEntries) * 4);
  if (at != m.size) throw RoutingError("Routing core is incomplete");
  madvise(m.map, m.size, MADV_RANDOM);

  auto core = std::unique_ptr<RoutingCore>(new RoutingCore(std::move(impl)));
  core->format_ = format;
  core->segmentCount_ = core->impl_->segmentCount;
  return core;
}

RoutingCore::RoutingCore(std::unique_ptr<Impl> impl) : impl_(std::move(impl)) {}
RoutingCore::~RoutingCore() = default;

std::vector<Route> RoutingCore::routes(LatLon from, LatLon to, const RouteOptions& options) const {
  return impl_->routes(from, to, options);
}

void RoutingCore::setTimed(std::shared_ptr<const TimedRoads> timed) { impl_->timed = std::move(timed); }
const TimedRoads* RoutingCore::timed() const { return impl_->timed.get(); }

bool RoutingCore::timedOpen(const Route& r, const std::vector<double>& elapsedS, int fromPoint, int64_t nowUtcS, double lateS) const {
  if (r.timed.empty()) return true;
  if (!impl_->timed || elapsedS.size() != r.points.size() || fromPoint < 0 || static_cast<size_t>(fromPoint) >= elapsedS.size()) return false;
  for (const TimedStretch& t : r.timed) {
    if (t.free || t.toPoint <= fromPoint) continue;
    const double soon = std::max(0.0, elapsedS[static_cast<size_t>(std::max(t.fromPoint, fromPoint))] - elapsedS[static_cast<size_t>(fromPoint)]);
    const double late = elapsedS[static_cast<size_t>(t.toPoint)] - elapsedS[static_cast<size_t>(fromPoint)];
    // The car is on it already: it leaves by the quickest way, whatever the time.
    if (t.fromPoint <= fromPoint) continue;
    if (!impl_->timed->hours(t.hours).open(nowUtcS + static_cast<int64_t>(soon * 0.95) - 30, nowUtcS + static_cast<int64_t>(late * 1.15 + lateS) + 120)) return false;
  }
  return true;
}

std::shared_ptr<const LiveRoads> RoutingCore::liveRoads(const std::vector<LiveLine>& lines) const {
  return impl_->liveRoads(lines);
}

uint64_t RoutingCore::stamp() const {
  const Impl& m = *impl_;
  uint64_t h = m.size * 1'099'511'628'211ULL;
  for (const int32_t v : {m.segmentCount, m.pointCount, m.wayCount, m.upCount, m.downCount, m.cellEntries}) h = (h ^ static_cast<uint32_t>(v)) * 1'099'511'628'211ULL;
  // Some of the contents too: two editions could have the same counts.
  for (int64_t i = 0; i < 64; ++i) h = (h ^ static_cast<uint64_t>(load<int64_t>(m.wayIds + m.wayCount * i / 64 * 8))) * 1'099'511'628'211ULL;
  return h;
}

const void* RoutingCore::identity() const { return impl_.get(); }

void RoutingCore::piecesOf(const std::vector<int64_t>& ways, const std::function<void(int32_t, int64_t)>& found) const {
  const Impl& m = *impl_;
  // First which of the map's own way numbers are meant: then the roads can be gone through without looking anything up.
  std::vector<bool> wanted(static_cast<size_t>(m.wayCount));
  bool any = false;
  for (int32_t i = 0; i < m.wayCount; ++i)
    if (std::binary_search(ways.begin(), ways.end(), load<int64_t>(m.wayIds + int64_t(i) * 8))) wanted[static_cast<size_t>(i)] = any = true;
  if (!any) return;
  for (int32_t s = 0; s < m.segmentCount; ++s) {
    const int32_t w = load<int32_t>(m.segments + int64_t(s) * kSegmentBytes + 4);
    if (w >= 0 && w < m.wayCount && wanted[static_cast<size_t>(w)]) found(s, load<int64_t>(m.wayIds + int64_t(w) * 8));
  }
}

std::vector<int32_t> RoutingCore::piecesNear(const std::vector<LatLon>& line) const {
  const Impl& m = *impl_;
  std::unordered_set<int64_t> cells;
  std::vector<int32_t> out;
  auto look = [&](LatLon p) {
    const int64_t y = (javaRound(p.lat * 1e6) + 90'000'000LL) / m.cellSize, x = (javaRound(p.lon * 1e6) + 180'000'000LL) / m.cellSize;
    for (int64_t cy = y - 1; cy <= y + 1; ++cy)
      for (int64_t cx = x - 1; cx <= x + 1; ++cx) {
        const int64_t key = cy << 32 | cx;
        if (!cells.insert(key).second) continue;
        const int32_t c = m.cell(key);
        if (c < 0) continue;
        for (int32_t i = m.i32(m.cellFirst, c), end = m.i32(m.cellFirst, int64_t(c) + 1); i < end; ++i) out.push_back(m.i32(m.cellSegments, i));
      }
  };
  for (size_t i = 0; i + 1 < line.size(); ++i) {
    const double d = distanceM(line[i], line[i + 1]);
    const int n = std::max(1, static_cast<int>(d / 60.0));
    for (int k = 0; k <= n; ++k) {
      const double f = static_cast<double>(k) / n;
      look({line[i].lat + (line[i + 1].lat - line[i].lat) * f, line[i].lon + (line[i + 1].lon - line[i].lon) * f});
    }
  }
  std::sort(out.begin(), out.end());
  out.erase(std::unique(out.begin(), out.end()), out.end());
  return out;
}

std::vector<int32_t> RoutingCore::piecesIn(double south, double west, double north, double east) const {
  const Impl& m = *impl_;
  auto row = [&](double lat) { return (javaRound(lat * 1e6) + 90'000'000LL) / m.cellSize; };
  auto column = [&](double lon) { return (javaRound(lon * 1e6) + 180'000'000LL) / m.cellSize; };
  std::vector<int32_t> out;
  for (int64_t y = row(south) - 1; y <= row(north) + 1; ++y) {
    const int64_t from = y << 32 | (column(west) - 1), to = y << 32 | (column(east) + 1);
    int32_t lo = 0, hi = m.cellCount;
    while (lo < hi) {
      const int32_t mid = lo + (hi - lo) / 2;
      if (load<int64_t>(m.cellKeys + int64_t(mid) * 8) < from) lo = mid + 1;
      else hi = mid;
    }
    for (; lo < m.cellCount && load<int64_t>(m.cellKeys + int64_t(lo) * 8) <= to; ++lo)
      for (int32_t i = m.i32(m.cellFirst, lo), end = m.i32(m.cellFirst, int64_t(lo) + 1); i < end; ++i) out.push_back(m.i32(m.cellSegments, i));
  }
  std::sort(out.begin(), out.end());
  out.erase(std::unique(out.begin(), out.end()), out.end());
  return out;
}

std::pair<LatLon, LatLon> RoutingCore::endsOf(int32_t piece) const {
  const Impl& m = *impl_;
  const int32_t first = m.firstPoint(piece);
  return {m.point(first), m.point(first + m.length(piece) - 1)};
}

std::pair<int32_t, LatLon> RoutingCore::pieceInfo(int32_t piece) const {
  return {impl_->realMs(piece), impl_->point(impl_->firstPoint(piece))};
}

RoutingCore::LiveCheck RoutingCore::checkLive(LatLon from, LatLon to, const RouteOptions& o) const {
  const Impl& m = *impl_;
  const int32_t avoid = Impl::avoidMask(o) | kPrivate;
  const auto starts = m.preferPublic(m.near(from, true, avoid & ~kPrivate));
  const auto ends = m.preferPublic(m.near(to, false, avoid & ~kPrivate));
  const auto f = m.search(m.at(starts, starts[0]), m.at(ends, ends[0]), avoid | kGate, 1.0);
  LiveCheck r;
  if (f.bestState < 0 || !o.live) return r;
  const auto usual = m.statesOf(f, f.bestState);
  const auto quick = m.around(f, usual, *o.live, avoid, false, o.liveEffort, &r.usual);
  const auto plain = m.around(f, usual, *o.live, avoid, true, 0, nullptr);
  r.quick = quick.cost >= 0 ? quick.cost : r.usual;
  r.plain = plain.cost;
  r.settled = quick.settled;
  return r;
}

RoutingCore::TimedCheck RoutingCore::checkTimed(LatLon from, LatLon to, const RouteOptions& o) const {
  const Impl& m = *impl_;
  TimedCheck r;
  if (!m.timed || o.departUtcS <= 0) return r;
  const int32_t avoid = Impl::avoidMask(o) | kPrivate | kGate;
  const auto starts = m.preferPublic(m.near(from, true, avoid & ~kPrivate)), ends = m.preferPublic(m.near(to, false, avoid & ~kPrivate));
  const auto f = m.search(m.at(starts, starts[0]), m.at(ends, ends[0]), avoid, 1.0);
  if (f.bestState < 0) return r;
  const Route usual = m.build(f, m.statesOf(f, f.bestState));
  r.usualS = usual.seconds;
  // As if the trip ended on the usual roads: what is asked here is the way between.
  const auto own = m.timedRoute(usual.points.front(), usual.points.back(), o, f, usual, f.best, avoid);
  r.quickS = own ? own->seconds : usual.seconds;
  r.through = own ? static_cast<int>(own->timed.size()) : 0;
  r.plainS = m.plainTimed(usual, f, o, avoid);
  return r;
}

RoutingCore::Check RoutingCore::check(LatLon from, LatLon to, const RouteOptions& options) const {
  return impl_->check(from, to, options);
}

bool RoutingCore::nearestRoad(LatLon p, double headingDeg, double maxM, NearRoad* out) const {
  const Impl& m = *impl_;
  const int64_t y = (javaRound(p.lat * 1e6) + 90'000'000LL) / m.cellSize;
  const int64_t x = (javaRound(p.lon * 1e6) + 180'000'000LL) / m.cellSize;
  const int reachY = static_cast<int>(maxM / (m.cellSize * .111)) + 1;
  const int reachX = static_cast<int>(maxM / (m.cellSize * .111 * std::cos(p.lat * std::numbers::pi / 180.0))) + 1;
  bool found = false;
  double best = maxM;
  std::unordered_set<int32_t> seen;
  for (int64_t cy = y - reachY; cy <= y + reachY; ++cy)
    for (int64_t cx = x - reachX; cx <= x + reachX; ++cx) {
      const int32_t c = m.cell(cy << 32 | cx);
      if (c < 0) continue;
      for (int32_t i = m.i32(m.cellFirst, c), end = m.i32(m.cellFirst, int64_t(c) + 1); i < end; ++i) {
        const int32_t seg = m.i32(m.cellSegments, i);
        if (!seen.insert(seg).second) continue;
        const int32_t first = m.firstPoint(seg), n = m.length(seg);
        for (int32_t k = 0; k + 1 < n; ++k) {
          const LatLon a = m.point(first + k), b = m.point(first + k + 1);
          const double d = projectOntoSegment(p, a, b).distanceM;
          if (d >= best) continue;
          const double along = bearingDeg(a, b);
          const bool forward = m.open(seg * 2) && bearingDiffDeg(along, headingDeg) <= 30.0;
          const bool back = m.open(seg * 2 + 1) && bearingDiffDeg(along + 180.0, headingDeg) <= 30.0;
          if (!forward && !back) continue;
          best = d;
          out->way = m.way(seg);
          out->distanceM = d;
          found = true;
        }
      }
    }
  return found;
}

RoutingCore::OnPiece RoutingCore::onPiece(int32_t state, LatLon p) const {
  const Impl& m = *impl_;
  OnPiece r;
  r.state = m.base(state);
  const int32_t n = m.length(m.segmentOf(state));
  LatLon a = m.point(m.pointOf(state, 0));
  for (int32_t k = 1; k < n; ++k) {
    const LatLon b = m.point(m.pointOf(state, k));
    const double len = distanceM(a, b);
    const SegmentProjection q = projectOntoSegment(p, a, b);
    if (q.distanceM < r.distanceM && len > 0.05) r.distanceM = q.distanceM, r.foot = q.point, r.bearingDeg = bearingDeg(a, b), r.fromStartM = r.lengthM + q.fraction * len;
    r.lengthM += len;
    a = b;
  }
  return r;
}

std::vector<RoutingCore::OnPiece> RoutingCore::roadsAt(LatLon p, double maxM) const {
  std::vector<OnPiece> out;
  for (const int32_t seg : piecesNear({p, p}))
    for (int32_t way = 0; way < 2; ++way) {
      if (!impl_->open(seg * 2 + way)) continue;
      const OnPiece r = onPiece(seg * 2 + way, p);
      if (r.distanceM <= maxM) out.push_back(r);
    }
  return out;
}

void RoutingCore::leadsTo(int32_t state, std::vector<int32_t>& next) const {
  const Impl& m = *impl_;
  next.clear();
  for (int32_t i = m.i32(m.moveFirst, state), e = m.i32(m.moveFirst, int64_t(state) + 1); i < e; ++i) {
    const int32_t to = m.base(m.moveTo(i));
    if ((to >> 1) != (state >> 1)) next.push_back(to);
  }
}

bool RoutingCore::roadPoint(int64_t segment, LatLon* out) const {
  const Impl& m = *impl_;
  if (segment < 0 || segment >= m.segmentCount) return false;
  const int32_t seg = static_cast<int32_t>(segment);
  if ((m.avoidFlags(seg) & (kPrivate | kGate)) != 0 || !m.open(seg * 2)) return false;
  if (m.i32(m.partSizes, m.part(seg * 2)) <= kMainRoadPart || m.length(seg) < 2) return false;
  *out = m.point(m.firstPoint(seg) + m.length(seg) / 2);
  return true;
}

bool RoutingCore::segment(int32_t seg, SegmentInfo* out) const {
  const Impl& m = *impl_;
  if (seg < 0 || seg >= m.segmentCount) return false;
  out->way = m.way(seg);
  out->avoid = m.avoidFlags(seg);
  out->connected = m.i32(m.partSizes, m.part(seg * 2)) > kMainRoadPart;
  out->along = m.open(seg * 2);
  out->back = m.open(seg * 2 + 1);
  out->points.clear();
  const int32_t first = m.firstPoint(seg), n = m.length(seg);
  for (int32_t k = 0; k < n; ++k) out->points.push_back(m.point(first + k));
  return true;
}

Route joinRoutes(const Route& a, const Route& b) {
  if (a.points.empty()) return b;
  if (b.points.empty()) return a;
  Route r = a;
  const int offset = static_cast<int>(a.points.size()) - 1;  // b's first point is a's last
  for (size_t k = 1; k < b.points.size(); ++k) r.points.push_back(b.points[k]);
  for (size_t k = 1; k < b.nodeIds.size(); ++k) r.nodeIds.push_back(b.nodeIds[k]);
  for (int64_t w : b.ways) r.ways.push_back(w);
  for (size_t k = 1; k < b.elapsedS.size(); ++k) r.elapsedS.push_back(a.seconds + b.elapsedS[k]);
  for (const auto& [index, list] : b.exits) {
    auto& dst = r.exits[index + offset];
    dst.insert(dst.end(), list.begin(), list.end());
  }
  for (const auto& [index, list] : b.barred) {
    auto& dst = r.barred[index + offset];
    dst.insert(dst.end(), list.begin(), list.end());
  }
  for (const auto& [index, list] : b.seen) r.seen[index + offset] = list;
  for (const int index : b.crossed) r.crossed.insert(index + offset);
  for (const auto& [index, move] : b.choices) {
    if (!r.choices.count(index + offset)) r.choices[index + offset] = move;
  }
  r.metres = a.metres + b.metres;
  r.seconds = a.seconds + b.seconds;
  r.settled = a.settled + b.settled;
  r.endShortM = b.endShortM;
  r.liveDelayS = a.liveDelayS + b.liveDelayS;
  r.closed = a.closed || b.closed;
  r.goal = a.goal == b.goal ? a.goal : RouteGoal::Quickest;
  for (TimedStretch t : b.timed) {
    t.fromPoint += offset, t.toPoint += offset;
    r.timed.push_back(t);
  }
  return r;
}

}  // namespace dm
