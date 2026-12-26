// Roads that are open only at times, on real maps.
//   dm_timed_eval uk.dmcore uk-timed.tsv journeys.tsv [plain]
// For each time: how many trips use one, whether each is open by its own hours for the whole time the car could be there, and
// what it saves. "plain": short trips past such roads against a search of every road.
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <fstream>
#include <sstream>

#include "dm/routing_core.hpp"

int main(int argc, char** argv) {
  if (argc < 4) return 2;
  const auto core = dm::RoutingCore::open(argv[1]);
  std::stringstream text;
  text << std::ifstream(argv[2]).rdbuf();
  const auto timed = dm::TimedRoads::read(text.str());
  if (!timed) return 2;
  core->setTimed(timed);
  std::vector<std::pair<dm::LatLon, dm::LatLon>> trips, across;
  std::ifstream f(argv[3]);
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
  // And trips across every few of these roads, a mile or so long.
  for (size_t i = 0; i < timed->pieces().size(); i += 3) {
    const auto& p = timed->pieces()[i];
    const double b = dm::bearingDeg(p.points.front(), p.points.back());
    across.push_back({dm::destination(p.points.front(), b + 180, 700), dm::destination(p.points.back(), b, 700)});
  }
  std::printf("%zu pieces in %d places, %zu turns; %zu journeys, %zu trips across\n", timed->pieces().size(), timed->groups(), timed->turns().size(), trips.size(), across.size());
  int bad = 0;
  const std::pair<const char*, int64_t> times[] = {{"Tuesday 08:40", dm::dayOf(2026, 11, 10) * 86400 + 8 * 3600 + 2400}, {"Tuesday 11:30", dm::dayOf(2026, 11, 10) * 86400 + 11 * 3600 + 1800},
                                                   {"Tuesday 23:00 in summer", dm::dayOf(2026, 6, 9) * 86400 + 22 * 3600}, {"Sunday 09:00", dm::dayOf(2026, 11, 8) * 86400 + 9 * 3600}};
  for (const auto& [name, at] : times)
    for (const auto* list : {&trips, &across}) {
      int tried = 0, use = 0, wrong = 0;
      double saved = 0;
      std::vector<double> plainMs, ms;
      for (const auto& [a, b] : *list) {
        try {
          dm::RouteOptions o;
          auto t0 = std::chrono::steady_clock::now();
          const auto usual = core->routes(a, b, o).front();
          plainMs.push_back(std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count());
          o.departUtcS = at;
          core->routes(a, b, o);  // the first time in a place it also works out what these roads can save
          t0 = std::chrono::steady_clock::now();
          const auto r = core->routes(a, b, o).front();
          ms.push_back(std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count());
          ++tried;
          if (r.timed.empty()) continue;
          ++use;
          saved += usual.seconds - r.seconds;
          wrong += !core->timedOpen(r, r.elapsedS, 0, at, r.seconds) && !r.timed.front().free;
          bool sound = r.nodeIds.size() == r.points.size() && r.ways.size() + 1 == r.points.size() && r.elapsedS.size() == r.points.size();
          for (size_t i = 1; i < r.points.size(); ++i) sound &= r.elapsedS[i] >= r.elapsedS[i - 1] - 1e-6 && dm::distanceM(r.points[i - 1], r.points[i]) < 20000;
          if (!sound) ++wrong, std::printf("NOT SOUND %.5f,%.5f %.5f,%.5f\n", a.lat, a.lon, b.lat, b.lon);
        } catch (const dm::RoutingError&) {
        }
      }
      std::sort(ms.begin(), ms.end());
      std::sort(plainMs.begin(), plainMs.end());
      if (ms.empty()) continue;
      std::printf("%s, %s: %d of %d use one (%d wrongly), %.0f s saved each; %.1f ms in the middle, 95%% within %.1f, slowest %.1f (without: %.1f, %.1f)\n", name, list == &trips ? "journeys" : "across", use, tried,
                  wrong, use ? saved / use : 0.0, ms[ms.size() / 2], ms[ms.size() * 95 / 100], ms.back(), plainMs[plainMs.size() / 2], plainMs[plainMs.size() * 95 / 100]);
      bad += wrong;
    }
  if (argc > 4) {
    int n = 0, use = 0, slower = 0, quicker = 0;
    for (size_t i = 0; i < across.size(); i += 2) {
      dm::RouteOptions o;
      o.departUtcS = times[1 + i / 2 % 2].second;
      try {
        const auto c = core->checkTimed(across[i].first, across[i].second, o);
        if (c.plainS < 0) continue;
        ++n;
        use += c.through > 0;
        if (c.quickS > c.plainS + 15) ++slower, std::printf("a quicker way is there: %.5f,%.5f to %.5f,%.5f: %.0f s, plain %.0f, usual %.0f\n", across[i].first.lat, across[i].first.lon, across[i].second.lat, across[i].second.lon, c.quickS, c.plainS, c.usualS);
        quicker += c.quickS < c.plainS - 15;
      } catch (const dm::RoutingError&) {
      }
    }
    std::printf("against a plain search: %d trips, %d use one; %d are more than 15 s longer than need be, %d shorter by time but not by choice\n", n, use, slower, quicker);
  }
  return bad ? 1 : 0;
}
