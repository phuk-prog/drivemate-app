#include "dm/map/road_view.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <sstream>

namespace dm::map {
namespace {

constexpr double kRad = 3.14159265358979 / 180.0;
constexpr double kLane = 3.4;                    // metres
constexpr double kBehind = 90.0, kAhead = 650.0;  // how much of it is made
constexpr double kEvery = 4.0;
constexpr double kRound = 11.0;

struct P {
  double x, y;
};

double turnOf(const std::string& a) {
  if (a == "left") return -90;
  if (a == "right") return 90;
  if (a == "slight_left") return -40;
  if (a == "slight_right") return 40;
  if (a == "sharp_left") return -130;
  if (a == "sharp_right" || a == "reverse") return 130;
  return 0;
}

// The lane to be in: of those to use the one that also suits the turn after, else the one furthest left.
size_t laneToTake(const LaneHint& l) {
  size_t first = l.use.size();
  for (size_t k = 0; k < l.use.size(); ++k) {
    if (!l.use[k]) continue;
    if (k < l.best.size() && l.best[k]) return k;
    first = std::min(first, k);
  }
  return first;
}

}  // namespace

void RoadView::setRoute(const std::vector<LatLon>& points) {
  points_ = points;
  cum_.assign(points.size(), 0.0);
  for (size_t i = 1; i < points.size(); ++i) cum_[i] = cum_[i - 1] + distanceM(points[i - 1], points[i]);
  runs_.clear();
  shifted_ = false;
  gaps_.clear();
  decks_.clear();
}

void RoadView::setRoads(std::vector<RoadRun> runs, std::vector<double> gapsAtM, std::vector<LaneDeck> decks) {
  runs_ = std::move(runs);
  shifted_ = std::any_of(runs_.begin(), runs_.end(), [](const RoadRun& r) { return r.shiftM != 0.0; });
  gaps_ = std::move(gapsAtM);
  decks_ = std::move(decks);
}

RoadView::Here RoadView::at(double along) const {
  Here h;
  auto it = std::upper_bound(runs_.begin(), runs_.end(), along, [](double m, const RoadRun& r) { return m < r.toM; });
  if (it == runs_.end()) {
    if (runs_.empty()) return h;
    --it;
  }
  h.oneWay = it->oneWay;
  h.shift = it->shiftM;
  h.ring = it->ring;
  h.lanes = it->lanes;
  h.cls = it->cls;
  h.half = roadMetres(it->cls) / 2 * (it->link ? kLinkWidth : 1.0f);
  // They end a few metres before the junction, which the road is still as wide for.
  const auto d = std::upper_bound(decks_.begin(), decks_.end(), along, [](double m, const LaneDeck& x) { return m < x.toM + 6; });
  if (d != decks_.end() && d->fromM <= along) {
    h.deck = &*d;
    h.ours = static_cast<int>(d->lanes.arrows.size());
    h.lanes = std::max(h.lanes, h.ours + (d->twoWay ? 1 : 0));
    h.oneWay = !d->twoWay;
  }
  if (h.lanes > 0) h.half = h.lanes * kLane / 2 + 0.3;
  return h;
}

double RoadView::laneAt(double along) const {
  const Here h = at(along);
  if (h.ring) return 0;
  if (h.deck) {
    const size_t k = laneToTake(h.deck->lanes);
    if (k < h.deck->lanes.use.size()) return (static_cast<double>(k) + 0.5 - h.lanes / 2.0) * kLane;
  }
  if (h.lanes > 1) return (0.5 - h.lanes / 2.0) * kLane;
  return h.oneWay || h.lanes == 1 ? 0.0 : -h.half / 2;
}

// Straight from one to the other over twice `reach`: nobody changes lane, and no road widens, at a stroke.
double RoadView::steady(double along, double (RoadView::*of)(double) const, double reach) const {
  double sum = 0;
  const int kParts = reach > 20 ? 30 : 8;
  for (int i = 0; i <= kParts; ++i) sum += (this->*of)(std::clamp(along + reach * (2.0 * i / kParts - 1), 0.0, cum_.back()));
  return sum / (kParts + 1);
}

double RoadView::halfM(double along) const { return known() ? steady(along, &RoadView::rawHalf, 14.0) : 3.0; }

LatLon RoadView::onLine(double m) const {
  m = std::clamp(m, 0.0, cum_.back());
  const size_t i = std::clamp<size_t>(static_cast<size_t>(std::upper_bound(cum_.begin(), cum_.end(), m) - cum_.begin()), 1, points_.size() - 1);
  const double l = cum_[i] - cum_[i - 1], f = l > 0 ? (m - cum_[i - 1]) / l : 0;
  return {points_[i - 1].lat + (points_[i].lat - points_[i - 1].lat) * f, points_[i - 1].lon + (points_[i].lon - points_[i - 1].lon) * f};
}

// The map draws a bend with corners, and a junction with a kink from one half of a wide road to the other: the mean of what is a few metres
// either side is round, as a car drives it.
LatLon RoadView::place(double along, double* bearing) const {
  if (points_.size() < 2) return points_.empty() ? LatLon{} : points_[0];
  const double reach = std::min({kRound, along, cum_.back() - along});
  constexpr int kHalf = 4;
  LatLon q[2 * kHalf + 1];
  double lat = 0, lon = 0;
  if (reach < 0.5) {
    if (bearing) *bearing = bearingDeg(onLine(along - 2), onLine(along + 2));
    return onLine(along);
  }
  for (int i = 0; i <= 2 * kHalf; ++i) {
    q[i] = onLine(along + reach * (i - kHalf) / kHalf);
    lat += q[i].lat - q[0].lat, lon += q[i].lon - q[0].lon;
  }
  const double way = bearingDeg(q[0], q[2 * kHalf]);  // the way the mean itself moves
  if (bearing) *bearing = way;
  LatLon out{q[0].lat + lat / (2 * kHalf + 1), q[0].lon + lon / (2 * kHalf + 1)};
  // Where the line on the map is not the middle of the road: to the middle, slowly where that changes.
  if (shifted_)
    if (const double off = steady(along, &RoadView::rawShift, 40.0); std::fabs(off) > 0.05)
      out.lat -= std::sin(way * kRad) * off / 111'195.0, out.lon += std::cos(way * kRad) * off / (111'195.0 * std::cos(out.lat * kRad));
  return out;
}

