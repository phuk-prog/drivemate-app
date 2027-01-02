// junction_audit CORE CORE.ways WAYS_OUT.tsv < QUESTIONS > ANSWERS
//
// Asks the engine's road network about the law directly: no route is planned and nothing is driven.
// WAYS_OUT: every road of the whole UK in it: way, pieces, pieces open both ways, and the speed limit the app would show (0: none).
// In:  id, from way, to way, lat and lon of the junction, of a place on the road in, of a place on the road out.
// Out: id, then: no-from (the road in is not there, or not open that way), no-to, yes (the engine allows the move), no.
#include <cstdio>
#include <cstdlib>
#include <iostream>
#include <sstream>
#include <unordered_map>

#include "dm/routing_core.hpp"
#include "dm/way_tags.hpp"

int main(int argc, char** argv) {
  if (argc < 4) return std::fprintf(stderr, "junction_audit CORE CORE.ways WAYS_OUT.tsv < QUESTIONS\n"), 2;
  const auto core = dm::RoutingCore::open(argv[1]);
  const auto tags = dm::WayTagsFile::open(argv[2]);
  struct Count { int pieces = 0, both = 0; };
  std::unordered_map<int64_t, Count> ways;
  dm::RoutingCore::SegmentInfo s;
  for (int32_t i = 0; i < core->segmentCount(); ++i)
    if (core->segment(i, &s) && (s.along || s.back)) ++ways[s.way].pieces, ways[s.way].both += s.along && s.back;
  FILE* f = std::fopen(argv[3], "w");
  for (const auto& [w, c] : ways) {
    const dm::Tags* t = tags->way(w);
    std::fprintf(f, "%lld\t%d\t%d\t%d\n", (long long)w, c.pieces, c.both, t ? dm::speedLimitMph(*t) : 0);
  }
  std::fclose(f);

  for (std::string line; std::getline(std::cin, line);) {
    std::stringstream ss(line);
    std::string id;
    int64_t from, to;
    dm::LatLon j, in, out;
    ss >> id >> from >> to >> j.lat >> j.lon >> in.lat >> in.lon >> out.lat >> out.lon;
    const double inB = dm::bearingDeg(in, j), outB = dm::bearingDeg(j, out);
    bool hasFrom = false, hasTo = false, allowed = false;
    const auto here = core->roadsAt(j, 1.5);
    std::vector<int32_t> next;
    for (const auto& b : here) hasTo |= core->pieceInfo(b.state >> 1).second.lat != 0 && core->segment(b.state >> 1, &s) && s.way == to && b.fromStartM < 1.5;
    for (const auto& a : here) {
      if (!core->segment(a.state >> 1, &s) || s.way != from || a.lengthM - a.fromStartM > 1.5) continue;  // it has to end here
      const size_t n = s.points.size();
      const bool rev = a.state & 1;
      if (dm::bearingDiffDeg(rev ? dm::bearingDeg(s.points[1], s.points[0]) : dm::bearingDeg(s.points[n - 2], s.points[n - 1]), inB) > 15) continue;
      hasFrom = true;
      core->leadsTo(a.state, next);
      for (const int32_t x : next) {
        if (!core->segment(x >> 1, &s) || s.way != to) continue;
        const size_t m = s.points.size();
        const double b = x & 1 ? dm::bearingDeg(s.points[m - 1], s.points[m - 2]) : dm::bearingDeg(s.points[0], s.points[1]);
        allowed |= dm::bearingDiffDeg(b, outB) <= 15;
      }
    }
    std::printf("%s\t%s\n", id.c_str(), !hasFrom ? "no-from" : allowed ? "yes" : !hasTo ? "no-to" : "no");
  }
}
