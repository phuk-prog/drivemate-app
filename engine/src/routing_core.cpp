#include "dm/routing_core.hpp"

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
#include <numbers>
#include <queue>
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
    return route;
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
      std::unordered_map<int32_t, int> hits;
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
        }
      }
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
    const auto bestStates = statesOf(f, f.bestState);
    out.push_back(build(f, bestStates));
    if (o.live && !o.live->empty() && o.live->core == this) {
      priceLive(out.back(), bestStates, *o.live);
      const LivePath quick = around(f, bestStates, *o.live, avoid, false, o.liveEffort, nullptr);
      if (!quick.states.empty()) {
        Route r = build(f, quick.states);
        r.settled += quick.settled;
        priceLive(r, quick.states, *o.live);
        out.insert(out.begin(), std::move(r));
      }
      if (o.wanted == 1) out.resize(1);
    }
    if (o.wanted > 1) alternatives(f, bestStates, o.wanted, out, o.live.get());
    for (Route& r : out) {
      r.startShortM = dist(from, r.points.front());
      r.endShortM = dist(to, r.points.back());
    }
    return out;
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
  for (const auto& [index, move] : b.choices) {
    if (!r.choices.count(index + offset)) r.choices[index + offset] = move;
  }
  r.metres = a.metres + b.metres;
  r.seconds = a.seconds + b.seconds;
  r.settled = a.settled + b.settled;
  r.endShortM = b.endShortM;
  r.liveDelayS = a.liveDelayS + b.liveDelayS;
  r.closed = a.closed || b.closed;
  return r;
}

}  // namespace dm
