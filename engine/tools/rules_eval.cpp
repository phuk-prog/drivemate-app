// Vehicles on many journeys: which limits the plain route goes through, and which the vehicle's own route still does.
//   dm_rules_eval uk.dmcore uk-rules.tsv journeys.tsv
#include <chrono>
#include <cstdio>
#include <fstream>
#include <sstream>

#include "dm/road_rules.hpp"

int main(int argc, char** argv) {
  if (argc < 4) return 2;
  const auto core = dm::RoutingCore::open(argv[1]);
  std::stringstream text;
  text << std::ifstream(argv[2]).rdbuf();
  const auto rules = dm::RoadRules::read(text.str());
  if (!rules) return 2;
  rules->bind(*core, "");
  struct V { const char* name; dm::Vehicle v; };
  const V all[] = {{"car", {}},
                   {"van", {dm::Vehicle::Van, 2.6, 2.1, 6, 3.5}},
                   {"caravan", {dm::Vehicle::Caravan, 2.7, 2.35, 12, 3.5}},
                   {"lorry", {dm::Vehicle::Lorry, 4.5, 2.55, 16.5, 44}}};
  constexpr int kMinute = 2 * 1440 + 11 * 60;  // Wednesday 11:00
  std::ifstream f(argv[3]);
  std::vector<std::pair<dm::LatLon, dm::LatLon>> trips;
  for (std::string line; std::getline(f, line);) {
    std::vector<double> n;
    std::stringstream s(line);
    for (std::string x; std::getline(s, x, '\t');) {
      char* end = nullptr;
      const double v = std::strtod(x.c_str(), &end);
      if (end != x.c_str() && *end == 0 && x.find('.') != x.npos) n.push_back(v);
    }
    if (n.size() >= 4) trips.push_back({{n[0], n[1]}, {n[2], n[3]}});
  }
  for (const V& v : all) {
    int before = 0, after = 0, longer = 0, tried = 0;
    double plainS = 0, ownS = 0, worstMs = 0;
    for (const auto& [a, b] : trips) {
      try {
        dm::RouteOptions o;
        const auto plain = core->routes(a, b, o).front();
        o.live = rules->roads(v.v, a, kMinute);
        const auto t = std::chrono::steady_clock::now();
        const auto own = core->routes(a, b, o).front();
        worstMs = std::max(worstMs, std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t).count());
        auto hard = [&](const dm::Route& r) {
          for (const auto& p : rules->passed(r, v.v, kMinute))
            if (!p.endsThere) return 1;
          return 0;
        };
        ++tried;
        before += hard(plain);
        after += hard(own);
        plainS += plain.seconds;
        ownS += own.seconds;
        longer += own.seconds > plain.seconds + 30;
      } catch (const dm::RoutingError&) {
      }
    }
    std::printf("%-8s %d journeys: over a limit on %d of the plain routes, %d of its own; %d are longer, %.1f%% in all; slowest %.0f ms\n", v.name, tried, before, after,
                longer, 100.0 * (ownS / plainS - 1), worstMs);
    std::printf("METRIC\trules.%s_over\t%d\n", v.name, after);
  }
}
