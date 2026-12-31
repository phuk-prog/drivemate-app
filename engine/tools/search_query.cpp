// Searches a DriveMate search file: dm_search uk.dmsearch "high st bristol" [lat,lon]
#include <chrono>
#include <cstdio>
#include <optional>

#include "dm/search/search_index.hpp"

int main(int argc, char** argv) {
  if (argc < 3) {
    std::fprintf(stderr, "usage: dm_search FILE QUERY [LAT,LON]\n");
    return 2;
  }
  try {
    auto ix = dm::search::SearchIndex::open(argv[1]);
    std::optional<dm::LatLon> near;
    double lat, lon;
    if (argc > 3 && std::sscanf(argv[3], "%lf,%lf", &lat, &lon) == 2) near = dm::LatLon{lat, lon};
    const auto t0 = std::chrono::steady_clock::now();
    const auto r = ix->search(argv[2], near, 10);
    const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    for (const auto& x : r)
      std::printf("%-8s %-36s %-32s %9.5f %9.5f %6.1f km t%d\n", dm::search::kindName(x.kind), x.name.c_str(),
                  x.context.c_str(), x.pos.lat, x.pos.lon, x.distanceM / 1000, x.tier);
    std::printf("(%zu results, %.1f ms)\n", r.size(), ms);
    return 0;
  } catch (const std::exception& e) {
    std::fprintf(stderr, "dm_search: %s\n", e.what());
    return 1;
  }
}