std::vector<LatLon> RoadView::slice(double from, double to) const {
  std::vector<LatLon> out;
  if (points_.size() < 2 || to <= from) return out;
  from = std::max(from, 0.0), to = std::min(to, cum_.back());
  for (double s = from; s < to - 1; s += 5) out.push_back(place(s));
  out.push_back(place(to));
  return out;
}

void RoadView::inLane(std::vector<LatLon>* points, std::vector<double>* cum) const {
  points->clear();
  cum->clear();
  if (!known()) {
    *points = points_;
    *cum = cum_;
    return;
  }
  const double all = cum_.back(), kx = 111'195.0 * std::cos(points_[0].lat * kRad), ky = 111'195.0;
  const auto lane = [&](double along) {
    double b;
    const LatLon p = place(along, &b);
    const double off = steady(along, &RoadView::laneAt, 45.0), x = 111'195.0 * std::cos(p.lat * kRad);
    return LatLon{p.lat - std::sin(b * kRad) * off / ky, p.lon + std::cos(b * kRad) * off / x};
  };
  const int n = std::max(1, static_cast<int>(std::ceil(all / 5.0)));
  points->push_back(lane(0));
  cum->push_back(0);
  // Every five metres, less those that a straight line passes within a few centimetres of: a motorway needs few.
  LatLon before = points->back(), last = before;
  double lastAt = 0;
  for (int i = 1; i <= n; ++i) {
    const double s = all * i / n;
    const LatLon p = lane(s);
    if (i > 1) {
      const P d{(p.lon - before.lon) * kx, (p.lat - before.lat) * ky}, e{(last.lon - before.lon) * kx, (last.lat - before.lat) * ky};
      const double l = std::hypot(d.x, d.y);
      if (l < 0.1 || std::fabs(d.x * e.y - d.y * e.x) / l > 0.04 || s - cum->back() > 60) {
        points->push_back(last);
        cum->push_back(lastAt);
        before = last;
      }
    }
    last = p;
    lastAt = s;
  }
  points->push_back(last);
  cum->push_back(lastAt);
}

