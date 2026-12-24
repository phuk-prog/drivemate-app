// steady_eval CORE WAYS JOURNEYS.tsv [--log OUT] [--lines OUT.tsv]
//
// Is the route itself steady and sensible? Each journey is planned, and planned again from a few metres away: the same
// drive must not come out minutes longer. Also: a route that passes the same place twice, turns round on the way, starts
// or stops short of the road at the door, or is far longer than another way of the same time.
// --lines writes id, seconds, metres and the points, for the other engines to time (tools/guidance/route_times.py).

#include <cstdio>
#include <map>
#include <set>

#include "sim.hpp"

using sim::pct;

int main(int argc, char** argv) {
  if (argc < 4) return std::fprintf(stderr, "usage: see the top of steady_eval.cpp\n"), 2;
  const auto core = dm::RoutingCore::open(argv[1]);
  const auto ways = dm::WayTagsFile::open(argv[2]);
  std::ofstream out, lines;
  for (int i = 4; i + 1 < argc; i += 2) {
    if (std::string(argv[i]) == "--log") out.open(argv[i + 1]);
    if (std::string(argv[i]) == "--lines") lines.open(argv[i + 1]);
  }
  int routes = 0, moved = 0, jumpy = 0, twice = 0, round = 0, shortOf = 0, none = 0, elsewhere = 0;
  std::vector<double> change;
  auto note = [&](const std::string& id, const std::string& what) {
    if (out.is_open()) out << id << " " << what << "\n";
  };
  for (const sim::Trip& trip : sim::readTrips(argv[3])) {
    dm::Route r;
    try {
      r = core->routes(trip.from, trip.to, {}).front();
    } catch (const std::exception& e) {
      ++none, note(trip.id, std::string("NO ROUTE ") + e.what());
      continue;
    }
    ++routes;
    if (lines.is_open()) {
      lines << trip.id << "\t" << r.seconds << "\t" << r.metres << "\t";
      char b[40];
      for (const auto& p : r.points) std::snprintf(b, sizeof b, "%.6f,%.6f ", p.lat, p.lon), lines << b;
      lines << "\n";
    }
    if (r.startShortM > 60 || r.endShortM > 60) ++shortOf, note(trip.id, "SHORT by " + std::to_string(static_cast<int>(r.startShortM)) + " m at the start, " + std::to_string(static_cast<int>(r.endShortM)) + " m at the end");
    std::map<int64_t, size_t> seen;
    std::vector<double> at(r.points.size(), 0);
    for (size_t i = 1; i < r.points.size(); ++i) at[i] = at[i - 1] + dm::distanceM(r.points[i - 1], r.points[i]);
    for (size_t i = 0; i < r.nodeIds.size(); ++i) {
      if (!r.nodeIds[i]) continue;
      const auto [it, fresh] = seen.emplace(r.nodeIds[i], i);
      if (!fresh && at[i] - at[it->second] > 5) {
        ++twice, note(trip.id, "TWICE past " + std::to_string(r.points[i].lat) + "," + std::to_string(r.points[i].lon) + ", " + std::to_string(static_cast<int>(at[i] - at[it->second])) + " m between, at " + std::to_string(static_cast<int>(at[i])) + " of " + std::to_string(static_cast<int>(at.back())));
        break;
      }
    }
    const dm::Guidance g = dm::buildGuidance(r, *ways, trip.to);
    for (const auto& s : g.steps)
      if (s.type == dm::Maneuver::UTurn && s.atM > 30) ++round, note(trip.id, "TURNS ROUND at " + std::to_string(static_cast<int>(s.atM)) + ": " + s.text);
    // A few metres to each side, at the start and at the end.
    for (int end = 0; end < 2; ++end)
      for (double d : {0.0, 90.0, 180.0, 270.0}) {
        const dm::LatLon a = end ? trip.from : dm::destination(trip.from, d, 8), b = end ? dm::destination(trip.to, d, 8) : trip.to;
        ++moved;
        try {
          const dm::Route o = core->routes(a, b, {}).front();
          const double more = std::fabs(o.seconds - r.seconds);
          change.push_back(more);
          if (more > 90 && more > 0.1 * r.seconds) ++jumpy, note(trip.id, std::string("JUMPY: 8 m ") + (end ? "at the end" : "at the start") + " makes it " + std::to_string(static_cast<int>(r.seconds)) + " s -> " + std::to_string(static_cast<int>(o.seconds)));
          const dm::LatLon p = end ? o.points.back() : o.points.front(), q = end ? r.points.back() : r.points.front();
          if (dm::distanceM(p, q) > 40) ++elsewhere;
        } catch (const std::exception&) {
          ++none;
        }
      }
  }
  std::printf("%d routes, %d planned again from 8 m away; no route: %d\n", routes, moved, none);
  std::printf("change in time: median %.0f s, 95%% within %.0f s, 99%% within %.0f s; much longer or shorter: %d; begins or ends over 40 m from where it did: %d\n", pct(change, 0.5), pct(change, 0.95), pct(change, 0.99), jumpy, elsewhere);
  std::printf("past the same place twice: %d; turns round on the way: %d; over 60 m short of the place asked for: %d\n", twice, round, shortOf);
  const int bad = (jumpy * 100 > moved) + (twice * 50 > routes) + (none > 0) + (round * 10 > routes);
  std::printf(bad ? "FAIL (%d targets missed)\n" : "PASS (%d targets missed)\n", bad);
  return bad ? 1 : 0;
}
