#include "dm/traffic.hpp"

#include <algorithm>
#include <cmath>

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
  if (closed || magnitude >= 3) return 2;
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
    out.push_back({a, b, p.level});
  }
  return out;
}

}  // namespace dm