void RoadView::add(SceneMesh& m, double along, Theme theme) const {
  if (!known()) return;
  const double from = std::max(0.0, along - kBehind), to = std::min(cum_.back(), along + kAhead);
  if (to - from < 5) return;
  const double kx = 111'195.0 * std::cos(m.origin.lat * kRad), ky = 111'195.0;
  // Across the road at `s`: its middle and the way to its right.
  struct Cut {
    double s;
    P at, right;
    double half;
  };
  std::vector<Cut> cuts;
  const auto cut = [&](double s) {
    double b;
    const LatLon q = place(s, &b);
    return Cut{s, {(q.lon - m.origin.lon) * kx, (m.origin.lat - q.lat) * ky}, {std::cos(b * kRad), std::sin(b * kRad)}, halfM(s)};
  };
  for (double s = from; s < to; s += kEvery) cuts.push_back(cut(s));
  cuts.push_back(cut(to));
  const auto between = [&](double s) {
    const double f = std::clamp((s - from) / kEvery, 0.0, static_cast<double>(cuts.size() - 1));
    const size_t i = std::min(static_cast<size_t>(f), cuts.size() - 2);
    const Cut &a = cuts[i], &b = cuts[i + 1];
    const double g = b.s > a.s ? std::clamp((s - a.s) / (b.s - a.s), 0.0, 1.0) : 0.0;
    return Cut{s, {a.at.x + (b.at.x - a.at.x) * g, a.at.y + (b.at.y - a.at.y) * g}, {a.right.x + (b.right.x - a.right.x) * g, a.right.y + (b.right.y - a.right.y) * g}, a.half + (b.half - a.half) * g};
  };
  const auto put = [&](const Cut& c, double across, Rgba k, double alpha) {
    const auto b = [](double v) { return static_cast<uint8_t>(std::clamp(v, 0.0, 1.0) * 255 + 0.5); };
    m.verts.push_back({static_cast<float>(c.at.x + c.right.x * across), static_cast<float>(c.at.y + c.right.y * across), 0, b(k.r), b(k.g), b(k.b), b(alpha)});
    return static_cast<uint32_t>(m.verts.size() - 1);
  };
  const NearLook look = nearLook(theme);
  // The road itself, with its kerb under it: as the other roads', only as wide as its lanes.
  for (const bool kerb : {true, false}) {
    auto& idx = kerb ? m.kerb : m.surface;
    uint32_t a = 0, b = 0;
    for (size_t i = 0; i < cuts.size(); ++i) {
      const double h = cuts[i].half + (kerb ? kKerbM : 0.0);
      const Rgba k = kerb ? look.kerb : nearRoad(theme, at(cuts[i].s).cls);
      const uint32_t c = put(cuts[i], -h, k, 1), d = put(cuts[i], h, k, 1);
      if (i > 0) idx.insert(idx.end(), {a, b, c, b, d, c});
      a = c, b = d;
    }
  }
  // A strip of paint from s0 to s1, `across` metres right of the middle.
  const auto strip = [&](double s0, double s1, double left, double right, Rgba k, double a0, double a1) {
    s0 = std::max(s0, from), s1 = std::min(s1, to);
    if (s1 - s0 < 0.3) return;
    const int n = std::max(1, static_cast<int>((s1 - s0) / kEvery));
    uint32_t a = 0, b = 0;
    for (int i = 0; i <= n; ++i) {
      const double f = static_cast<double>(i) / n;
      const Cut c = between(s0 + (s1 - s0) * f);
      const uint32_t x = put(c, left, k, a0 + (a1 - a0) * f), y = put(c, right, k, a0 + (a1 - a0) * f);
      if (i > 0) m.paint.insert(m.paint.end(), {a, b, x, b, y, x});
      a = x, b = y;
    }
  };
  // No paint where the route turns: that is the middle of a junction.
  const auto open = [&](double s0, double s1) {
    return std::any_of(gaps_.begin(), gaps_.end(), [&](double g) { return g > s0 - 11 && g < s1 + 11; });
  };
  constexpr double kPaint = 0.09;  // half as wide as it is drawn: a little more than on the road
  const auto dashes = [&](double s0, double s1, double x, double dash, double gap) {
    // Counted from the start of the route, so that they lie still while the car drives over them.
    for (double s = std::floor(s0 / (dash + gap)) * (dash + gap); s < s1; s += dash + gap)
      if (s >= s0 && s + dash <= s1 && !open(s, s + dash)) strip(s, s + dash, x - kPaint, x + kPaint, look.paint, 0.9, 0.9);
  };
  const auto line = [&](double s0, double s1, double x) {
    for (double s = s0; s < s1; s += 8)
      if (!open(s, std::min(s1, s + 8))) strip(s, std::min(s1, s + 8), x - kPaint, x + kPaint, look.paint, 0.9, 0.9);
  };
  // Stretch by stretch: where the lanes are the same.
  double s = from;
  while (s < to - 0.5) {
    const Here h = at(s + 0.25);
    double e = s + 0.5;
    while (e < to) {
      const Here g = at(e + 0.25);
      if (g.lanes != h.lanes || g.deck != h.deck || g.oneWay != h.oneWay || g.ring != h.ring || std::fabs(g.half - h.half) > 0.01) break;
      e += 2;
    }
    e = std::min(e, to);
    const int all = h.lanes > 0 ? h.lanes : h.oneWay ? 1 : 2;
    const auto x = [&](int k) { return (k - all / 2.0) * kLane; };  // the left edge of lane k
    if (h.deck) {
      const LaneHint& l = h.deck->lanes;
      const double end = std::min(e, h.deck->toM);
      for (int k = 1; k < all; ++k)
        if (k == h.ours) line(s, end, x(k));
        else dashes(s, end, x(k), 2.0, 2.5);
      // The lanes to use: a light tint of the route's colour, which comes up slowly and goes before the junction.
      for (int k = 0; k < h.ours;) {
        int n = k;
        while (n < h.ours && l.use[static_cast<size_t>(n)] == l.use[static_cast<size_t>(k)]) ++n;
        if (l.use[static_cast<size_t>(k)]) {
          const double up = std::min(35.0, (h.deck->toM - h.deck->fromM) / 2), a = h.deck->fromM, b = h.deck->toM;
          strip(a, a + up, x(k) + 0.15, x(n) - 0.15, look.use, 0, look.use.a);
          strip(a + up, b - 8, x(k) + 0.15, x(n) - 0.15, look.use, look.use.a, look.use.a);
          strip(b - 8, b, x(k) + 0.15, x(n) - 0.15, look.use, look.use.a, 0);
        }
        k = n;
      }
    } else if (!h.ring) {
      for (int k = 1; k < all; ++k) {
        if (!h.oneWay && all % 2 == 0 && k == all / 2 && all > 2) line(s, e, x(k));
        else if (!h.oneWay && all == 2) dashes(s, e, 0, 4.0, 3.0);
        else dashes(s, e, x(k), 2.0, 5.0);
      }
    }
    s = e;
  }
  // The arrows in the lanes, as on the road: long, because they are seen from low down.
  for (const LaneDeck& d : decks_) {
    if (d.toM < from || d.fromM > to) continue;
    const Here h = at(d.toM - 1);
    if (h.deck != &d) continue;
    constexpr double kLong = 6.5, kWide = 2.6;
    for (double foot = d.toM - 5 - kLong; foot > d.fromM + 4; foot -= 40) {
      if (foot < from || foot + kLong > to) continue;
      for (size_t k = 0; k < d.lanes.arrows.size(); ++k) {
        const double mid = (static_cast<double>(k) + 0.5 - h.lanes / 2.0) * kLane;
        const auto point = [&](double px, double py) { return put(between(foot + py * kLong), mid + px * kWide, look.paint, d.lanes.use[k] ? 1.0 : 0.75); };
        const auto quad = [&](double x0, double y0, double x1, double y1, double x2, double y2, double x3, double y3) {
          const uint32_t a = point(x0, y0), b = point(x1, y1), c = point(x2, y2), e4 = point(x3, y3);
          m.paint.insert(m.paint.end(), {a, b, c, a, c, e4});
        };
        const auto bar = [&](double x0, double y0, double x1, double y1, double w) {
          const double dx = x1 - x0, dy = y1 - y0, l = std::max(1e-6, std::hypot(dx, dy)), nx = -dy / l * w, ny = dx / l * w;
          quad(x0 - nx, y0 - ny, x1 - nx, y1 - ny, x1 + nx, y1 + ny, x0 + nx, y0 + ny);
        };
        const std::string follow = d.lanes.use[k] && k < d.lanes.follow.size() ? d.lanes.follow[k] : "";
        std::stringstream in(d.lanes.arrows[k]);
        bool any = false;
        const auto arrow = [&](double deg) {
          const double off = std::fabs(deg), side = deg < 0 ? -1 : 1, a = deg * kRad, w = 0.06;
          const double kneeX = off > 10 ? -side * 0.10 : 0, kneeY = off < 10 ? 0.60 : off > 100 ? 0.62 : 0.50, reach = off < 10 ? 0 : off > 100 ? 0.30 : 0.20;
          const double tx = kneeX + std::sin(a) * reach, ty = kneeY + std::cos(a) * reach, hx = std::sin(a), hy = std::cos(a);
          bar(kneeX, 0, kneeX, kneeY + (off > 10 ? w : 0), w);
          if (off > 10) bar(kneeX, kneeY, tx, ty, w);
          quad(tx - hy * 0.2, ty + hx * 0.2, tx + hy * 0.2, ty - hx * 0.2, tx + hx * 0.34, ty + hy * 0.34, tx + hx * 0.34, ty + hy * 0.34);
        };
        for (std::string a; std::getline(in, a, ';');) {
          if (a == "bus" || a == "none" || a.rfind("merge", 0) == 0 || (!follow.empty() && a != follow)) continue;
          any = true;
          arrow(turnOf(a));
        }
        if (!any && !follow.empty()) arrow(turnOf(follow));
      }
    }
  }
}

