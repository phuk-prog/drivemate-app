// Walks from car parks and beside roads to places near by, on the real files.
//   dm_walk_eval uk.dmcore uk-walk.dmwalk [uk.dmcore.ways] [LAT LON LAT LON]
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <random>

#include "dm/walking.hpp"

int main(int argc, char** argv) {
  if (argc < 3) return 2;
  const auto core = dm::RoutingCore::open(argv[1]);
  const auto walk = dm::WalkPaths::open(argv[2]);
  if (!walk) return 2;
  const auto tags = argc > 3 && argv[3][0] != '-' ? dm::WayTagsFile::open(argv[3]) : nullptr;
  dm::WalkRoute r;
  if (argc > 7) {
    if (!walk->route(*core, tags.get(), {std::atof(argv[4]), std::atof(argv[5])}, {std::atof(argv[6]), std::atof(argv[7])}, &r)) return std::puts("no way"), 1;
    std::printf("%.0f m, %.0f min, off by %.0f and %.0f m\n", r.metres, r.seconds / 60, r.startShortM, r.endShortM);
    for (const auto& s : r.steps) std::printf("%5.0f  %s\n", s.atM, s.text.c_str());
    return 0;
  }
  std::mt19937_64 rng(7);
  int tried = 0, none = 0, motorway = 0;
  double detour = 0;
  std::vector<double> ms;
  while (tried < 1000) {
    dm::LatLon a;
    if (!core->roadPoint(static_cast<int64_t>(rng() % static_cast<uint64_t>(core->segmentCount())), &a)) continue;
    const dm::LatLon b = dm::destination(a, static_cast<double>(rng() % 360), 100.0 + static_cast<double>(rng() % 900));
    ++tried;
    const auto t = std::chrono::steady_clock::now();
    const bool found = walk->route(*core, tags.get(), a, b, &r);
    ms.push_back(std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t).count());
    if (!found) {
      ++none;
      continue;
    }
    detour += (r.metres + r.startShortM + r.endShortM) / std::max(1.0, dm::distanceM(a, b));
    // No part of it is along a motorway: none within 3 m of the middle of a stretch that goes its way.
    for (size_t i = 1; i < r.points.size(); ++i) {
      if (dm::distanceM(r.points[i - 1], r.points[i]) < 30) continue;
      const dm::LatLon m{(r.points[i - 1].lat + r.points[i].lat) / 2, (r.points[i - 1].lon + r.points[i].lon) / 2};
      for (const auto& on : core->roadsAt(m, 3.0)) {
        dm::RoutingCore::SegmentInfo s;
        if (!core->segment(on.state / 2, &s) || (s.avoid & 1) == 0) continue;
        const double turn = dm::bearingDiffDeg(on.bearingDeg, dm::bearingDeg(r.points[i - 1], r.points[i]));
        if (turn < 20 || turn > 160) ++motorway, std::printf("along a motorway: %.5f,%.5f\n", m.lat, m.lon);
      }
    }
  }
  std::sort(ms.begin(), ms.end());
  std::printf("%d walks of 100 to 1000 m: %d without a way, %.2f times the straight line; %.0f ms in the middle, 95%% within %.0f, slowest %.0f; along a motorway: %d\n", tried, none,
              detour / std::max(1, tried - none), ms[ms.size() / 2], ms[ms.size() * 95 / 100], ms.back(), motorway);
  return motorway ? 1 : 0;
}
