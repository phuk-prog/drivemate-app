// Are our journey times true to life? Averages the speed of the trip-time model
// over the UK test routes and compares it with the Department for Transport's
// measured averages (Great Britain, year to March 2026).
//
//   dm_eta_eval uk.dmcore uk.dmcore.ways journeys.tsv [OUT.tsv]
//
// OUT.tsv: id, metres, seconds on clear roads, seconds on a Tuesday at 11:00 (for tools/compare.py).

#include <cmath>
#include <cstdio>
#include <fstream>
#include <sstream>
#include <string>

#include "dm/routing_core.hpp"
#include "dm/trip_time.hpp"
#include "dm/way_tags.hpp"

int main(int argc, char** argv) {
  if (argc < 4) return 2;
  const auto core = dm::RoutingCore::open(argv[1]);
  const auto ways = dm::WayTagsFile::open(argv[2]);
  std::ifstream in(argv[3]);
  std::ofstream out;
  if (argc > 4) out.open(argv[4]);
  double metres[3] = {0, 0, 0}, seconds[3] = {0, 0, 0}, lights[3] = {0, 0, 0};
  std::string line;
  while (std::getline(in, line)) {
    std::string f[6];
    std::stringstream ss(line);
    for (auto& x : f) std::getline(ss, x, '\t');
    try {
      const dm::LatLon a{std::stod(f[2]), std::stod(f[3])}, b{std::stod(f[4]), std::stod(f[5])};
      const auto r = core->routes(a, b, {}).front();
      const auto g = dm::buildGuidance(r, *ways, b);
      const auto t = dm::driveTiming(r, g);
      if (out.is_open())
        out << f[0] << '\t' << r.metres << '\t' << dm::driveTiming(r, g, {dm::kQuietRoads, 1.0}).back() << '\t'
            << dm::driveTiming(r, g, {dm::typicalBusyness(1, 11.0), 1.0}).back() << '\n';
      for (size_t i = 0; i < g.pieces.size(); ++i) {
        const auto& p = g.pieces[i];
        const dm::Tags* tags = ways->way(r.ways[i]);
        const std::string hw = tags ? tags->get("highway") : "";
        // As the statistics split them: local A roads, urban or rural, and England's
        // strategic network, nearly all of whose traffic is on motorways and dual
        // carriageways. A limit of 40 or less stands in for "in a town".
        int k = -1;
        if (hw == "motorway" || (hw == "trunk" && p.dual)) k = 2;
        else if (hw == "primary") k = p.speedLimitMph > 0 && p.speedLimitMph <= 40 ? 0 : 1;
        if (k < 0) continue;
        metres[k] += g.pointAtM[i + 1] - g.pointAtM[i];
        seconds[k] += t[i + 1] - t[i];
      }
      double last = -1e9;
      for (double at : g.signalsAtM) {
        if (at - last < 60) continue;
        last = at;
        size_t i = 0;
        while (i + 1 < g.pieces.size() && g.pointAtM[i + 1] < at) ++i;
        const dm::Tags* tags = ways->way(r.ways[i]);
        if (tags && tags->get("highway") == "primary") lights[g.pieces[i].speedLimitMph <= 40 ? 0 : 1] += 1;
      }
    } catch (const std::exception&) {
    }
  }
  const char* names[3] = {"urban_a_roads", "rural_a_roads", "motorways_and_trunk"};
  const double truth[3] = {17.6, 34.4, 56.6};
  bool ok = true;
  for (int k = 0; k < 3; ++k) {
    const double mph = metres[k] / std::max(1.0, seconds[k]) / 0.44704, miles = metres[k] / 1609.344;
    ok &= std::fabs(mph / truth[k] - 1) < 0.05;
    std::printf("%-20s %7.0f miles  %5.1f mph  measured %4.1f  (%+.0f%%)  lights a mile %.2f\n", names[k], miles, mph, truth[k],
                100 * (mph / truth[k] - 1), lights[k] / std::max(1.0, miles));
    std::printf("METRIC eta.%s_mph %.2f\n", names[k], mph);
  }
  std::puts(ok ? "PASS" : "TARGET MISSED: average speeds within 5% of the measured ones");
  return ok ? 0 : 1;
}