std::string writeRoads(const std::vector<RoadRun>& runs, const std::vector<double>& gaps) {
  std::string out;
  for (const RoadRun& r : runs)
    out += "R\t" + std::to_string(r.fromM) + "\t" + std::to_string(r.toM) + "\t" + std::to_string(r.lanes) + "\t" + std::to_string(r.cls) + "\t" +
           std::to_string((r.oneWay ? 1 : 0) | (r.ring ? 2 : 0) | (r.link ? 4 : 0)) + "\t" + std::to_string(r.shiftM) + "\n";
  for (const double g : gaps) out += "G\t" + std::to_string(g) + "\n";
  return out;
}

void readRoads(const std::string& text, std::vector<RoadRun>* runs, std::vector<double>* gaps) {
  runs->clear();
  gaps->clear();
  std::stringstream lines(text);
  for (std::string line; std::getline(lines, line);) {
    if (line.size() < 3 || line[1] != '\t' || (line[0] != 'R' && line[0] != 'G')) continue;
    std::stringstream in(line.substr(2));
    std::vector<double> v;
    for (std::string f; std::getline(in, f, '\t');) v.push_back(std::atof(f.c_str()));
    if (line[0] == 'G' && v.size() == 1) gaps->push_back(v[0]);
    if (line[0] != 'R' || v.size() < 5) continue;
    RoadRun r;
    r.fromM = v[0], r.toM = v[1];
    r.lanes = static_cast<int>(v[2]);
    r.cls = std::clamp(static_cast<int>(v[3]), 0, kRoadClasses - 1);
    const int f = static_cast<int>(v[4]);
    r.oneWay = f & 1, r.ring = f & 2, r.link = f & 4;
    if (v.size() > 5 && std::fabs(v[5]) < 12.0) r.shiftM = v[5];
    if (r.toM > r.fromM) runs->push_back(r);
  }
}

}  // namespace dm::map
