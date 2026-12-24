// route_eval CORE route JOURNEYS.tsv OUT.tsv
// route_eval CORE check JOURNEYS.tsv
// route_eval CORE extras JOURNEYS.tsv
//
// JOURNEYS.tsv lines: id, band, from lat, from lon, to lat, to lon.
// "route" plans each journey and writes one line per journey:
//   id, ok, ms, settled, metres, seconds, node ids (comma separated) or the error.
// "live" puts a closed road and queues on every journey and checks that the
//   way round them costs the same as a plain search finds, and how long it takes.
// "check" proves the hierarchy: for every journey, with and without the avoid
// options, the answer must equal a plain search over every legal move, and the
// unpacked route must cost the same and use only legal moves.

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

#include "dm/routing_core.hpp"

namespace {

struct Journey {
  std::string id, band;
  dm::LatLon from, to;
};

std::vector<Journey> readJourneys(const std::string& path) {
  std::ifstream in(path);
  std::vector<Journey> out;
  std::string line;
  while (std::getline(in, line)) {
    std::stringstream ss(line);
    Journey j;
    std::string a, b, c, d;
    std::getline(ss, j.id, '\t');
    std::getline(ss, j.band, '\t');
    std::getline(ss, a, '\t');
    std::getline(ss, b, '\t');
    std::getline(ss, c, '\t');
    std::getline(ss, d, '\t');
    if (d.empty()) continue;
    j.from = {std::stod(a), std::stod(b)};
    j.to = {std::stod(c), std::stod(d)};
    out.push_back(j);
  }
  return out;
}

double msSince(std::chrono::steady_clock::time_point t) {
  return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t).count();
}

}  // namespace

