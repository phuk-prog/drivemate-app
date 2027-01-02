// official_check CORE < QUESTIONS > ANSWERS: puts official records (official.py) to the engine's road network. Nothing is driven.
//   way ID lat lon bearing          -> ID road|none  offM  open-that-way(0/1)  open-against(0/1)  another-road-that-way(0/1)  way
//   turn ID lat lon inBearing lat lon outBearing   -> ID from(0/1) to(0/1) allowed(0/1) way
#include <cstdio>
#include <iostream>
#include <map>
#include <set>
#include <sstream>

#include "dm/routing_core.hpp"

int main(int argc, char** argv) {
  if (argc < 2) return 2;
  const auto core = dm::RoutingCore::open(argv[1]);
  const auto wayOf = [&](int32_t state) { dm::RoutingCore::SegmentInfo s; core->segment(state >> 1, &s); return (long long)s.way; };
  for (std::string line; std::getline(std::cin, line);) {
    std::stringstream ss(line);
    std::string what, id;
    ss >> what >> id;
    if (what == "way") {
      dm::LatLon p; double b;
      ss >> p.lat >> p.lon >> b;
      double best = 1e9; int32_t piece = -1;
      const auto near = core->roadsAt(p, 12);
      for (const auto& r : near) {
        const double d = dm::bearingDiffDeg(r.bearingDeg, b);
        if ((d < 25 || d > 155) && r.distanceM < best) best = r.distanceM, piece = r.state >> 1;
      }
      bool along = false, against = false;
      for (const auto& r : near)
        if (r.state >> 1 == piece) (dm::bearingDiffDeg(r.bearingDeg, b) < 90 ? along : against) = true;
      // Any road within 30 m that goes the official way: then the lines only lie side by side and the nearest is the other carriageway.
      bool other = false;
      for (const auto& r : core->roadsAt(p, 30)) other |= r.state >> 1 != piece && dm::bearingDiffDeg(r.bearingDeg, b) < 25;
      std::printf("%s\t%s\t%.1f\t%d\t%d\t%d\t%lld\n", id.c_str(), piece < 0 ? "none" : "road", piece < 0 ? -1 : best, along, against, other, piece < 0 ? 0 : wayOf(piece * 2));
    } else if (what == "turn") {
      dm::LatLon p, q; double in, out;
      ss >> p.lat >> p.lon >> in >> q.lat >> q.lon >> out;
      // The nearest road on each side that goes that way, and then whether a car can get from one to the other by no more than 12 m beyond the turn itself.
      const auto pick = [&](dm::LatLon x, double b) {
        dm::RoutingCore::OnPiece best;
        for (const auto& r : core->roadsAt(x, 4)) if (dm::bearingDiffDeg(r.bearingDeg, b) < 25 && r.distanceM < best.distanceM) best = r;
        return best;
      };
      const auto a = pick(p, in), z = pick(q, out);
      bool ok = false;
      const double most = dm::distanceM(p, q) + 12;
      if (a.state >= 0 && z.state >= 0 && a.state != z.state) {
        std::map<int32_t, double> at{{a.state, 0.0}};
        std::set<std::pair<double, int32_t>> todo{{a.lengthM - a.fromStartM, a.state}};
        std::vector<int32_t> next;
        while (!todo.empty() && !ok) {
          const auto [m, s] = *todo.begin();
          todo.erase(todo.begin());
          core->leadsTo(s, next);
          for (const int32_t x : next) {
            if (x == z.state) { ok = m + z.fromStartM < most; if (ok) break; }
            const double l = m + core->onPiece(x, p).lengthM;
            if (l < most && !at.count(x)) at[x] = l, todo.insert({l, x});
          }
        }
      }
      std::printf("%s\t%d\t%d\t%d\t%lld\n", id.c_str(), a.state >= 0, z.state >= 0, ok, z.state >= 0 ? wayOf(z.state) : 0);
    }
  }
}
