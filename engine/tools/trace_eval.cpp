// trace_eval DIR
//
// Replays the scorecard's drives, simulated phone GPS on other routers' paths (DIR/<route>-<clean|wrong1|wrong2>.csv)
// through the GPS filter and route matcher and compares them with the truth
// recorded beside each fix. The planned route for every drive is the true path
// of that route's clean drive. Prints a score table, then checks the targets
// and exits non-zero if any is missed.
//
// "Old rule" is the previous DriveMate app's off-route test (more than 80 m
// from the route, ignoring fixes worse than 55 m), for comparison.

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <map>
#include <numbers>
#include <random>
#include <sstream>
#include <string>
#include <vector>

#include "dm/geo.hpp"
#include "dm/gps_filter.hpp"
#include "dm/route_matcher.hpp"

namespace {

struct Row {
  double t, lat, lon, acc, speed, bearing;
  bool fix;
  double tlat, tlon;
  bool tunnel;
};

std::vector<Row> readCsv(const std::string& path) {
  std::ifstream f(path);
  std::vector<Row> rows;
  std::string line;
  std::getline(f, line);  // header
  while (std::getline(f, line)) {
    std::stringstream ss(line);
    std::string c;
    std::vector<double> v;
    while (std::getline(ss, c, ',')) v.push_back(std::stod(c));
    if (v.size() < 10) continue;
    rows.push_back({v[0], v[1], v[2], v[3], v[4], v[5], v[6] != 0.0, v[7], v[8], v[9] != 0.0});
  }
  return rows;
}

double nearestDist(const dm::RouteLine& r, dm::LatLon p) {
  double best = 1e300;
  const auto& pts = r.points();
  for (size_t i = 0; i + 1 < pts.size(); ++i) best = std::min(best, dm::projectOntoSegment(p, pts[i], pts[i + 1]).distanceM);
  return best;
}

double pct(std::vector<double> v, double q) {
  if (v.empty()) return 0.0;
  std::sort(v.begin(), v.end());
  return v[std::min(v.size() - 1, static_cast<size_t>(q * (v.size() - 1) + 0.5))];
}

struct Result {
  std::string name;
  double rawMed = 0, rawP95 = 0, filtMed = 0, snapMed = 0, snapP95 = 0;
  double tunnelMaxFilt = -1, tunnelMaxSnap = -1;
  int falseAlarms = 0;
  double departT = -1, delay = -1, oldDelay = -1;
  bool wrong = false;
};

}  // namespace

