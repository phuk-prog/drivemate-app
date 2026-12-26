// roads_near CORE POINTS.tsv OUT.tsv [METRES]: every piece of road near each point (id, lat, lon a line), for tools/warnings.
// Out: point id, way, metres from it, bearing of the way as drawn there, metres along to the nearest place (lat, lon).
#include <cmath>
#include <cstdio>
#include <fstream>
#include <map>
#include <sstream>
#include <unordered_map>

#include "dm/roadside.hpp"
#include "dm/routing_core.hpp"

int main(int argc, char** argv) {
  if (argc < 4) return std::fprintf(stderr, "usage: roads_near CORE POINTS.tsv OUT.tsv [METRES]\n"), 2;
  const double reach = argc > 4 ? std::atof(argv[4]) : 45.0;
  const auto core = dm::RoutingCore::open(argv[1]);
  struct P { std::string id; dm::LatLon at; };
  struct Hit { double d = 1e9, bearing = 0; dm::LatLon on; };
  std::vector<P> points;
  std::ifstream in(argv[2]);
  for (std::string line; std::getline(in, line);) {
    std::stringstream ss(line);
    P p;
    if (ss >> p.id >> p.at.lat >> p.at.lon) points.push_back(p);
  }
  constexpr double kCell = 0.005;
  const auto cell = [](double v) { return static_cast<int64_t>(std::floor(v / kCell)); };
  const auto key = [](int64_t y, int64_t x) { return y * 1000003 + x; };
  std::unordered_map<int64_t, std::vector<size_t>> cells;
  for (size_t i = 0; i < points.size(); ++i) cells[key(cell(points[i].at.lat), cell(points[i].at.lon))].push_back(i);
  std::map<std::pair<size_t, int64_t>, Hit> best;
  dm::RoutingCore::SegmentInfo s;
  for (int32_t k = 0; k < core->segmentCount(); ++k) {
    if (!core->segment(k, &s)) continue;
    for (size_t i = 0; i + 1 < s.points.size(); ++i) {
      const dm::LatLon a = s.points[i], b = s.points[i + 1];
      const double pad = 0.001;
      for (int64_t y = cell(std::min(a.lat, b.lat) - pad); y <= cell(std::max(a.lat, b.lat) + pad); ++y)
        for (int64_t x = cell(std::min(a.lon, b.lon) - pad); x <= cell(std::max(a.lon, b.lon) + pad); ++x) {
          const auto it = cells.find(key(y, x));
          if (it == cells.end()) continue;
          for (size_t id : it->second) {
            double f;
            const double d = dm::distanceToPieceM(points[id].at, a, b, &f);
            if (d > reach) continue;
            Hit& h = best[{id, s.way}];
            if (d < h.d) h = {d, dm::bearingDeg(a, b), {a.lat + (b.lat - a.lat) * f, a.lon + (b.lon - a.lon) * f}};
          }
        }
    }
  }
  std::FILE* out = std::fopen(argv[3], "w");
  if (!out) return 2;
  for (const auto& [k, h] : best)
    std::fprintf(out, "%s\t%lld\t%.1f\t%.0f\t%.6f\t%.6f\n", points[k.first].id.c_str(), static_cast<long long>(k.second), h.d, h.bearing, h.on.lat, h.on.lon);
  std::fclose(out);
  std::printf("%zu points, %zu roads near them\n", points.size(), best.size());
}
