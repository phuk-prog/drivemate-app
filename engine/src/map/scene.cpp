#include "dm/map/scene.hpp"

#include <algorithm>
#include <cmath>
#include <utility>

namespace dm::map {
namespace {

using P = BridgeLine::Point;
constexpr double kPi = 3.14159265358979323846;

struct Colour {
  uint8_t r, g, b, a = 255;
};
constexpr Colour kWhite{250, 250, 250}, kPole{88, 96, 108}, kHead{18, 22, 28}, kRim{235, 238, 242}, kDarkPole{24, 28, 34}, kAmber{245, 168, 30};
constexpr Colour kLampRed{225, 70, 62}, kLampAmber{240, 165, 40}, kLampGreen{50, 190, 100};

Colour shade(Colour c, double f) {
  const auto s = [&](uint8_t v) { return static_cast<uint8_t>(std::clamp(v * f, 0.0, 255.0)); };
  return {s(c.r), s(c.g), s(c.b), c.a};
}

P operator+(P a, P b) { return {a.x + b.x, a.y + b.y}; }
P operator-(P a, P b) { return {a.x - b.x, a.y - b.y}; }
P operator*(P a, double f) { return {a.x * f, a.y * f}; }
double length(P a) { return std::hypot(a.x, a.y); }
double cross(P a, P b) { return a.x * b.y - a.y * b.x; }
double dot(P a, P b) { return a.x * b.x + a.y * b.y; }
P leftOf(P d) { return {d.y, -d.x}; }  // going north (0, -1) it is west (-1, 0)

struct Corner {
  P at;
  double up;
};

void quad(SceneMesh& m, std::vector<uint32_t>& idx, Corner a, Corner b, Corner c, Corner d, Colour k) {
  const auto n = static_cast<uint32_t>(m.verts.size());
  for (const Corner& v : {a, b, c, d}) m.verts.push_back({static_cast<float>(v.at.x), static_cast<float>(v.at.y), static_cast<float>(v.up), k.r, k.g, k.b, k.a});
  idx.insert(idx.end(), {n, n + 1, n + 2, n, n + 2, n + 3});
}

void flat(SceneMesh& m, P middle, P along, double halfAlong, P across, double halfAcross, Colour k) {
  quad(m, m.paint, {middle - along * halfAlong - across * halfAcross, 0}, {middle + along * halfAlong - across * halfAcross, 0},
       {middle + along * halfAlong + across * halfAcross, 0}, {middle - along * halfAlong + across * halfAcross, 0}, k);
}

// Upright, `along` and `across` unit vectors: lit from the north-west as the buildings are.
void box(SceneMesh& m, P middle, P along, double halfAlong, P across, double halfAcross, double from, double to, Colour k) {
  const P c[4] = {middle - along * halfAlong - across * halfAcross, middle + along * halfAlong - across * halfAcross, middle + along * halfAlong + across * halfAcross,
                  middle - along * halfAlong + across * halfAcross};
  for (int i = 0; i < 4; ++i) {
    const P a = c[i], b = c[(i + 1) % 4], e = b - a;
    const double l = length(e), light = l > 0 ? 0.80 + 0.14 * std::fabs((e.y - e.x) * 0.7071 / l) : 0.9;
    quad(m, m.solid, {a, from}, {b, from}, {b, to}, {a, to}, shade(k, light));
  }
  quad(m, m.solid, {c[0], to}, {c[1], to}, {c[2], to}, {c[3], to}, k);
}

void lamp(SceneMesh& m, P middle, P across, double up, double radius, Colour k) {
  constexpr int kSides = 10;
  const auto n = static_cast<uint32_t>(m.verts.size());
  for (int i = 0; i < kSides; ++i) {
    const double a = 2 * kPi * i / kSides;
    const P p = middle + across * (radius * std::cos(a));
    m.verts.push_back({static_cast<float>(p.x), static_cast<float>(p.y), static_cast<float>(up + radius * std::sin(a)), k.r, k.g, k.b, 255});
  }
  for (uint32_t i = 1; i + 1 < kSides; ++i) m.solid.insert(m.solid.end(), {n, n + i, n + i + 1});
}

void trafficLight(SceneMesh& m, P foot, P ahead, double s) {
  const P side = leftOf(ahead);
  box(m, foot, ahead, 0.08 * s, side, 0.08 * s, 0, 2.3 * s, kPole);
  box(m, foot, ahead, 0.13 * s, side, 0.30 * s, 2.25 * s, 3.55 * s, kRim);
  // The head stands a little out of its white edge, towards the driver.
  const P front = foot - ahead * (0.16 * s);
  box(m, front, ahead, 0.08 * s, side, 0.24 * s, 2.31 * s, 3.49 * s, kHead);
  const P glass = front - ahead * (0.09 * s);
  lamp(m, glass, side, 3.27 * s, 0.15 * s, kLampRed);
  lamp(m, glass, side, 2.90 * s, 0.15 * s, kLampAmber);
  lamp(m, glass, side, 2.53 * s, 0.15 * s, kLampGreen);
}

// A speed camera on its pole: the yellow box that they are in Britain.
void speedCamera(SceneMesh& m, P foot, P ahead, double s) {
  const P side = leftOf(ahead);
  box(m, foot, ahead, 0.08 * s, side, 0.08 * s, 0, 2.5 * s, kPole);
  box(m, foot, ahead, 0.36 * s, side, 0.27 * s, 2.45 * s, 3.25 * s, {250, 204, 21});
  const P front = foot - ahead * (0.38 * s);
  lamp(m, front - side * (0.02 * s), side, 2.98 * s, 0.13 * s, kHead);
  lamp(m, front + side * (0.02 * s), side, 2.65 * s, 0.09 * s, kRim);
}

// The striped pole with an amber ball at either end of a zebra crossing.
void beacon(SceneMesh& m, P foot, P ahead, double s) {
  const P side = leftOf(ahead);
  for (int i = 0; i < 6; ++i) box(m, foot, ahead, 0.07 * s, side, 0.07 * s, 0.4 * i * s, 0.4 * (i + 1) * s, i % 2 ? kWhite : kDarkPole);
  box(m, foot, ahead, 0.2 * s, side, 0.2 * s, 2.4 * s, 2.8 * s, kAmber);
}

double metresAcross(double lat) { return 111'195.0 * std::cos(lat * kPi / 180); }

double nearestM(P p, P a, P b) {
  const P d = b - a;
  const double l2 = dot(d, d), t = l2 > 0 ? std::clamp(dot(p - a, d) / l2, 0.0, 1.0) : 0.0;
  return length(p - (a + d * t));
}

// The angle between two lines, whichever way they run: 0 to 90 degrees.
double between(P a, P b) {
  const double l = length(a) * length(b);
  return l > 0 ? std::acos(std::clamp(std::fabs(dot(a, b)) / l, 0.0, 1.0)) * 180 / kPi : 0.0;
}

// The edge of a road `off` metres to the left of its middle, a corner for each point.
std::vector<P> edge(const std::vector<P>& line, double off) {
  std::vector<P> out;
  for (size_t i = 0; i < line.size(); ++i) {
    P d{0, 0};
    if (i > 0)
      if (const P e = line[i] - line[i - 1]; length(e) > 0) d = d + e * (1 / length(e));
    if (i + 1 < line.size())
      if (const P e = line[i + 1] - line[i]; length(e) > 0) d = d + e * (1 / length(e));
    const double l = length(d);
    out.push_back(l > 0.1 ? line[i] + leftOf(d * (1 / l)) * off : line[i]);
  }
  return out;
}

}  // namespace

SceneScale sceneScale(double metrePx, double density, double routePx) {
  SceneScale s;
  if (metrePx <= 0) return s;
  s.leastHalfM = (routePx / 2 + 3 * density) / metrePx;
  s.larger = std::clamp(30 * density / (3.55 * metrePx), 1.5, 13.0);  // some 30 dp from its foot to its top
  return s;
}

SceneMesh buildScene(const std::vector<SceneItem>& items, LatLon origin, SceneScale scale) {
  SceneMesh m;
  m.origin = origin;
  const double kx = metresAcross(origin.lat), ky = 111'195.0;
  for (const SceneItem& it : items) {
    const P at{(it.at.lon - origin.lon) * kx, (origin.lat - it.at.lat) * ky};
    const double a = it.bearingDeg * kPi / 180;
    const P ahead{std::sin(a), -std::cos(a)}, left = leftOf(ahead);
    const double h = std::max(it.halfM, scale.leastHalfM), s = scale.larger;
    // Paint as much longer as the road is wider.
    const double l = std::clamp(h / it.halfM, 1.0, 3.0);
    // Where a driver waits: before the crossing or the junction, across their own side of the road.
    const auto stopLine = [&](double before) {
      const P mid = at - ahead * before;
      flat(m, it.oneWay ? mid : mid + left * (h / 2), ahead, 0.22 * l, left, it.oneWay ? h : h / 2 - 0.1, kWhite);
    };
    if (it.kind == SceneItem::SpeedCamera) {
      speedCamera(m, at + left * (h + 0.5 * s), ahead, s);
    } else if (it.kind == SceneItem::Zebra) {
      const int n = std::clamp(static_cast<int>(2 * it.halfM / 1.1), 4, 9);
      const double step = 2 * h / n;
      for (int i = 0; i < n; ++i) flat(m, at + left * (-h + step * (i + 0.25)), ahead, 1.5 * l, left, step / 4, kWhite);
      beacon(m, at + left * (h + 0.12 * s) - ahead * (1.6 * l), ahead, s);
      beacon(m, at - left * (h + 0.12 * s) - ahead * (1.6 * l), ahead, s);
      stopLine(2.6 * l);
    } else {
      if (it.kind == SceneItem::SignalCrossing) {
        // Two rows of studs, as on the road.
        const int n = std::clamp(static_cast<int>(2 * it.halfM / 0.8), 6, 14);
        for (const double row : {-1.3, 1.3})
          for (int i = 0; i < n; ++i) flat(m, at + ahead * (row * l) + left * (-h + 2 * h * (i + 0.5) / n), ahead, 0.16 * l, left, 0.16 * l, kWhite);
      }
      const double back = it.kind == SceneItem::SignalCrossing ? 2.6 * l : 0.0;
      stopLine(back);
      trafficLight(m, at + left * (h + 0.3 * s) - ahead * (back - 0.5), ahead, s);
      trafficLight(m, at - left * (h + 0.3 * s) - ahead * (back - 0.5), ahead, s);
    }
  }
  return m;
}

void addMiddles(SceneMesh& m, const std::vector<std::vector<P>>& roads, const std::vector<P>& route, uint32_t paint) {
  const Colour k{static_cast<uint8_t>(paint >> 16), static_cast<uint8_t>(paint >> 8), static_cast<uint8_t>(paint), 190};
  constexpr double kDash = 3.0, kGap = 4.0, kEnds = 7.0;
  for (const auto& road : roads) {
    double all = 0;
    for (size_t i = 0; i + 1 < road.size(); ++i) all += length(road[i + 1] - road[i]);
    // Not at its ends: there it meets another road.
    double at = kEnds, done = 0;
    for (size_t i = 0; i + 1 < road.size(); ++i) {
      const P d = road[i + 1] - road[i];
      const double l = length(d);
      if (l <= 0) continue;
      const P way = d * (1 / l);
      for (; at + kDash < std::min(done + l, all - kEnds); at += kDash + kGap) {
        const P mid = road[i] + way * (at - done + kDash / 2);
        bool ours = false;
        for (size_t j = 0; j + 1 < route.size() && !ours; ++j) ours = nearestM(mid, route[j], route[j + 1]) < 6.0;
        if (!ours) flat(m, mid, way, kDash / 2, leftOf(way), 0.09, k);
      }
      at = std::max(at, done + l);  // a dash is straight: the next begins after the corner
      done += l;
    }
  }
}

void addBridges(SceneMesh& m, const std::vector<BridgeLine>& bridges, const std::vector<P>& route) {
  if (route.size() < 2) return;
  struct Over {
    const BridgeLine* line;
    P at;
  };
  std::vector<Over> over;
  std::vector<const BridgeLine*> on;
  for (const BridgeLine& b : bridges) {
    if (b.points.size() < 2) continue;
    bool along = false, across = false;
    P where{0, 0};
    for (size_t i = 0; i + 1 < b.points.size() && !along; ++i) {
      const P p = b.points[i], d = b.points[i + 1] - p;
      for (size_t k = 0; k + 1 < route.size(); ++k) {
        const P q = route[k], e = route[k + 1] - q;
        if (length(e) <= 0 || length(d) <= 0) continue;
        const double angle = between(d, e);
        if (angle < 20 && (nearestM(p + d * 0.5, q, route[k + 1]) < b.halfM * 0.6 || nearestM(q + e * 0.5, p, b.points[i + 1]) < b.halfM * 0.6)) {
          along = true;
          break;
        }
        const double c = cross(d, e);
        if (angle < 25 || c == 0) continue;
        const double t = cross(q - p, e) / c, u = cross(q - p, d) / c;
        // Not at its very end: there the route turns on to it, or the roads only meet.
        const double fromEnd = std::min(i == 0 ? t * length(d) : 1e9, i + 2 == b.points.size() ? (1 - t) * length(d) : 1e9);
        if (t >= 0 && t <= 1 && u >= 0 && u <= 1 && fromEnd > 3.0) across = true, where = p + d * t;
      }
    }
    if (along) on.push_back(&b);
    else if (across) over.push_back({&b, where});
  }
  constexpr Colour kDeck{168, 172, 180}, kUnder{96, 102, 112}, kParapet{196, 200, 206};
  constexpr double kBottom = 5.3, kTop = 6.2, kWall = 7.2;
  const auto wall = [&](std::vector<uint32_t>& idx, const std::vector<P>& e, double from, double to, Colour k) {
    for (size_t i = 0; i + 1 < e.size(); ++i) {
      const P d = e[i + 1] - e[i];
      const double l = length(d);
      if (l > 0) quad(m, idx, {e[i], from}, {e[i + 1], from}, {e[i + 1], to}, {e[i], to}, shade(k, 0.80 + 0.14 * std::fabs((d.y - d.x) * 0.7071 / l)));
    }
  };
  for (const Over& o : over) {
    // On a bridge of its own there, the route may be the one on top.
    const bool above = std::any_of(on.begin(), on.end(), [&](const BridgeLine* b) {
      for (size_t i = 0; i + 1 < b->points.size(); ++i)
        if (nearestM(o.at, b->points[i], b->points[i + 1]) < 15) return true;
      return false;
    });
    if (above) continue;
    const auto l = edge(o.line->points, o.line->halfM), r = edge(o.line->points, -o.line->halfM);
    for (size_t i = 0; i + 1 < l.size(); ++i) {
      quad(m, m.bridges, {l[i], kTop}, {l[i + 1], kTop}, {r[i + 1], kTop}, {r[i], kTop}, kDeck);
      quad(m, m.bridges, {l[i], kBottom}, {l[i + 1], kBottom}, {r[i + 1], kBottom}, {r[i], kBottom}, kUnder);
    }
    wall(m.bridges, l, kBottom, kWall, kParapet);
    wall(m.bridges, r, kBottom, kWall, kParapet);
    // What it rests on, at either end.
    quad(m, m.bridges, {l.front(), 0}, {r.front(), 0}, {r.front(), kBottom}, {l.front(), kBottom}, kUnder);
    quad(m, m.bridges, {l.back(), 0}, {r.back(), 0}, {r.back(), kBottom}, {l.back(), kBottom}, kUnder);
  }
  for (const BridgeLine* b : on) {
    // Its shadow on what is below, on either side: up here is the car's own road.
    for (const double side : {1.0, -1.0}) {
      const auto in = edge(b->points, side * (b->halfM + 0.4)), out = edge(b->points, side * (b->halfM + 6.0));
      for (size_t i = 0; i + 1 < in.size(); ++i) {
        const auto n = static_cast<uint32_t>(m.verts.size());
        for (const auto& [p, a] : {std::pair{in[i], 120}, {in[i + 1], 120}, {out[i + 1], 0}, {out[i], 0}})
          m.verts.push_back({static_cast<float>(p.x), static_cast<float>(p.y), 0, 8, 14, 26, static_cast<uint8_t>(a)});
        m.paint.insert(m.paint.end(), {n, n + 1, n + 2, n, n + 2, n + 3});
      }
    }
    wall(m.bridges, edge(b->points, b->halfM + 0.4), 0, 1.1, kParapet);
    wall(m.bridges, edge(b->points, -b->halfM - 0.4), 0, 1.1, kParapet);
  }
}

}  // namespace dm::map
