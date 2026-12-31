// Average-speed sections and lower limits ahead.
#include <algorithm>
#include <cmath>

#include "dm/guidance.hpp"

namespace dm {

void SavedSection::match(const Route& route, const Guidance& g) {
  start = end = -1;
  if (distanceM(from, to) < 100.0) return;
  auto locate = [&](LatLon pin) {
    double best = 25.0, at = -1.0;
    for (size_t i = 1; i < route.points.size(); ++i) {
      const auto hit = projectOntoSegment(pin, route.points[i - 1], route.points[i]);
      if (hit.distanceM >= 25.0) continue;
      const double along = g.pointAtM[i - 1] + hit.fraction * (g.pointAtM[i] - g.pointAtM[i - 1]);
      if (at >= 0 && std::fabs(at - along) > 75.0) return -1.0;  // repeated pass
      if (hit.distanceM < best) {
        best = hit.distanceM;
        at = along;
      }
    }
    return at;
  };
  const double a = locate(from), b = locate(to);
  if (a < 0 || b - a < 100 || b - a > 3 * distanceM(from, to)) return;
  start = a;
  end = b;
}

int steadyLimitMph(const Guidance& g, double start, double end) {
  int limit = -1;
  for (size_t i = 0; i < g.pieces.size() && i + 1 < g.pointAtM.size(); ++i) {
    if (g.pointAtM[i + 1] <= start + 1.0 || g.pointAtM[i] >= end - 1.0) continue;
    const int here = g.pieces[i].speedLimitMph;
    if (here <= 0 || (limit > 0 && here != limit)) return 0;
    limit = here;
  }
  return std::max(limit, 0);
}

SectionSpan sectionAt(const Guidance& g, double alongM) {
  const size_t n = std::min(g.pieces.size(), g.pointAtM.size() - (g.pointAtM.empty() ? 0 : 1));
  if (n == 0) return {};
  const auto it = std::upper_bound(g.pointAtM.begin(), g.pointAtM.begin() + static_cast<std::ptrdiff_t>(n), alongM);
  const size_t at = it == g.pointAtM.begin() ? 0 : static_cast<size_t>(it - g.pointAtM.begin()) - 1;
  if (!g.pieces[at].averageZone) return {};
  size_t a = at, b = at;
  // One corridor of several cameras is one section, also when the map leaves a few yards out at a camera.
  const double seam = 60.0;
  for (size_t i = at; i-- > 0 && g.pointAtM[a] - g.pointAtM[i + 1] < seam;) if (g.pieces[i].averageZone) a = i;
  for (size_t i = at + 1; i < n && g.pointAtM[i] - g.pointAtM[b + 1] < seam; ++i) if (g.pieces[i].averageZone) b = i;
  return {g.pointAtM[a], g.pointAtM[b + 1], steadyLimitMph(g, g.pointAtM[a], g.pointAtM[b + 1])};
}

double SectionAverage::sample(bool inside, double along, double time, bool fix, double zoneStartM) {
  if (!inside || !std::isfinite(along) || !std::isfinite(time)) return stop(), 0;
  if (!fix) {  // a guessed place proves nothing: wait for the next fix
    waiting = active;
    return 0;
  }
  const bool jumped = active && (time < previousT || along < previousM - 15 || along - previousM > 60 * (time - previousT) + 150);
  const bool other = active && std::fabs(zoneStartM - zoneM) > 150;
  if (!active || jumped || other) {
    // Joined at its start: at most a couple of seconds past it. A route that begins inside a section does not count.
    whole = !jumped && zoneStartM > 20 && along - zoneStartM < 80;
    active = true;
    startM = along;
    startT = time;
    zoneM = zoneStartM;
  }
  waiting = false;
  previousM = along;
  previousT = time;
  if (time - startT < 3 || along - startM < 15) return 0;
  return (along - startM) / (time - startT) / kMpsPerMph;
}

int lowerLimitAhead(const Guidance& g, size_t piece, double alongM, double& distanceM, double reachM) {
  distanceM = 0;
  const int current = g.pieces.at(piece).speedLimitMph;
  for (size_t i = piece + 1; i < g.pieces.size(); ++i) {
    const double gap = g.pointAtM.at(i) - alongM;
    if (gap > reachM) break;
    const int next = g.pieces[i].speedLimitMph;
    if (next == current) continue;
    if (gap <= 0 || next <= 0 || next > current) break;
    distanceM = gap;
    return next;
  }
  return 0;
}

}  // namespace dm