int main(int argc, char** argv) {
  if (argc < 4) {
    std::fprintf(stderr, "usage: route_eval CORE route|check JOURNEYS.tsv [OUT.tsv]\n");
    return 2;
  }
  const auto opening = std::chrono::steady_clock::now();
  std::unique_ptr<dm::RoutingCore> core;
  try {
    core = dm::RoutingCore::open(argv[1]);
  } catch (const dm::RoutingError& e) {
    std::fprintf(stderr, "%s\n", e.what());
    return 2;
  }
  std::printf("core format %d, %d segments, opened in %.1f ms\n", core->format(), core->segmentCount(),
              msSince(opening));
  const std::string mode = argv[2];
  const auto journeys = readJourneys(argv[3]);

  if (mode == "check") {
    dm::RouteOptions options[4];
    options[1].avoidMotorways = true;
    options[2].avoidUnpaved = true;
    options[3].avoidMotorways = options[3].avoidTolls = options[3].avoidFerries = options[3].avoidUnpaved = true;
    int checked = 0, bad = 0;
    for (const Journey& j : journeys)
      for (const auto& o : options) {
        dm::RoutingCore::Check r;
        try {
          r = core->check(j.from, j.to, o);
        } catch (const dm::RoutingError&) {
          continue;  // nothing near this end with these options
        }
        ++checked;
        const bool same = r.hierarchy < 0 ? r.plain < 0
                                          : std::llabs(r.hierarchy - r.plain) <= 2 &&
                                                std::llabs(r.hierarchy - r.unpacked) <= 2 && r.wrong == 0;
        if (!same && ++bad <= 10)
          std::printf("MISMATCH %s hierarchy %lld plain %lld unpacked %lld not-moves %lld\n", j.id.c_str(),
                      static_cast<long long>(r.hierarchy), static_cast<long long>(r.plain),
                      static_cast<long long>(r.unpacked), static_cast<long long>(r.wrong));
      }
    std::printf("checked %d searches, mismatches %d\n", checked, bad);
    return bad == 0 && checked > 0 ? 0 : 1;
  }

  if (mode == "live") {
    int checked = 0, bad = 0, round = 0, closedLeft = 0, n = 0, plainDone = 0;
    double worst = 0, total = 0;
    std::vector<double> took;
    for (const Journey& j : journeys) {
      std::vector<dm::Route> usual;
      try {
        usual = core->routes(j.from, j.to, {});
      } catch (const dm::RoutingError&) {
        continue;
      }
      const auto& pts = usual.front().points;
      auto part = [&](double a, double b) {
        return std::vector<dm::LatLon>(pts.begin() + static_cast<std::ptrdiff_t>(a * pts.size()),
                                       pts.begin() + static_cast<std::ptrdiff_t>(b * pts.size()));
      };
      if (pts.size() < 40) continue;
      dm::RouteOptions o;
      o.live = core->liveRoads({{part(0.3, 0.4), 1200, false}, {part(0.5, 0.55), 0, true}, {part(0.7, 0.8), 600, false}});
      auto t = std::chrono::steady_clock::now();
      const auto rs = core->routes(j.from, j.to, o);
      took.push_back(msSince(t));
      total += took.back();
      if (took.back() > worst) worst = took.back();
      ++n;
      round += rs.front().nodeIds != usual.front().nodeIds;
      closedLeft += rs.front().closed;
      if (usual.front().metres > 60000) continue;  // the plain search would take minutes
      const auto r = core->checkLive(j.from, j.to, o);
      if (r.quick < 0) continue;
      ++checked;
      plainDone += r.plain >= 0;
      if (std::llabs(r.quick - r.plain) > 2 && ++bad <= 10)
        std::printf("MISMATCH %s with the hierarchy %lld, plain %lld, usual way %lld\n", j.id.c_str(), static_cast<long long>(r.quick),
                    static_cast<long long>(r.plain), static_cast<long long>(r.usual));
    }
    std::sort(took.begin(), took.end());
    std::printf("live: %d journeys, %d go another way, %d have no way but the closed road; %.0f ms on average, 95%% within %.0f, slowest %.0f ms\n",
                n, round, closedLeft, total / std::max(1, n), took.empty() ? 0.0 : took[took.size() * 95 / 100], worst);
    std::printf("live: %d checked against a plain search (%d answers), mismatches %d\n", checked, plainDone, bad);
    return bad == 0 && checked > 0 ? 0 : 1;
  }

  if (mode == "extras") {
    // Alternatives and the car's heading, on the first journeys: every request
    // must give a route; alternatives no more than 25% (plus a minute) slower.
    int alternatives = 0, withAlt = 0, headed = 0, bad = 0, n = 0;
    for (const Journey& j : journeys) {
      if (++n > 100) break;
      try {
        dm::RouteOptions o;
        o.wanted = 3;
        const auto rs = core->routes(j.from, j.to, o);
        alternatives += static_cast<int>(rs.size()) - 1;
        withAlt += rs.size() > 1 ? 1 : 0;
        for (const auto& r : rs)
          if (r.seconds > rs.front().seconds * 1.25 + 60.0 + 0.5) {
            ++bad;
            std::printf("SLOW ALTERNATIVE %s: %.0f s vs best %.0f s\n", j.id.c_str(), r.seconds, rs.front().seconds);
          }
        o = {};
        o.headingDeg = 90.0;
        core->routes(j.from, j.to, o);
        ++headed;
      } catch (const dm::RoutingError& e) {
        ++bad;
        std::printf("FAILED %s: %s\n", j.id.c_str(), e.what());
      }
    }
    std::printf("alternatives: %d journeys had some, %d in all; heading-aware routes: %d; problems: %d\n", withAlt,
                alternatives, headed, bad);
    return bad == 0 ? 0 : 1;
  }

  if (mode != "route" || argc < 5) {
    std::fprintf(stderr, "unknown mode\n");
    return 2;
  }
  std::ofstream out(argv[4]);
  int ok = 0;
  double totalMs = 0.0;
  for (const Journey& j : journeys) {
    const auto start = std::chrono::steady_clock::now();
    try {
      const auto routes = core->routes(j.from, j.to, {});
      const double ms = msSince(start);
      totalMs += ms;
      const dm::Route& r = routes.front();
      out << j.id << "\t1\t" << ms << "\t" << r.settled << "\t" << r.metres << "\t" << r.seconds << "\t";
      for (size_t i = 0; i < r.nodeIds.size(); ++i) out << (i ? "," : "") << r.nodeIds[i];
      out << "\n";
      ++ok;
    } catch (const dm::RoutingError& e) {
      out << j.id << "\t0\t" << msSince(start) << "\t0\t0\t0\t" << e.what() << "\n";
    }
  }
  std::printf("routed %d/%zu journeys, %.1f ms each on average\n", ok, journeys.size(),
              ok ? totalMs / ok : 0.0);
  return 0;
}
