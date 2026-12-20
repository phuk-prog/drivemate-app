// Checks the UK search file against known answers (tools/search/checks.tsv):
// the top result must be within the given distance, and a route must plan to it.
//   dm_search_eval uk.dmsearch checks.tsv [uk.dmcore]
#include <chrono>
#include <cstdio>
#include <fstream>
#include <sstream>
#include <string>

#include "dm/routing_core.hpp"
#include "dm/search/search_index.hpp"

int main(int argc, char** argv) {
  if (argc < 3) return 2;
  auto ix = dm::search::SearchIndex::open(argv[1]);
  std::unique_ptr<dm::RoutingCore> core;
  if (argc > 3) core = dm::RoutingCore::open(argv[3]);
  std::ifstream f(argv[2]);
  std::string line;
  int n = 0, ok = 0;
  double worstMs = 0;
  while (std::getline(f, line)) {
    if (line.empty() || line[0] == '#') continue;
    std::stringstream ss(line);
    std::string q, near, lat, lon, km;
    std::getline(ss, q, '\t');
    std::getline(ss, near, '\t');
    std::getline(ss, lat, '\t');
    std::getline(ss, lon, '\t');
    std::getline(ss, km, '\t');
    dm::LatLon at;
    std::sscanf(near.c_str(), "%lf,%lf", &at.lat, &at.lon);
    const dm::LatLon want{std::stod(lat), std::stod(lon)};
    const auto t0 = std::chrono::steady_clock::now();
    const auto r = ix->search(q, at, 5);
    const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    worstMs = std::max(worstMs, ms);
    ++n;
    bool pass = !r.empty() && dm::distanceM(r[0].pos, want) <= std::stod(km) * 1000;
    std::string routeNote;
    if (pass && core) {
      try {
        const auto rt = core->routes(at, r[0].pos, dm::RouteOptions{});
        char b[64];
        std::snprintf(b, sizeof b, ", route %.0f mi", rt.front().metres / 1609.344);
        routeNote = b;
      } catch (const std::exception& e) {
        pass = false;
        routeNote = std::string(", no route: ") + e.what();
      }
    }
    ok += pass;
    std::printf("%s %-20s -> %s%s%s (%.1f km off, %.1f ms%s)\n", pass ? "ok  " : "FAIL", q.c_str(),
                r.empty() ? "nothing" : r[0].name.c_str(), r.empty() || r[0].context.empty() ? "" : ", ",
                r.empty() ? "" : r[0].context.c_str(), r.empty() ? -1.0 : dm::distanceM(r[0].pos, want) / 1000, ms,
                routeNote.c_str());
  }
  std::printf("%d of %d searches right; slowest %.1f ms\n", ok, n, worstMs);
  return ok == n ? 0 : 1;
}
