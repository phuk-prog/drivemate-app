#include <algorithm>
#include <cmath>
#include <limits>

#include "dm/guidance.hpp"

namespace dm {
namespace {

constexpr double kBesideM = 45.0;               // no further from the road than this: it has to be seen
constexpr double kFirstM = 90.0, kLastM = 12.0;  // before the turn
constexpr double kAlikeM = 300.0;               // no other of its kind on the way for so far before it

// How far beside the route a place is, and how far along, between two points of the route.
struct Beside {
  double offM = std::numeric_limits<double>::max(), atM = 0;
};
Beside beside(const Route& r, const Guidance& g, double fromM, double toM, LatLon p) {
  Beside best;
  const double kx = 111195.0 * std::cos(p.lat * 3.14159265358979323846 / 180), ky = 111195.0;
  auto i = static_cast<size_t>(std::lower_bound(g.pointAtM.begin(), g.pointAtM.end(), fromM) - g.pointAtM.begin());
  for (i = i > 0 ? i - 1 : 0; i + 1 < r.points.size() && i + 1 < g.pointAtM.size() && g.pointAtM[i] <= toM; ++i) {
    const double ax = (r.points[i].lon - p.lon) * kx, ay = (r.points[i].lat - p.lat) * ky, dx = (r.points[i + 1].lon - r.points[i].lon) * kx, dy = (r.points[i + 1].lat - r.points[i].lat) * ky;
    const double l2 = dx * dx + dy * dy, t = l2 > 0 ? std::clamp(-(ax * dx + ay * dy) / l2, 0.0, 1.0) : 0.0;
    const double off = std::hypot(ax + dx * t, ay + dy * t);
    if (off < best.offM) best = {off, g.pointAtM[i] + (g.pointAtM[i + 1] - g.pointAtM[i]) * t};
  }
  return best;
}

}  // namespace

void setLandmarks(const Route& route, Guidance& g, const std::vector<Landmark>& all, const std::vector<std::string>& words) {
  double before = 0;  // where the last instruction was done
  for (Step& s : g.steps) {
    s.landmark.clear();
    const double from = before;
    before = std::max(s.atM, s.leaveAtM);
    if (s.type != Maneuver::Left && s.type != Maneuver::Right && s.type != Maneuver::SharpLeft && s.type != Maneuver::SharpRight) continue;
    if (s.atLights) continue;  // the better sign
    // Past here a side road would be the first turn after the landmark, and the driver might take it.
    double clearM = std::max(s.atM - kFirstM, from);
    for (const auto& [i, exits] : route.exits)
      if (!exits.empty() && i >= 0 && static_cast<size_t>(i) < g.pointAtM.size())
        if (const double at = g.pointAtM[static_cast<size_t>(i)]; at < s.atM - 5.0) clearM = std::max(clearM, at);
    // Of each kind: how many there are on the way in, or round the corner, and the one that will do.
    std::vector<int> seen(words.size(), 0);
    std::vector<double> good(words.size(), -1.0);
    for (const Landmark& l : all) {
      if (l.kind < 0 || static_cast<size_t>(l.kind) >= words.size() || distanceM(l.pos, route.points[static_cast<size_t>(s.point)]) > kAlikeM + kBesideM) continue;
      const Beside b = beside(route, g, s.atM - kAlikeM, s.atM + 60.0, l.pos);
      if (b.offM > 2 * kBesideM) continue;
      const auto k = static_cast<size_t>(l.kind);
      ++seen[k];
      if (b.offM <= kBesideM && b.atM > clearM + 5.0 && b.atM <= s.atM - kLastM) good[k] = b.atM;
    }
    // The nearest to the turn.
    double best = -1.0;
    for (size_t k = 0; k < words.size(); ++k)
      if (seen[k] == 1 && good[k] > best) best = good[k], s.landmark = words[k];
  }
}

}  // namespace dm
