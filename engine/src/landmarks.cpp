#include <algorithm>
#include <cmath>
#include <limits>

#include "dm/guidance.hpp"

namespace dm {
namespace {

constexpr double kBesideM = 45.0;               // no further from the road than this: it has to be seen
constexpr double kFirstM = 90.0, kLastM = 12.0;  // before the turn
constexpr double kAlikeM = 300.0;               // no other of its kind on the way for so far before the turn

// How far beside the route a place is, and how far along, between two points of the route.
struct Beside {
  double offM = std::numeric_limits<double>::max(), atM = 0;
  bool right = false;
};
Beside beside(const Route& r, const Guidance& g, double fromM, double toM, LatLon p) {
  Beside best;
  const double kx = 111195.0 * std::cos(p.lat * 3.14159265358979323846 / 180), ky = 111195.0;
  auto i = static_cast<size_t>(std::lower_bound(g.pointAtM.begin(), g.pointAtM.end(), fromM) - g.pointAtM.begin());
  for (i = i > 0 ? i - 1 : 0; i + 1 < r.points.size() && i + 1 < g.pointAtM.size() && g.pointAtM[i] <= toM; ++i) {
    const double ax = (r.points[i].lon - p.lon) * kx, ay = (r.points[i].lat - p.lat) * ky, dx = (r.points[i + 1].lon - r.points[i].lon) * kx, dy = (r.points[i + 1].lat - r.points[i].lat) * ky;
    const double l2 = dx * dx + dy * dy, t = l2 > 0 ? std::clamp(-(ax * dx + ay * dy) / l2, 0.0, 1.0) : 0.0;
    const double off = std::hypot(ax + dx * t, ay + dy * t);
    if (off < best.offM) best = {off, g.pointAtM[i] + (g.pointAtM[i + 1] - g.pointAtM[i]) * t, ax * dy - ay * dx < 0};
  }
  return best;
}

}  // namespace

namespace {

bool plainTurn(const Step& s) { return s.type == Maneuver::Left || s.type == Maneuver::Right || s.type == Maneuver::SharpLeft || s.type == Maneuver::SharpRight; }

// Whether another road leaves the route between two places on it.
bool roadBetween(const Route& route, const Guidance& g, double fromM, double toM) {
  return std::any_of(route.exits.begin(), route.exits.end(), [&](const auto& e) {
    if (e.second.empty() || e.first < 0 || static_cast<size_t>(e.first) >= g.pointAtM.size()) return false;
    const double at = g.pointAtM[static_cast<size_t>(e.first)];
    return at > fromM && at < toM;
  });
}

}  // namespace

void afterTheLights(const Route& route, Guidance& g) {
  constexpr double kSameM = 45.0;     // one junction or crossing, though its lights are mapped one by one
  constexpr double kJunctionM = 30.0;  // the roads of the junction that the lights are for
  constexpr double kNearM = 50.0, kFarM = 220.0;
  constexpr double kSaidFromM = 560.0;  // it may be said from here on (Navigator::spoken): no other lights until then
  std::vector<double> lights = g.signalsAtM, rails;
  for (const RoadProp& p : g.props)
    if (p.kind == RoadProp::SignalCrossing) lights.push_back(p.atM);
  for (const Roadside::Passed& p : g.spots)
    if (p.kind == Roadside::Spot::Crossing) rails.push_back(p.atM);
  const auto merge = [](std::vector<double>& v) {
    std::sort(v.begin(), v.end());
    std::vector<double> out;
    for (const double at : v) {
      if (!out.empty() && at - out.back() < kSameM) out.back() = at;  // the last of them
      else out.push_back(at);
    }
    v = std::move(out);
  };
  merge(lights);
  merge(rails);
  double before = 0;
  for (Step& s : g.steps) {
    const double from = before;
    before = std::max(s.atM, s.leaveAtM);
    if (!plainTurn(s) || s.atLights) continue;
    const auto only = [&](const std::vector<double>& all) {
      double found = -1.0;
      for (const double at : all) {
        if (at < s.atM - kSaidFromM || at > before + 10.0) continue;
        if (found >= 0) return -1.0;  // two of them: which is meant?
        found = at;
      }
      const bool good = found > from + 5.0 && found >= s.atM - kFarM && found <= s.atM - kNearM && !roadBetween(route, g, found + kJunctionM, s.atM - 5.0);
      return good ? found : -1.0;
    };
    if (const double at = only(lights); at >= 0) s.landmark = "traffic lights", s.landmarkAtM = at;
    else if (const double rail = only(rails); rail >= 0) s.landmark = "level crossing", s.landmarkAtM = rail;
  }
}

void setLandmarks(const Route& route, Guidance& g, const std::vector<Landmark>& all, const std::vector<std::string>& words) {
  double before = 0;  // where the last instruction was done
  for (Step& s : g.steps) {
    const double from = before;
    before = std::max(s.atM, s.leaveAtM);
    if (!plainTurn(s) || s.atLights || !s.landmark.empty()) continue;  // lights are the better sign
    // Past here a side road would be the first turn after the landmark, and the driver might take it.
    double clearM = std::max(s.atM - kFirstM, from);
    for (const auto& [i, exits] : route.exits)
      if (!exits.empty() && i >= 0 && static_cast<size_t>(i) < g.pointAtM.size())
        if (const double at = g.pointAtM[static_cast<size_t>(i)]; at < s.atM - 5.0) clearM = std::max(clearM, at);
    // Of each kind: how many there are on the way in, or round the corner, and the one that will do.
    std::vector<int> seen(words.size(), 0);
    std::vector<double> good(words.size(), -1.0), side(words.size(), 0.0);
    for (const Landmark& l : all) {
      if (l.kind < 0 || static_cast<size_t>(l.kind) >= words.size() || distanceM(l.pos, route.points[static_cast<size_t>(s.point)]) > kAlikeM + kBesideM) continue;
      const Beside b = beside(route, g, s.atM - kAlikeM, s.atM + 60.0, l.pos);
      if (b.offM > 2 * kBesideM) continue;
      const auto k = static_cast<size_t>(l.kind);
      ++seen[k];
      if (b.offM <= kBesideM && b.atM > clearM + 5.0 && b.atM <= s.atM - kLastM) good[k] = b.atM, side[k] = b.right ? b.offM : -b.offM;
    }
    // The nearest to the turn.
    double best = -1.0;
    for (size_t k = 0; k < words.size(); ++k)
      if (seen[k] == 1 && good[k] > best) best = good[k], s.landmark = words[k], s.landmarkAtM = best, s.landmarkOffM = side[k];
  }
}

}  // namespace dm