int main(int argc, char** argv) {
  const std::string dir = argc > 1 ? argv[1] : "tests/data/traces";
  const char* routes[] = {"city", "motorway", "rural", "roundabouts", "tunnel"};
  const char* kinds[] = {"clean", "wrong1", "wrong2"};
  std::vector<Result> results;

  for (int rough = 0; rough <= 1; ++rough)
  for (const char* r : routes) {
    const auto clean = readCsv(dir + "/" + r + "-clean.csv");
    if (clean.empty()) {
      std::fprintf(stderr, "missing %s/%s-clean.csv\n", dir.c_str(), r);
      return 2;
    }
    std::vector<dm::LatLon> path;
    for (const Row& x : clean) path.push_back({x.tlat, x.tlon});
    const dm::RouteLine line(path);

    for (const char* k : kinds) {
      const auto rows = readCsv(dir + "/" + r + "-" + k + ".csv");
      Result res;
      res.name = std::string(r) + "-" + k + (rough ? " rough" : "");
      // Rough: a worse phone. Heading off by up to ~10 degrees (more when slow),
      // speed noise, 1% of fixes jump 60-150 m, 3% of fixes missing.
      std::mt19937 rng(static_cast<unsigned>(std::hash<std::string>{}(res.name)));
      std::normal_distribution<double> n01(0.0, 1.0);
      std::uniform_real_distribution<double> u01(0.0, 1.0);
      res.wrong = std::string(k) != "clean";
      dm::GpsFilter filter;
      dm::RouteMatcher matcher(line);
      std::vector<double> raw, filt, snap, tf, ts;
      // Departure: the last moment the true path was within 5 m of the route
      // (a lane's width) before it first went more than 20 m away.
      if (res.wrong) {
        double lastNear = 0.0;
        for (const Row& x : rows) {
          const double d = nearestDist(line, {x.tlat, x.tlon});
          if (d <= 5.0) lastNear = x.t;
          if (d > 20.0) { res.departT = lastNear; break; }
        }
      }
      for (const Row& x : rows) {
        const dm::LatLon truth{x.tlat, x.tlon};
        dm::GpsEstimate e;
        bool hasFix = x.fix;
        dm::GpsFix f;
        f.t = x.t;
        f.pos = {x.lat, x.lon};
        f.accuracyM = x.acc;
        f.speedMps = x.speed;
        f.bearingDeg = x.bearing;
        if (rough && hasFix) {
          if (u01(rng) < 0.03) hasFix = false;
          f.bearingDeg += n01(rng) * (x.speed < 5.0 ? 20.0 : 6.0);
          f.speedMps = std::max(0.0, f.speedMps + n01(rng) * 0.6);
          if (u01(rng) < 0.01) f.pos = dm::destination(f.pos, u01(rng) * 360.0, 60.0 + 90.0 * u01(rng));
        }
        if (hasFix) {
          e = filter.update(f);
          raw.push_back(dm::distanceM(f.pos, truth));
          if (res.oldDelay < 0 && res.departT >= 0 && x.t >= res.departT && x.acc <= 55.0 && nearestDist(line, f.pos) > 80.0)
            res.oldDelay = x.t - res.departT;
        } else {
          e = filter.predict(x.t);
        }
        const dm::RouteMatch m = matcher.update(e);

        const bool departed = res.wrong && res.departT >= 0 && x.t >= res.departT;
        filt.push_back(dm::distanceM(e.pos, truth));
        if (!departed) snap.push_back(dm::distanceM(m.snapped, truth));
        if (x.tunnel && !departed) {
          tf.push_back(dm::distanceM(e.pos, truth));
          ts.push_back(dm::distanceM(m.snapped, truth));
        }
        if (m.leftRoute && std::getenv("DM_TRACE_DEBUG"))
          std::fprintf(stderr, "%s t=%.0f off-route: offset %.1f m, heading diff %.0f, truth %.1f m from route\n",
                       res.name.c_str(), x.t, m.offsetM, m.headingDiffDeg, nearestDist(line, truth));
        if (m.leftRoute) {
          if (!departed) ++res.falseAlarms;
          else if (res.delay < 0) res.delay = x.t - res.departT;
        }
      }
      res.rawMed = pct(raw, 0.5);
      res.rawP95 = pct(raw, 0.95);
      res.filtMed = pct(filt, 0.5);
      res.snapMed = pct(snap, 0.5);
      res.snapP95 = pct(snap, 0.95);
      if (!tf.empty()) {
        res.tunnelMaxFilt = *std::max_element(tf.begin(), tf.end());
        res.tunnelMaxSnap = *std::max_element(ts.begin(), ts.end());
      }
      results.push_back(res);
    }
  }

  std::printf("%-20s %8s %8s %8s %8s %8s %9s %9s %6s %8s %8s\n", "drive", "raw50", "raw95", "filt50", "snap50",
              "snap95", "tunFilt", "tunSnap", "false", "found", "oldRule");
  for (const Result& r : results) {
    auto s = [](double v, bool wrong) {
      char b[16];
      if (!wrong) return std::string("-");
      if (v < 0) return std::string("MISSED");
      std::snprintf(b, sizeof b, "%.0fs", v);
      return std::string(b);
    };
    auto tun = [](double v) {
      char b[16];
      if (v < 0) return std::string("-");
      std::snprintf(b, sizeof b, "%.1fm", v);
      return std::string(b);
    };
    std::printf("%-20s %7.1fm %7.1fm %7.1fm %7.1fm %7.1fm %9s %9s %6d %8s %8s\n", r.name.c_str(), r.rawMed, r.rawP95,
                r.filtMed, r.snapMed, r.snapP95, tun(r.tunnelMaxFilt).c_str(), tun(r.tunnelMaxSnap).c_str(),
                r.falseAlarms, s(r.delay, r.wrong).c_str(), s(r.oldDelay, r.wrong).c_str());
  }

  // Targets. Change only with evidence (see docs/GPS.md).
  int failed = 0;
  auto require = [&](bool ok, const std::string& what) {
    if (!ok) {
      ++failed;
      std::printf("TARGET MISSED: %s\n", what.c_str());
    }
  };
  for (const Result& r : results) {
    const bool rough = r.name.find("rough") != std::string::npos;
    require(r.falseAlarms == 0, r.name + ": no false off-route alarms");
    if (rough) {
      if (r.wrong) require(r.delay >= 0 && r.delay <= 20.0, r.name + ": wrong turn found within 20 s");
      continue;
    }
    require(r.snapMed < r.rawMed, r.name + ": on-route position better than raw GPS (median)");
    if (r.wrong) {
      require(r.delay >= 0 && r.delay <= 20.0, r.name + ": wrong turn found within 20 s (route matcher alone)");
      require(r.oldDelay < 0 || r.delay <= r.oldDelay, r.name + ": wrong turn found no later than the old rule");
    }
    if (r.tunnelMaxSnap >= 0) require(r.tunnelMaxSnap <= 40.0, r.name + ": within 40 m all through the tunnel");
  }
  std::printf("%s (%d targets missed)\n", failed ? "FAIL" : "PASS", failed);
  return failed ? 1 : 0;
}
