// wrong_way_eval CORE WAYS SOUTH WEST NORTH EAST
//
// Every one-way road of an area, longer than 200 m, driven both ways by a car with a phone's GPS (4 m), and properly once more with the GPS
// 25 m off towards the other side: from the start of the drive, from half way, and while turning in from a side road. How often WrongWay
// warns, and how soon; properly driven it must never. The car turns in from the side but for the drives that begin on the road.

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <random>
#include <string>
#include <vector>

#include "dm/gps_filter.hpp"
#include "dm/route_matcher.hpp"
#include "dm/routing_core.hpp"
#include "dm/way_tags.hpp"
#include "dm/wrong_way.hpp"

int main(int argc, char** argv) {
  if (argc < 7) return std::fprintf(stderr, "usage: see the top of wrong_way_eval.cpp\n"), 2;
  const auto core = dm::RoutingCore::open(argv[1]);
  const auto ways = dm::WayTagsFile::open(argv[2]);
  const double south = std::atof(argv[3]), west = std::atof(argv[4]), north = std::atof(argv[5]), east = std::atof(argv[6]);
  struct Count {
    int roads = 0, warned = 0, falseGood = 0, falseSlid = 0, falseHalf = 0, falseTurn = 0;
    std::vector<double> after;
  };
  std::map<std::string, Count> all;
  for (const int32_t p : core->piecesIn(south, west, north, east)) {
    dm::RoutingCore::SegmentInfo s;
    if (!core->segment(p, &s) || s.points.size() < 2 || s.along == s.back) continue;
    const dm::LatLon at = s.points.front();
    if (at.lat < south || at.lat > north || at.lon < west || at.lon > east) continue;
    const dm::Tags* t = ways->way(s.way);
    if (!t || t->get("junction") == "roundabout") continue;
    std::vector<dm::LatLon> line = s.points;
    if (!s.along) std::reverse(line.begin(), line.end());
    // On along the only way there is, as a real drive would be longer than one piece of the map.
    int32_t state = p * 2 + (s.along ? 0 : 1);
    std::vector<int32_t> next;
    for (int k = 0; k < 6 && dm::RouteLine(line).lengthM() < 1500; ++k) {
      core->leadsTo(state, next);
      if (next.empty()) break;
      double best = 40;
      int32_t go = -1;
      std::vector<dm::LatLon> more;
      const double heading = dm::bearingDeg(line[line.size() - 2], line.back());
      for (const int32_t n : next) {
        dm::RoutingCore::SegmentInfo o;
        if (!core->segment(n >> 1, &o) || o.points.size() < 2 || o.along == o.back) continue;
        const dm::Tags* u = ways->way(o.way);
        if (!u || u->get("highway") != t->get("highway")) continue;
        if (n & 1) std::reverse(o.points.begin(), o.points.end());
        if (const double off = dm::bearingDiffDeg(heading, dm::bearingDeg(o.points[0], o.points[1])); off < best) best = off, go = n, more = o.points;
      }
      if (go < 0) break;
      line.insert(line.end(), more.begin() + 1, more.end());
      state = go;
    }
    if (dm::RouteLine(line).lengthM() < 200) continue;
    Count& c = all[t->get("highway")];
    ++c.roads;
    const double v = dm::speedLimitMph(*t) >= 50 ? 26 : 12;
    for (int run = 0; run < 5; ++run) {  // 0 the wrong way, 1 properly, 2 slid all the way, 3 slid from half way, 4 slid while turning in
      std::vector<dm::LatLon> pts = line;
      if (run == 0) std::reverse(pts.begin(), pts.end());
      const dm::RouteLine way(pts);
      dm::WrongWay w;
      dm::GpsFilter filter;
      std::mt19937 rng(static_cast<unsigned>(p));
      std::normal_distribution<double> n01(0, 1);
      double ex = 0, ey = 0;
      bool got = false;
      int sec = 0;
      // Eight seconds up a side road that the map need not have.
      for (double along = run == 2 ? 0.0 : -56.0; along < way.lengthM(); along += along < 0 ? 7.0 : v, ++sec) {
        const bool side = along < 0;
        ex = 0.95 * ex + 1.24 * n01(rng);
        ey = 0.95 * ey + 1.24 * n01(rng);
        const double h = way.bearingAt(std::max(0.0, along)) - (side ? 80 : 0), half = way.lengthM() / 2;
        const double slide = run == 2 || run == 4 ? 25.0 : run == 3 && along > half ? std::min(25.0, (along - half) / v * 3.0) : 0.0;
        dm::GpsFix f;
        f.t = sec;
        f.pos = dm::destination(dm::destination(dm::destination(side ? dm::destination(way.pointAt(0), h + 180, -along) : way.pointAt(along), way.bearingAt(std::max(0.0, along)) + 90, slide - 2.0), 90, ex), 0, ey);
        f.accuracyM = 6;
        f.speedMps = side ? 7 : v;
        f.bearingDeg = std::fmod(h + 3 * n01(rng) + 720, 360);
        if (w.update(*core, filter.update(f)) && !got) {
          got = true;
          if (run == 0) c.after.push_back(sec - 8);
          if (run == 1) std::printf("FALSE %s %s at %.5f %.5f\n", t->get("highway").c_str(), t->get("ref").c_str(), f.pos.lat, f.pos.lon);
        }
      }
      if (run == 0) c.warned += got;
      if (run == 1) c.falseGood += got;
      if (run == 2) c.falseSlid += got;
      if (run == 3) c.falseHalf += got;
      if (run == 4) c.falseTurn += got;
    }
  }
  std::printf("%-16s %6s %7s %8s %12s %12s %12s %12s\n", "road", "roads", "warned", "after s", "false", "slid 25 m", "slid later", "slid turning");
  for (auto& [kind, c] : all) {
    std::sort(c.after.begin(), c.after.end());
    std::printf("%-16s %6d %7d %8.0f %12d %12d %12d %12d\n", kind.c_str(), c.roads, c.warned, c.after.empty() ? 0.0 : c.after[c.after.size() / 2], c.falseGood, c.falseSlid, c.falseHalf, c.falseTurn);
  }
  return 0;
}
