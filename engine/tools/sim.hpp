#pragma once
// What the simulated drives share: a road driven at people's pace, and wrong turns off a route.

#include <algorithm>
#include <cmath>
#include <fstream>
#include <random>
#include <sstream>
#include <string>
#include <vector>

#include "dm/guidance.hpp"
#include "dm/roadside.hpp"
#include "dm/routing_core.hpp"
#include "dm/trip_time.hpp"
#include "dm/way_tags.hpp"

namespace sim {

inline double pct(std::vector<double> v, double q) {
  if (v.empty()) return 0;
  std::sort(v.begin(), v.end());
  return v[std::min(v.size() - 1, static_cast<size_t>(q * static_cast<double>(v.size() - 1) + 0.5))];
}

// A road the car is driving: the points, and how fast people drive each piece.
struct Path {
  std::vector<dm::LatLon> pts;
  std::vector<double> at;
  std::vector<double> speed;  // every kCell metres, m/s; slow enough before each stop to brake for it
  static constexpr double kCell = 5;
  double mps(double m) const {
    return speed.empty() ? 10 : speed[std::min(speed.size() - 1, static_cast<size_t>(std::max(0.0, m) / kCell))];
  }
  double length() const { return at.empty() ? 0 : at.back(); }
  size_t piece(double m) const {
    const auto it = std::upper_bound(at.begin(), at.end(), m);
    return static_cast<size_t>(std::clamp<std::ptrdiff_t>(it - at.begin() - 1, 0, static_cast<std::ptrdiff_t>(at.size()) - 2));
  }
  dm::LatLon point(double m) const {
    const size_t i = piece(m);
    const double len = at[i + 1] - at[i], f = len > 0 ? std::clamp((m - at[i]) / len, 0.0, 1.0) : 0;
    return {pts[i].lat + (pts[i + 1].lat - pts[i].lat) * f, pts[i].lon + (pts[i + 1].lon - pts[i].lon) * f};
  }
  double bearing(double m) const {
    size_t i = piece(m);
    while (i + 2 < pts.size() && at[i + 1] - at[i] < 0.3) ++i;
    return dm::bearingDeg(pts[i], pts[i + 1]);
  }
};

inline Path pathOf(const dm::Route& r, const dm::WayTagsFile& ways, dm::LatLon to, const dm::Roadside* side) {
  Path p;
  p.pts = r.points;
  const dm::Guidance g = dm::buildGuidance(r, ways, to, nullptr, side);
  const auto t = dm::driveTiming(r, g);
  p.at.assign(p.pts.size(), 0);
  for (size_t i = 1; i < p.pts.size(); ++i) {
    p.at[i] = p.at[i - 1] + dm::distanceM(p.pts[i - 1], p.pts[i]);
  }
  // The time people take over each few metres, waits at lights and turns included.
  auto timeAt = [&](double m) {
    const size_t i = p.piece(m);
    const double l = p.at[i + 1] - p.at[i], f = l > 0 ? std::clamp((m - p.at[i]) / l, 0.0, 1.0) : 1;
    return t[i] + f * (t[i + 1] - t[i]);
  };
  for (double m = 0; m < p.length(); m += Path::kCell)
    p.speed.push_back(std::clamp(Path::kCell / std::max(1e-6, timeAt(std::min(m + Path::kCell, p.length())) - timeAt(m)), 0.2, 33.0));
  for (size_t i = p.speed.size(); i-- > 1;)
    p.speed[i - 1] = std::min(p.speed[i - 1], std::sqrt(p.speed[i] * p.speed[i] + 2 * 3.0 * Path::kCell));
  return p;
}

// The nearest place on a path going the car's way, between two distances along it.
inline bool placeOn(const Path& p, dm::LatLon c, double bearing, double* along, double* off, double fromM = 0, double toM = 1e12) {
  double best = 1e18;
  for (size_t i = 0; i + 1 < p.pts.size(); ++i) {
    if (p.at[i + 1] < fromM || p.at[i] > toM || p.at[i + 1] - p.at[i] < 0.05) continue;
    const auto q = dm::projectOntoSegment(c, p.pts[i], p.pts[i + 1]);
    if (q.distanceM >= best) continue;
    if (!std::isnan(bearing) && dm::bearingDiffDeg(bearing, dm::bearingDeg(p.pts[i], p.pts[i + 1])) > 60) continue;
    best = q.distanceM;
    *along = p.at[i] + q.fraction * (p.at[i + 1] - p.at[i]);
  }
  *off = best;
  return best < 1e18;
}

struct World {
  const dm::RoutingCore& core;
  const dm::WayTagsFile& ways;
  const dm::Roadside& side;
  std::ofstream* log;
};

// Another road out of a junction on the route: drives down it, then on towards somewhere else.
inline bool detour(const World& w, const dm::Route& r, const std::vector<double>& at, double afterM, double beforeM, std::mt19937& rng, Path* out,
            double* leaveM, double minDeg = 30, double maxDeg = 181) {
  std::vector<int> junctions;
  for (const auto& [i, exits] : r.exits)
    if (!exits.empty() && at[static_cast<size_t>(i)] > afterM && at[static_cast<size_t>(i)] < beforeM) junctions.push_back(i);
  std::sort(junctions.begin(), junctions.end());
  std::shuffle(junctions.begin(), junctions.end(), rng);
  int tries = 0;
  for (int i : junctions) {
    if (++tries > 40) return false;
    const auto k = static_cast<size_t>(i);
    const dm::LatLon j = r.points[k];
    for (const auto& x : r.exits.at(i)) {
      const double on = dm::bearingDeg(j, r.points[std::min(k + 1, r.points.size() - 1)]);
      const double apart = dm::bearingDiffDeg(x.bearingDeg, on);
      if (apart < minDeg || apart > maxDeg) continue;
      for (double far : {3000.0, 1500.0, 6000.0}) {
        dm::RouteOptions o;
        o.headingDeg = x.bearingDeg;
        try {
          const dm::LatLon s = dm::destination(j, x.bearingDeg, 25);
          const dm::Route b = w.core.routes(s, dm::destination(j, x.bearingDeg, far), o).front();
          if (b.metres < 600 || b.ways.empty() || b.ways.front() != x.way) continue;
          if (dm::distanceM(b.points.front(), j) > 45) continue;
          if (dm::bearingDiffDeg(dm::bearingDeg(b.points[0], b.points[1]), x.bearingDeg) > 40) continue;
          // A road joined to no other in the map (a gap in it): nobody could plan a way out.
          const size_t half = b.points.size() / 2;
          dm::RouteOptions h;
          h.headingDeg = dm::bearingDeg(b.points[half - 1], b.points[half]);
          if (w.core.routes(b.points[half], r.points.back(), h).front().startShortM > 60) continue;
          *out = pathOf(b, w.ways, b.points.back(), &w.side);
          // From the junction itself.
          const double gap = dm::distanceM(j, out->pts.front());
          if (gap > 0.5) {
            out->pts.insert(out->pts.begin(), j);
            for (double& a : out->at) a += gap;
            out->at.insert(out->at.begin(), 0);
            out->speed.insert(out->speed.begin(), static_cast<size_t>(gap / Path::kCell), 6.0);
          }
          *leaveM = at[k];
          return true;
        } catch (const std::exception&) {
        }
      }
    }
  }
  return false;
}

struct Trip {
  std::string id;
  dm::LatLon from, to;
};

// id, kind, from lat, lon, to lat, lon
inline std::vector<Trip> readTrips(const char* file) {
  std::vector<Trip> trips;
  std::ifstream in(file);
  for (std::string line; std::getline(in, line);) {
    std::stringstream ss(line);
    std::string f[6];
    for (auto& x : f) std::getline(ss, x, '\t');
    if (f[5].empty() || line[0] == '#') continue;
    trips.push_back({f[0], {std::stod(f[2]), std::stod(f[3])}, {std::stod(f[4]), std::stod(f[5])}});
  }
  return trips;
}

}  // namespace sim
