#include "dm/traffic.hpp"

#include <algorithm>
#include <cmath>
#include <limits>

#include "dm/map/camera.hpp"
#include "dm/map/mvt.hpp"
#include "dm/uk_distance.hpp"

namespace dm {
namespace {

// Distance along `route` (with cumulative metres `cum`) of the point nearest
// `p`, searching forwards from piece `from`; sets *off to how far away it is.
double project(const std::vector<LatLon>& route, const std::vector<double>& cum, LatLon p, size_t& from, double* off) {
  double best = 1e18, bestAlong = 0;
  size_t bestI = from;
  // Local flat projection is fine over a few hundred metres.
  const double kx = std::cos(p.lat * 3.14159265358979 / 180) * 111320.0, ky = 110540.0;
  for (size_t i = from; i + 1 < route.size(); ++i) {
    const double ax = (route[i].lon - p.lon) * kx, ay = (route[i].lat - p.lat) * ky;
    const double bx = (route[i + 1].lon - p.lon) * kx, by = (route[i + 1].lat - p.lat) * ky;
    const double dx = bx - ax, dy = by - ay, len2 = dx * dx + dy * dy;
    const double t = len2 > 0 ? std::clamp(-(ax * dx + ay * dy) / len2, 0.0, 1.0) : 0.0;
    const double x = ax + dx * t, y = ay + dy * t, d = std::sqrt(x * x + y * y);
    if (d < best) {
      best = d;
      bestI = i;
      bestAlong = cum[i] + (cum[i + 1] - cum[i]) * t;
    }
    // Far past the best match already: stop.
    if (best < 30 && cum[i] - bestAlong > 2000) break;
  }
  from = bestI;
  *off = best;
  return bestAlong;
}

}  // namespace

int trafficLevel(int magnitude, double speedKmh, bool closed) {
  if (closed) return 3;
  if (magnitude >= 3) return 2;
  if (speedKmh >= 0 && speedKmh < 12) return 2;
  return 1;
}

std::vector<TrafficStretch> layTraffic(const std::vector<LatLon>& route, const std::vector<LatLon>& theirs,
                                       const std::vector<TrafficPiece>& pieces, double maxOffM) {
  std::vector<TrafficStretch> out;
  if (route.size() < 2 || theirs.empty()) return out;
  std::vector<double> cum(route.size(), 0.0);
  for (size_t i = 1; i < route.size(); ++i) cum[i] = cum[i - 1] + distanceM(route[i - 1], route[i]);
  std::vector<TrafficPiece> sorted = pieces;
  std::sort(sorted.begin(), sorted.end(), [](const auto& a, const auto& b) { return a.startPoint < b.startPoint; });
  size_t cursor = 0;
  for (const auto& p : sorted) {
    if (p.startPoint < 0 || p.endPoint >= static_cast<int>(theirs.size()) || p.endPoint <= p.startPoint) continue;
    double off1, off2;
    size_t c = cursor;
    const double a = project(route, cum, theirs[static_cast<size_t>(p.startPoint)], c, &off1);
    const size_t afterStart = c;
    const double b = project(route, cum, theirs[static_cast<size_t>(p.endPoint)], c, &off2);
    if (off1 > maxOffM || off2 > maxOffM || b <= a) continue;
    cursor = afterStart;
    out.push_back({a, b, p.level, p.delayS});
  }
  return out;
}

RouteDelays layDelays(const std::vector<LatLon>& route, const std::vector<LatLon>& theirs, const std::vector<TrafficPiece>& pieces,
                      double totalS, double alongM) {
  RouteDelays out;
  out.restFromM = alongM;
  double known = 0.0;
  for (auto& s : layTraffic(route, theirs, pieces)) {
    if (!(s.delayS > 0.0) || !std::isfinite(s.delayS)) continue;
    known += s.delayS;
    out.queues.push_back(s);
  }
  if (!std::isfinite(totalS) || totalS < 0.0) totalS = 0.0;
  // Pieces that overlap, or one the total leaves out: the total is what counts.
  if (known > totalS && known > 0.0)
    for (auto& q : out.queues) q.delayS *= totalS / known;
  out.restS = std::max(0.0, totalS - known);
  return out;
}

double RouteDelays::aheadS(double alongM, double lengthM) const {
  double s = 0.0;
  for (const auto& q : queues) {
    const double len = q.toM - q.fromM;
    s += q.delayS * (alongM <= q.fromM ? 1.0 : len > 0.0 ? std::clamp((q.toM - alongM) / len, 0.0, 1.0) : 0.0);
  }
  const double road = lengthM - restFromM;
  if (restS > 0.0 && road > 0.0) s += restS * std::clamp((lengthM - alongM) / road, 0.0, 1.0);
  return s;
}

// ---------------------------------------------------------------- roads around the car

int flowLevel(double relative, bool closed) {
  if (closed) return 3;
  if (!(relative >= 0.0) || relative > 1.5) return 0;  // not known
  // Town roads run at 70-90% of their clear speed all day: that is not a problem to colour.
  if (relative < 0.35) return 2;
  return relative < 0.65 ? 1 : 0;
}

std::vector<FlowLine> readFlowTile(std::string bytes, int z, int x, int y) {
  std::vector<FlowLine> out;
  if (bytes.empty()) return out;
  const map::Tile tile = map::decodeTile(std::move(bytes));
  const double n = static_cast<double>(1 << z);
  for (const auto& layer : tile.layers) {
    const double ext = std::max<uint32_t>(layer.extent, 1);
    for (const auto& f : layer.features) {
      if (f.type != map::Feature::Geom::Line) continue;
      const map::Value v = f.get("traffic_level"), c = f.get("road_closure");
      const bool closed = f.flag("road_closure") || c.str == "true";
      const int level = flowLevel(v.type == map::Value::Type::Number ? v.num : -1.0, closed);
      if (level == 0) continue;
      for (const auto& line : f.lines) {
        if (line.size() < 2) continue;
        FlowLine l;
        l.level = level;
        l.oneSide = f.is("traffic_road_coverage", "one_side");
        for (const auto& p : line) {
          const double mx = (x + p.x / ext) / n, my = (y + p.y / ext) / n;
          l.points.push_back({std::atan(std::sinh(3.14159265358979 * (1 - 2 * my))) * 180 / 3.14159265358979, mx * 360 - 180});
        }
        out.push_back(std::move(l));
      }
    }
  }
  return out;
}

std::vector<TileId> flowTilesAround(LatLon at) {
  constexpr int z = 13;  // about 1.8 miles wide in the UK
  const int n = 1 << z;
  const int cx = static_cast<int>(map::Camera::mercX(at.lon) * n), cy = static_cast<int>(map::Camera::mercY(at.lat) * n);
  std::vector<TileId> out{{z, cx, cy}};  // the car's own first
  for (int dy = -1; dy <= 1; ++dy)
    for (int dx = -1; dx <= 1; ++dx)
      if (dx || dy) out.push_back({z, cx + dx, cy + dy});
  return out;
}

// ---------------------------------------------------------------- lines on the route

namespace {
constexpr double kCell = 0.002;  // degrees: about 220 x 140 m
int64_t cellKey(int64_t a, int64_t b) { return a * 1000003 + b; }
int64_t cellLat(double v) { return static_cast<int64_t>(std::floor(v / kCell)); }
}  // namespace

LineOnRoute::LineOnRoute(const std::vector<LatLon>& route) : route_(route), cum_(route.size(), 0.0) {
  for (size_t i = 1; i < route_.size(); ++i) {
    const double d = distanceM(route_[i - 1], route_[i]);
    cum_[i] = cum_[i - 1] + d;
    // A long straight piece goes into every square it passes.
    const int steps = std::max(1, static_cast<int>(std::ceil(d / 100.0)));
    int64_t last = std::numeric_limits<int64_t>::min();
    for (int k = 0; k <= steps; ++k) {
      const double f = static_cast<double>(k) / steps;
      const int64_t key = cellKey(cellLat(route_[i - 1].lat + (route_[i].lat - route_[i - 1].lat) * f),
                                  cellLat(route_[i - 1].lon + (route_[i].lon - route_[i - 1].lon) * f));
      if (key != last) cells_[key].push_back(static_cast<int>(i - 1));
      last = key;
    }
  }
}

bool LineOnRoute::nearest(LatLon p, double bearing, double expect, double maxOffM, Hit* out) const {
  double best = 1e18;
  for (int64_t dy = -1; dy <= 1; ++dy)
    for (int64_t dx = -1; dx <= 1; ++dx) {
      const auto it = cells_.find(cellKey(cellLat(p.lat) + dy, cellLat(p.lon) + dx));
      if (it == cells_.end()) continue;
      for (int i : it->second) {
        const auto k = static_cast<size_t>(i);
        if (cum_[k + 1] - cum_[k] < 0.01) continue;
        const auto q = projectOntoSegment(p, route_[k], route_[k + 1]);
        if (q.distanceM > maxOffM) continue;
        if (!std::isnan(bearing) && bearingDiffDeg(bearing, bearingDeg(route_[k], route_[k + 1])) > 40.0) continue;
        const double along = cum_[k] + (cum_[k + 1] - cum_[k]) * q.fraction;
        // A route can pass the same place twice: stay near where the line was.
        const double score = q.distanceM + (std::isnan(expect) ? 0.0 : std::min(50.0, std::fabs(along - expect) * 0.1));
        if (score < best) {
          best = score;
          *out = {along, q.distanceM};
        }
      }
    }
  return best < 1e18;
}

bool LineOnRoute::lay(const std::vector<LatLon>& line, double* fromM, double* toM, double maxOffM) const {
  if (route_.size() < 2 || line.empty()) return false;
  Hit h;
  double length = 0;
  for (size_t i = 1; i < line.size(); ++i) length += distanceM(line[i - 1], line[i]);
  if (length < 1.0) {
    if (!nearest(line.front(), std::nan(""), std::nan(""), maxOffM, &h)) return false;
    *fromM = *toM = h.along;
    return true;
  }
  // Samples along the line; the longest unbroken run of them on the route is the answer.
  const double step = std::clamp(length / 4, 2.0, 25.0);
  double bestFrom = 0, bestTo = -1, from = 0, to = -1, missed = 0;
  bool open = false;
  auto close = [&] {
    if (open && to - from > bestTo - bestFrom) {
      bestFrom = from;
      bestTo = to;
    }
    open = false;
  };
  for (size_t i = 1; i < line.size(); ++i) {
    const double d = distanceM(line[i - 1], line[i]);
    if (d < 0.05) continue;
    const double b = bearingDeg(line[i - 1], line[i]);
    const int n = std::max(1, static_cast<int>(std::ceil(d / step)));
    for (int k = i == 1 ? 0 : 1; k <= n; ++k) {
      const double f = static_cast<double>(k) / n;
      const LatLon p{line[i - 1].lat + (line[i].lat - line[i - 1].lat) * f, line[i - 1].lon + (line[i].lon - line[i - 1].lon) * f};
      if (!nearest(p, b, open ? to + d / n + missed : std::nan(""), maxOffM, &h)) {
        missed += d / n;
        if (missed > 100.0) close();
        continue;
      }
      // Jumped to another part of the route, or going backwards along it: a new run.
      if (open && (h.along < to - 15.0 || h.along > to + d / n + missed + 60.0)) close();
      if (!open) {
        open = true;
        from = to = h.along;
      }
      to = std::max(to, h.along);
      missed = 0;
    }
  }
  close();
  // A line that only touches the route (a side road, a road we leave) is not on it.
  if (bestTo - bestFrom < std::min(100.0, length * 0.6)) return false;
  *fromM = bestFrom;
  *toM = bestTo;
  return true;
}

double LineOnRoute::offRouteM(const std::vector<LatLon>& line, double maxOffM) const {
  double off = 0;
  Hit h;
  for (size_t i = 1; i < line.size(); ++i) {
    const double d = distanceM(line[i - 1], line[i]);
    if (d < 0.05) continue;
    const double b = bearingDeg(line[i - 1], line[i]);
    const int n = std::max(1, static_cast<int>(std::ceil(d / 25.0)));
    for (int k = 0; k < n; ++k) {
      const double f = (k + 0.5) / n;
      const LatLon p{line[i - 1].lat + (line[i].lat - line[i - 1].lat) * f, line[i - 1].lon + (line[i].lon - line[i - 1].lon) * f};
      if (!nearest(p, b, std::nan(""), maxOffM, &h)) off += d / n;
    }
  }
  return off;
}

// ---------------------------------------------------------------- trouble when choosing a route

std::vector<LiveLine> liveLines(const std::vector<Incident>& incidents) {
  std::vector<LiveLine> out;
  for (const auto& i : incidents) {
    LiveLine l{i.points, std::max(0.0, i.delayS), false};
    switch (incidentKind(i.category)) {
      case IncidentKind::Closed: l.closed = true; break;
      case IncidentKind::Flood: l.delayS = std::max(l.delayS, 600.0); break;  // worth a detour even if it is moving
      default: break;
    }
    if (l.closed || l.delayS > 0) out.push_back(std::move(l));
  }
  return out;
}

std::vector<Box> tripBoxes(const std::vector<LatLon>& route) {
  constexpr double kSideM = 50000.0, kRoundM = 5000.0, kDegM = 111195.0;
  constexpr size_t kMost = 8;
  std::vector<Box> out;
  Box b;
  auto finish = [&] {
    if (b.north < b.south) return;
    const double lat = kRoundM / kDegM, lon = lat / std::cos((b.south + b.north) / 2 * 3.14159265358979 / 180);
    out.push_back({b.south - lat, b.west - lon, b.north + lat, b.east + lon});
    b = Box{};
  };
  for (const LatLon& p : route) {
    const Box n{std::min(b.south, p.lat), std::min(b.west, p.lon), std::max(b.north, p.lat), std::max(b.east, p.lon)};
    const double w = (n.east - n.west) * kDegM * std::cos(p.lat * 3.14159265358979 / 180), h = (n.north - n.south) * kDegM;
    if (w > kSideM || h > kSideM) {
      finish();
      if (out.size() >= kMost) return out;
      b = {p.lat, p.lon, p.lat, p.lon};
    } else {
      b = n;
    }
  }
  finish();
  return out;
}

// ---------------------------------------------------------------- what is causing it

IncidentKind incidentKind(int category) {
  switch (category) {
    case 1: return IncidentKind::Crash;
    case 2: return IncidentKind::Fog;
    case 3: return IncidentKind::Danger;
    case 5: return IncidentKind::Ice;
    case 6: return IncidentKind::Queue;
    case 7: return IncidentKind::LaneClosed;
    case 8: return IncidentKind::Closed;
    case 9: return IncidentKind::Roadworks;
    case 11: return IncidentKind::Flood;
    case 14: return IncidentKind::BrokenDown;
    default: return IncidentKind::None;
  }
}

std::vector<RouteIncident> layIncidents(const std::vector<LatLon>& route, const std::vector<Incident>& incidents) {
  constexpr double kWorthS = 120.0;  // a queue or roadworks costing less is not worth a warning
  constexpr double kReachM = 500.0;  // a queue this close behind something is the queue for it
  std::vector<RouteIncident> causes, queues;
  if (route.size() < 2) return causes;
  const LineOnRoute on(route);
  for (const auto& i : incidents) {
    RouteIncident r;
    r.kind = incidentKind(i.category);
    if (r.kind == IncidentKind::None || !on.lay(i.points, &r.fromM, &r.toM)) continue;
    double length = 0;
    for (size_t k = 1; k < i.points.size(); ++k) length += distanceM(i.points[k - 1], i.points[k]);
    // Only the part of the delay on our route.
    r.delayS = std::max(0.0, i.delayS) * (length > 1.0 ? std::clamp((r.toM - r.fromM) / length, 0.0, 1.0) : 1.0);
    (r.kind == IncidentKind::Queue ? queues : causes).push_back(r);
  }
  auto byPlace = [](const RouteIncident& a, const RouteIncident& b) { return a.fromM < b.fromM; };
  std::sort(queues.begin(), queues.end(), byPlace);
  // One jam often comes in several pieces: join them.
  std::vector<RouteIncident> joined;
  for (const auto& q : queues) {
    if (!joined.empty() && q.fromM <= joined.back().toM + 300.0) {
      joined.back().toM = std::max(joined.back().toM, q.toM);
      joined.back().delayS += q.delayS;
    } else {
      joined.push_back(q);
    }
  }
  std::sort(causes.begin(), causes.end(), [&](const auto& a, const auto& b) {
    return a.kind != b.kind ? a.kind < b.kind : byPlace(a, b);
  });
  std::vector<RouteIncident> out;
  for (auto c : causes) {  // most serious first
    // The same trouble reported twice, or roadworks where the crash is: keep the first.
    if (std::any_of(out.begin(), out.end(), [&](const auto& o) { return c.fromM <= o.toM + 300.0 && c.toM >= o.fromM - 300.0; }))
      continue;
    for (auto q = joined.begin(); q != joined.end();) {
      if (q->delayS >= 60.0 && q->fromM <= c.toM + 100.0 && q->toM >= c.fromM - kReachM) {
        c.queue = true;
        c.fromM = std::min(c.fromM, q->fromM);
        c.toM = std::max(c.toM, q->toM);
        c.delayS = std::max(c.delayS, q->delayS);
        q = joined.erase(q);
      } else {
        ++q;
      }
    }
    if (c.kind == IncidentKind::Roadworks && c.delayS < kWorthS) continue;
    out.push_back(c);
  }
  for (auto q : joined) {
    if (q.delayS < kWorthS) continue;
    q.queue = true;
    out.push_back(q);
  }
  std::sort(out.begin(), out.end(), byPlace);
  return out;
}

namespace {
const char* plainName(IncidentKind k) {
  switch (k) {
    case IncidentKind::Closed: return "Road closed";
    case IncidentKind::Crash: return "Crash";
    case IncidentKind::BrokenDown: return "Breakdown";
    case IncidentKind::LaneClosed: return "Lane closed";
    case IncidentKind::Flood: return "Flooding";
    case IncidentKind::Ice: return "Ice";
    case IncidentKind::Danger: return "Hazard";
    case IncidentKind::Fog: return "Fog";
    case IncidentKind::Roadworks: return "Roadworks";
    default: return "Queue";
  }
}
const char* because(IncidentKind k) {
  switch (k) {
    case IncidentKind::Closed: return "a closed road";
    case IncidentKind::Crash: return "a crash";
    case IncidentKind::BrokenDown: return "a breakdown";
    case IncidentKind::LaneClosed: return "a closed lane";
    case IncidentKind::Flood: return "flooding";
    case IncidentKind::Ice: return "ice";
    case IncidentKind::Danger: return "a hazard";
    case IncidentKind::Fog: return "fog";
    default: return "roadworks";
  }
}
}  // namespace

std::string incidentTitle(const RouteIncident& i) {
  std::string name = plainName(i.kind);
  // A closed road is the thing to know, queue or not.
  if (!i.queue || i.kind == IncidentKind::Queue || i.kind == IncidentKind::Closed) return name;
  name[0] = static_cast<char>(name[0] - 'A' + 'a');
  return "Queue: " + name;
}

std::string incidentSpoken(const RouteIncident& i, double inM) {
  // Just under a mile is "1 mile" to a driver, not "1,750 yards".
  const std::string in = " in " + ukSpokenDistance(inM > 0.9 * kMetresPerMile && inM < kMetresPerMile ? kMetresPerMile : inM);
  std::string s = i.queue && i.kind != IncidentKind::Queue && i.kind != IncidentKind::Closed
                      ? "Queue" + in + ", because of " + because(i.kind)
                      : plainName(i.kind) + in;
  const long minutes = std::lround(i.delayS / 60.0);
  if (minutes >= 1) s += ", about " + std::to_string(minutes) + (minutes == 1 ? " minute" : " minutes") + " delay";
  return s;
}

}  // namespace dm
