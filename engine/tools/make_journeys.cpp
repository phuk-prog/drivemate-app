// make_journeys CORE SEED OUT.tsv: random test journeys in three kinds, the same for the same seed.
//   long:  60 town to town, 80 miles and up, Penzance to Inverness included
//   city:  4 across each of 40 towns and cities, 1.5 to 8 miles
//   rural: 80 from anywhere to 8 to 30 miles away
// Lines: id, kind, from lat, from lon, to lat, to lon (as guide_eval, guidance_dump and journey_eval read them).

#include <cstdio>
#include <cstdlib>
#include <random>
#include <string>

#include "dm/geo.hpp"
#include "dm/routing_core.hpp"

int main(int argc, char** argv) {
  if (argc < 4) return std::fprintf(stderr, "usage: make_journeys CORE SEED OUT.tsv\n"), 2;
  struct Town { const char* name; dm::LatLon at; };
  static const Town towns[] = {
      {"london", {51.5074, -0.1278}}, {"birmingham", {52.4796, -1.9026}}, {"manchester", {53.4794, -2.2453}}, {"leeds", {53.7974, -1.5438}},
      {"glasgow", {55.8609, -4.2514}}, {"liverpool", {53.4072, -2.9917}}, {"sheffield", {53.3811, -1.4701}}, {"edinburgh", {55.9533, -3.1883}},
      {"bristol", {51.4545, -2.5879}}, {"cardiff", {51.4816, -3.1791}}, {"leicester", {52.6369, -1.1398}}, {"coventry", {52.4068, -1.5197}},
      {"nottingham", {52.9548, -1.1581}}, {"newcastle", {54.9783, -1.6178}}, {"hull", {53.7443, -0.3325}}, {"plymouth", {50.3755, -4.1427}},
      {"stoke", {53.0027, -2.1794}}, {"derby", {52.9225, -1.4746}}, {"southampton", {50.9097, -1.4044}}, {"portsmouth", {50.7989, -1.0912}},
      {"stockport", {53.4083, -2.1494}}, {"preston", {53.7590, -2.6990}}, {"york", {53.9591, -1.0815}}, {"norwich", {52.6309, 1.2974}},
      {"exeter", {50.7184, -3.5339}}, {"oxford", {51.7520, -1.2577}}, {"cambridge", {52.2053, 0.1218}}, {"milton-keynes", {52.0406, -0.7594}},
      {"swindon", {51.5558, -1.7797}}, {"reading", {51.4543, -0.9781}}, {"brighton", {50.8225, -0.1372}}, {"swansea", {51.6214, -3.9436}},
      {"aberdeen", {57.1497, -2.0943}}, {"dundee", {56.4620, -2.9707}}, {"inverness", {57.4778, -4.2247}}, {"carlisle", {54.8925, -2.9329}},
      {"lincoln", {53.2307, -0.5406}}, {"gloucester", {51.8642, -2.2380}}, {"bolton", {53.5785, -2.4299}}, {"penzance", {50.1188, -5.5376}}};
  constexpr int kTowns = static_cast<int>(sizeof towns / sizeof towns[0]);
  const auto core = dm::RoutingCore::open(argv[1]);
  std::mt19937_64 rng(std::strtoull(argv[2], nullptr, 10));
  auto u = [&](double a, double b) { return a + (b - a) * std::uniform_real_distribution<double>(0, 1)(rng); };
  std::FILE* out = std::fopen(argv[3], "w");
  if (!out) return 2;
  auto keep = [&](const std::string& id, const char* kind, dm::LatLon a, dm::LatLon b, double least) {
    dm::RoutingCore::NearRoad q;
    if (!core->nearestRoad(a, 0, 80, &q) || !core->nearestRoad(b, 0, 80, &q)) return false;
    try {
      if (core->routes(a, b, {}).front().metres < least) return false;
    } catch (const std::exception&) {
      return false;
    }
    std::fprintf(out, "%s\t%s\t%.6f\t%.6f\t%.6f\t%.6f\n", id.c_str(), kind, a.lat, a.lon, b.lat, b.lon);
    return true;
  };
  char id[64];
  for (int n = 0; n < 60;) {
    const int i = n == 0 ? kTowns - 1 : static_cast<int>(rng() % kTowns), j = n == 0 ? 34 : static_cast<int>(rng() % kTowns);
    const auto a = dm::destination(towns[i].at, u(0, 360), u(200, 5000)), b = dm::destination(towns[j].at, u(0, 360), u(200, 5000));
    if (i == j || dm::distanceM(a, b) < 100000) continue;
    std::snprintf(id, sizeof id, "long-%s-%s", towns[i].name, towns[j].name);
    n += keep(id + std::string("-") + std::to_string(n), "long", a, b, 128000);
  }
  for (int t = 0; t < kTowns; ++t)
    for (int n = 0; n < 4;) {
      std::snprintf(id, sizeof id, "city-%s-%d", towns[t].name, n);
      const auto a = dm::destination(towns[t].at, u(0, 360), u(100, 4500)), b = dm::destination(towns[t].at, u(0, 360), u(100, 4500));
      n += dm::distanceM(a, b) > 2000 && keep(id, "city", a, b, 2400);
    }
  for (int n = 0; n < 80;) {
    dm::LatLon a;
    if (!core->roadPoint(static_cast<int64_t>(rng() % 60000000), &a)) continue;
    std::snprintf(id, sizeof id, "rural-%d", n);
    n += keep(id, "rural", a, dm::destination(a, u(0, 360), u(10000, 40000)), 13000);
  }
  std::fclose(out);
  return 0;
}
