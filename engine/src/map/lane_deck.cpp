#include "dm/map/lane_deck.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>
#include <sstream>
#include <string>

namespace dm::map {
namespace {

constexpr double kRad = 3.14159265358979 / 180.0;
constexpr double kEvery = 4.0;       // metres between cross-sections: smooth in a bend
constexpr double kDash = 3.0, kGap = 4.5;
constexpr double kArrowLong = 9.0;   // as long as they look to a driver, who sees them flat
constexpr double kArrowsEvery = 45.0;

struct Cut {
  double s, x, y, nx, ny;  // along; place; to the right, longer in a corner so that the lanes keep their width
};

struct Builder {
  std::vector<Cut> cuts;
  DeckMesh& m;

  Cut at(double s) const {
    const auto it = std::lower_bound(cuts.begin(), cuts.end(), s, [](const Cut& c, double v) { return c.s < v; });
    if (it == cuts.begin()) return cuts.front();
    if (it == cuts.end()) return cuts.back();
    const Cut &a = *(it - 1), &b = *it;
    const double f = b.s > a.s ? (s - a.s) / (b.s - a.s) : 0.0;
    return {s, a.x + (b.x - a.x) * f, a.y + (b.y - a.y) * f, a.nx + (b.nx - a.nx) * f, a.ny + (b.ny - a.ny) * f};
  }
  uint32_t point(double s, double across) {
    const Cut c = at(s);
    m.verts.push_back({static_cast<float>(c.x), static_cast<float>(c.y), static_cast<float>(c.nx * across), static_cast<float>(c.ny * across)});
    return static_cast<uint32_t>(m.verts.size() - 1);
  }
  // From lane position `left` to `right` (0 is the middle of the road, 1 a lane's width to the right), s0 to s1 along.
  void strip(DeckMesh::Part p, double left, double right, double s0, double s1) {
    uint32_t a = point(s0, left), b = point(s0, right);
    const auto next = [&](double s) {
      const uint32_t c = point(s, left), d = point(s, right);
      m.idx[p].insert(m.idx[p].end(), {a, b, c, b, d, c});
      a = c, b = d;
    };
    for (const Cut& c : cuts)
      if (c.s > s0 + 0.01 && c.s < s1 - 0.01) next(c.s);
    next(s1);
  }
  void tri(DeckMesh::Part p, double s0, double a0, double s1, double a1, double s2, double a2) {
    const uint32_t v[3] = {point(s0, a0), point(s1, a1), point(s2, a2)};
    m.idx[p].insert(m.idx[p].end(), {v[0], v[1], v[2]});
  }
  // One arrow, its foot at `s`, in the middle of a lane at `mid`.
  void arrow(DeckMesh::Part p, double s, double mid, double deg) {
    constexpr double w = 0.07;  // half the shaft
    const double side = deg < 0 ? -1.0 : 1.0, off = std::fabs(deg);
    if (off < 15.0) {
      strip(p, mid - w, mid + w, s, s + 0.62 * kArrowLong);
      tri(p, s + 0.6 * kArrowLong, mid - 0.24, s + 0.6 * kArrowLong, mid + 0.24, s + kArrowLong, mid);
      return;
    }
    // A shaft, and then the way it turns: a little for "slight", square for a turn.
    const double knee = s + (off < 60.0 ? 0.42 : 0.55) * kArrowLong, tip = mid + side * 0.42;
    strip(p, mid - w, mid + w, s, knee);
    const double up = off < 60.0 ? 0.4 * kArrowLong : off < 120.0 ? 0.0 : -0.2 * kArrowLong, thick = 0.13 * kArrowLong;
    const double elbow = mid + side * 0.14;
    // The bit across, as two triangles.
    const uint32_t a = point(knee, mid - side * w), b = point(knee + thick, mid - side * w), c = point(knee + 0.5 * up, elbow), d = point(knee + 0.5 * up + thick, elbow);
    m.idx[p].insert(m.idx[p].end(), {a, b, c, b, d, c});
    const double hs = knee + 0.5 * (up + thick);
    tri(p, hs - 0.2 * kArrowLong, elbow - side * (off < 60.0 ? 0.05 : 0.0), hs + 0.2 * kArrowLong + 0.25 * up, elbow - side * (off < 60.0 ? 0.12 : 0.0), hs + 0.35 * up, tip);
  }
};

double degrees(const std::string& a) {
  if (a == "left") return -90;
  if (a == "right") return 90;
  if (a == "slight_left") return -40;
  if (a == "slight_right") return 40;
  if (a == "sharp_left") return -130;
  if (a == "sharp_right" || a == "reverse") return 130;
  return 0;
}

}  // namespace

double deckLeft(const LaneHint& lanes, bool twoWay) {
  const double n = static_cast<double>(lanes.use.size());
  if (!twoWay) return -n / 2;
  size_t first = lanes.use.size(), last = 0;
  for (size_t k = 0; k < lanes.use.size(); ++k)
    if (lanes.use[k]) first = std::min(first, k), last = k + 1;
  return last > first ? -static_cast<double>(first + last) / 2 : -n / 2;
}

DeckMesh buildDeck(const std::vector<LatLon>& line, const LaneHint& lanes, bool twoWay) {
  DeckMesh m;
  const size_t n = lanes.arrows.size();
  if (line.size() < 2 || n < 2 || n > 8 || lanes.use.size() != n) return m;
  m.origin = line.back();
  const double kx = 111'195.0 * std::cos(m.origin.lat * kRad), ky = -111'195.0;  // y runs south, as on the map
  std::vector<std::array<double, 2>> p;
  for (const LatLon& q : line) {
    const std::array<double, 2> v{(q.lon - m.origin.lon) * kx, (q.lat - m.origin.lat) * ky};
    if (p.empty() || std::hypot(v[0] - p.back()[0], v[1] - p.back()[1]) > 0.3) p.push_back(v);
  }
  if (p.size() < 2) return m;
  Builder b{{}, m};
  double s = 0;
  for (size_t i = 0; i < p.size(); ++i) {
    const auto way = [&](size_t k) {
      const double dx = p[k + 1][0] - p[k][0], dy = p[k + 1][1] - p[k][1], l = std::hypot(dx, dy);
      return std::array<double, 2>{dx / l, dy / l};
    };
    const auto a = way(i == 0 ? 0 : i - 1), c = way(i + 1 < p.size() ? i : i - 1);
    double tx = a[0] + c[0], ty = a[1] + c[1];
    const double l = std::max(std::hypot(tx, ty), 1e-6);
    tx /= l, ty /= l;
    const double wide = std::min(1.0 / std::max(0.4, tx * c[0] + ty * c[1]), 1.6);
    b.cuts.push_back({s, p[i][0], p[i][1], -ty * wide, tx * wide});
    if (i + 1 < p.size()) {
      const double len = std::hypot(p[i + 1][0] - p[i][0], p[i + 1][1] - p[i][1]);
      // The sideways direction turns within a few metres of a corner, not all along a straight.
      for (double d = kEvery; d < len - 1.0; d += kEvery) b.cuts.push_back({s + d, p[i][0] + c[0] * d, p[i][1] + c[1] * d, -c[1], c[0]});
      s += len;
    }
  }
  if (s < 15.0) return m = DeckMesh{}, m;

  const double left = deckLeft(lanes, twoWay), right = left + static_cast<double>(n);
  const auto lane = [&](size_t k) { return static_cast<double>(k) + left; };  // its left edge
  b.strip(DeckMesh::kRoad, left - 0.12, right + (twoWay ? 1.0 : 0.12), 0, s);
  for (size_t k = 0; k < n;) {
    size_t e = k;
    while (e < n && lanes.use[e] == lanes.use[k]) ++e;
    if (lanes.use[k]) b.strip(DeckMesh::kUse, lane(k), lane(e), 0, s);
    k = e;
  }
  constexpr double w = 0.03;
  b.strip(DeckMesh::kLines, left - w, left + w, 0, s);
  b.strip(DeckMesh::kLines, right - w, right + w, 0, s);
  for (size_t k = 1; k < n; ++k)
    for (double at = s; at > 1.0; at -= kDash + kGap) b.strip(DeckMesh::kLines, lane(k) - w, lane(k) + w, std::max(0.0, at - kDash), at);
  // The arrows, nearest the junction first.
  for (double foot = s - 6.0 - kArrowLong; foot > 3.0; foot -= kArrowsEvery)
    for (size_t k = 0; k < n; ++k) {
      std::stringstream in(lanes.arrows[k]);
      std::string follow = lanes.use[k] && k < lanes.follow.size() ? lanes.follow[k] : "", lit;
      for (std::string a; std::getline(in, a, ';');) {
        if (a == "bus" || a.rfind("merge", 0) == 0) continue;
        if (!follow.empty() && a == follow) { lit = a; continue; }  // on top of the others
        b.arrow(DeckMesh::kArrows, foot, lane(k) + 0.5, degrees(a));
      }
      if (!lit.empty() || (lanes.arrows[k].empty() && lanes.use[k])) b.arrow(DeckMesh::kArrowsUse, foot, lane(k) + 0.5, degrees(lit));
    }
  return m;
}

// One line each: from, to, then for each lane its arrows, whether to use it and the arrow to follow.
std::string writeDecks(const std::vector<LaneDeck>& decks) {
  std::string out;
  for (const LaneDeck& d : decks) {
    out += std::to_string(d.fromM) + "\t" + std::to_string(d.toM) + (d.twoWay ? "t" : "");
    for (size_t k = 0; k < d.lanes.arrows.size(); ++k)
      out += "\t" + d.lanes.arrows[k] + "," + (d.lanes.use[k] ? "1" : "0") + "," + (k < d.lanes.follow.size() ? d.lanes.follow[k] : "");
    out += "\n";
  }
  return out;
}

std::vector<LaneDeck> readDecks(const std::string& text) {
  std::vector<LaneDeck> out;
  std::stringstream lines(text);
  for (std::string line; std::getline(lines, line);) {
    if (line.size() > 1 && line[1] == '\t' && (line[0] == 'R' || line[0] == 'G')) continue;  // of the road (road_view.hpp)
    std::stringstream in(line);
    std::string from, to;
    if (!std::getline(in, from, '\t') || !std::getline(in, to, '\t')) continue;
    LaneDeck d;
    d.fromM = std::atof(from.c_str());
    d.toM = std::atof(to.c_str());
    d.twoWay = !to.empty() && to.back() == 't';
    bool good = d.toM > d.fromM;
    for (std::string f; std::getline(in, f, '\t');) {
      const size_t a = f.find(','), b = a == std::string::npos ? a : f.find(',', a + 1);
      if (b == std::string::npos) { good = false; break; }
      d.lanes.arrows.push_back(f.substr(0, a));
      d.lanes.use.push_back(f.compare(a + 1, b - a - 1, "1") == 0);
      d.lanes.follow.push_back(f.substr(b + 1));
    }
    if (good && d.lanes.arrows.size() >= 2) out.push_back(std::move(d));
  }
  return out;
}

}  // namespace dm::map
