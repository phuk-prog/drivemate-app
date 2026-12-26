// section_eval CORE WAYS CAMERAS.tsv [--times N] [--seed S]
//
// How right is the average speed shown in the UK's average-speed sections? Each section in the camera file is driven, from before
// it to past it, by a pretend car with a pretend GPS (4 m off, slowly wandering), and the figure at the end of the section is held
// against the real one: the length between the car's true places over the true time. Plain, with a stop, and with 40 s of no signal.

#include <cstdio>
#include <fstream>
#include <map>
#include <random>
#include <sstream>

#include "dm/gps_filter.hpp"
#include "dm/navigator.hpp"
#include "sim.hpp"

int main(int argc, char** argv) {
  if (argc < 4) return std::fprintf(stderr, "usage: section_eval CORE WAYS CAMERAS.tsv [--times N] [--seed S]\n"), 2;
  int times = 5;
  unsigned seed = 1;
  for (int i = 4; i + 1 < argc; i += 2) (std::string(argv[i]) == "--times" ? times : reinterpret_cast<int&>(seed)) = std::stoi(argv[i + 1]);
  const auto core = dm::RoutingCore::open(argv[1]);
  const auto ways = dm::WayTagsFile::open(argv[2]);
  const dm::Roadside side = dm::Roadside::read(argv[3]);
  std::vector<std::pair<dm::LatLon, dm::LatLon>> zones;
  std::ifstream in(argv[3]);
  for (std::string l; std::getline(in, l);) {
    std::stringstream ss(l);
    char k;
    dm::LatLon a, b;
    if (l[0] == 'Z' && ss >> k >> a.lat >> a.lon >> b.lat >> b.lon) zones.push_back({a, b});
  }
  int found = 0, noRoute = 0, notSeen = 0, never = 0, wrongWay = 0, partOnly = 0;
  std::vector<double> miss[3];
  std::mt19937 rng(seed);
  std::normal_distribution<double> n01(0, 1);
  std::uniform_real_distribution<double> u(0, 1);
  for (size_t z = 0; z < zones.size(); ++z) {
    // A way through it: from a place before it, on the side away from its end, to one past it.
    const auto [a, b] = zones[z];
    const double way = dm::bearingDeg(a, b);
    dm::Navigator plan(*core, *ways);
    plan.setRoadside(&side);
    std::string why;
    dm::SectionSpan span;
    bool ok = false;
    for (double back : {600.0, 1200.0, 300.0, 2500.0}) {
      if (!plan.start(dm::destination(a, way + 180, back), dm::destination(b, way, back), std::nan(""), &why)) continue;
      ok = true;
      const auto zs = side.zonesOn(plan.route(), plan.guidance().pointAtM);
      if (zs.empty()) continue;
      span = dm::sectionAt(plan.guidance(), (zs[0].first + zs[0].second) / 2);
      if (span.start > 100) break;
    }
    if (!ok) { ++noRoute; continue; }
    if (span.start <= 100) { ++notSeen; continue; }
    ++found;
    const sim::Path path = sim::pathOf(plan.route(), *ways, plan.route().points.back(), &side);
    for (int kind = 0; kind < 3; ++kind)
      for (int r = 0; r < times; ++r) {
        dm::Navigator nav(*core, *ways);
        nav.setRoadside(&side);
        nav.startWith(plan.route(), plan.route().points.back());
        dm::GpsFilter filter;
        const double pace = std::exp(0.12 * n01(rng)), stopAt = span.start + (0.2 + 0.6 * u(rng)) * (span.end - span.start), stand = 20 + 60 * u(rng);
        const double darkFrom = span.start + (0.1 + 0.4 * u(rng)) * (span.end - span.start);
        double along = 0, v = 0, ex = 4 * n01(rng), ey = 4 * n01(rng), stood = 0, dark = 0, truth0 = -1, t0 = 0, t = 0, shown = 0, real = 0;
        bool whole = false, any = false;
        for (; along < std::min(span.end, path.length() - 5) && t < 7200; t += 1) {
          double to = path.mps(along + v) * pace;
          if (kind == 1 && stood < stand && along > stopAt - 40) to = 0, stood += v < 0.5;
          v += std::clamp(to - v, -2.5, 1.5);
          along += v;
          ex = 0.95 * ex + 0.312 * 4 * n01(rng), ey = 0.95 * ey + 0.312 * 4 * n01(rng);
          const bool lost = kind == 2 && along > darkFrom && dark < 40;
          dark += lost;
          dm::GpsFix f;
          f.t = t;
          f.pos = dm::destination(dm::destination(path.point(along), 90, ex), 0, ey);
          f.accuracyM = 6;
          f.speedMps = std::max(0.0, v + 0.25 * n01(rng));
          if (v > 0.5) f.bearingDeg = std::fmod(path.bearing(along) + 3 * n01(rng) + 360, 360);
          const auto e = lost ? filter.predict(t) : filter.update(f);
          if (!e.valid) continue;
          const auto s = nav.update(e);
          if (!s.sectionActive) { if (along < span.start - 60 && s.sectionActive) ++wrongWay; continue; }
          if (truth0 < 0) truth0 = along, t0 = t;
          if (s.sectionMph > 0) any = true, whole = s.sectionWhole, shown = s.sectionMph, real = (along - truth0) / (t - t0) / 0.44704;
        }
        if (!any) { ++never; continue; }
        if (!whole) ++partOnly;
        miss[kind].push_back(std::fabs(shown - real));
      }
  }
  std::printf("%zu sections: %d driven, %d no route, %d not on the way found\n", zones.size(), found, noRoute, notSeen);
  std::printf("never shown %d, shown before it began %d, measured from part-way %d\n", never, wrongWay, partOnly);
  const char* names[] = {"plain", "with a stop", "40 s without signal"};
  for (int k = 0; k < 3; ++k) {
    int in5 = 0;
    for (double m : miss[k]) in5 += m <= 0.5;
    std::printf("%-20s %4zu drives, off by half %.2f mph, 95%% %.2f, worst %.2f; within 0.5 mph %.1f%%\n", names[k], miss[k].size(), sim::pct(miss[k], 0.5), sim::pct(miss[k], 0.95),
                sim::pct(miss[k], 1), 100.0 * in5 / std::max<size_t>(1, miss[k].size()));
  }
}
