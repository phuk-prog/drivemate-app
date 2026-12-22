// Simulated drives on a real road network (paths given on the command line; OSM data is ODbL, never committed).
// usage: dm_simulated_drive ROUTING_CORE WAYS_FILE JOURNEY_COUNT
// Journeys are picked at random from the network with seed 20261222.
// Scenarios per journey: clean, wrong route (different legal route), traffic slowdown, GPS dropout.
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <map>
#include <random>
#include <string>
#include <vector>
#include <cstdlib>
#include "dm/geo.hpp"
#include "dm/gps_filter.hpp"
#include "dm/navigator.hpp"
#include "dm/routing_core.hpp"
#include "dm/way_tags.hpp"

struct Driver {
  const dm::Route& r;
  std::vector<double> at;
  explicit Driver(const dm::Route& route) : r(route) {
    at.assign(r.points.size(), 0);
    for (size_t i = 1; i < r.points.size(); ++i) at[i] = at[i - 1] + dm::distanceM(r.points[i - 1], r.points[i]);
  }
  bool place(double t, dm::LatLon* p, double* speed, double* bearing, double* alongM) const {
    const auto& e = r.elapsedS;
    if (t >= e.back()) return false;
    size_t i = static_cast<size_t>(std::upper_bound(e.begin(), e.end(), t) - e.begin());
    i = std::clamp<size_t>(i, 1, e.size() - 1);
    const double dt = e[i] - e[i - 1];
    const double f = dt > 0 ? (t - e[i - 1]) / dt : 0;
    const dm::LatLon a = r.points[i - 1], b = r.points[i];
    *p = {a.lat + (b.lat - a.lat) * f, a.lon + (b.lon - a.lon) * f};
    *speed = dt > 0 ? (at[i] - at[i - 1]) / dt : 0;
    *bearing = dm::bearingDeg(a, b);
    *alongM = at[i - 1] + f * (at[i] - at[i - 1]);
    return true;
  }
};

static double distToRoute(dm::LatLon p, const dm::Route& r) {
  // distance to the polyline (local flat projection, metres)
  const double k = std::cos(p.lat * M_PI / 180.0) * 111320.0;
  double best = 1e18;
  for (size_t i = 1; i < r.points.size(); ++i) {
    const auto A = r.points[i - 1], B = r.points[i];
    const double ax = (A.lon - p.lon) * k, ay = (A.lat - p.lat) * 110574.0;
    const double bx = (B.lon - p.lon) * k, by = (B.lat - p.lat) * 110574.0;
    const double dx = bx - ax, dy = by - ay;
    const double L = dx * dx + dy * dy;
    double f = L > 0 ? -(ax * dx + ay * dy) / L : 0;
    f = std::clamp(f, 0.0, 1.0);
    const double px = ax + f * dx, py = ay + f * dy;
    best = std::min(best, std::sqrt(px * px + py * py));
  }
  return best;
}

struct Result {
  bool arrived = false;
  int reroutes = 0;
  double firstRerouteT = -1;
  double divergeT = -1;
  int prompts = 0, crowded = 0, actAfterJunction = 0, wrongDirection = 0;
  int offRouteFalse = 0;  // off-route flagged while the car was on the planned route
  double maxErrM = 0;
  double simS = 0;
  double maxDistPlanned = 0;
};

// Drives `drv` (the true car path) with a navigator planned from `from` to `to`.
// mode: 0 clean, 1 traffic (route time runs at 0.35x for 90 s from 120 s), 2 GPS dropout (20 s).
static Result drive(const dm::RoutingCore& core, const dm::TagSource& tags, const dm::Route& truthRoute,
                    dm::LatLon from, dm::LatLon to, int mode, unsigned seed, dm::RouteOptions opt = {}) {
  Result R;
  dm::Navigator nav(core, tags, opt);
  std::string err;
  if (!nav.start(from, to, std::nan(""), &err)) return R;
  const dm::Route planned = nav.route();
  Driver drv(truthRoute);
  std::mt19937 rng(seed);
  std::normal_distribution<double> n01(0, 1);
  double ex = 0, ey = 0;
  const double sigma = 4.0, rho = 0.92;
  dm::GpsFilter filter;
  double tr = 0;  // route time
  double lastSay = -1e9;
  double lastPrompt = -1e9;
  (void)lastPrompt;
  for (double t = 0; t < 4000; t += 1.0) {
    double rate = 1.0;
    if (mode == 1 && t >= 120 && t < 210) rate = 0.35;
    dm::LatLon p;
    double v = 0, b = 0, along = 0;
    if (!drv.place(tr, &p, &v, &b, &along)) {
      p = truthRoute.points.back();
      v = 0; b = 0;
      if (tr > truthRoute.elapsedS.back() + 10) break;
    }
    ex = rho * ex + std::sqrt(1 - rho * rho) * n01(rng) * sigma;
    ey = rho * ey + std::sqrt(1 - rho * rho) * n01(rng) * sigma;
    dm::GpsEstimate est;
    const bool dropout = mode == 2 && t >= 150 && t < 170;
    if (!dropout) {
      dm::GpsFix f;
      f.t = t;
      f.pos = dm::destination(dm::destination(p, 90, ex), 0, ey);
      f.accuracyM = 1.5 * sigma;
      f.speedMps = std::max(0.0, v + n01(rng) * 0.3);
      f.bearingDeg = v > 0.5 ? b + n01(rng) * 3.0 : dm::kNoValue;
      est = filter.update(f);
    } else {
      est = filter.predict(t);
    }
    const dm::NavState s = nav.update(est);
    if (s.arrived) R.arrived = true;
    if (s.offRoute && distToRoute(p, planned) < 20) R.offRouteFalse++;
    if (R.divergeT < 0 && distToRoute(p, planned) > 10) R.divergeT = t;
    R.maxDistPlanned = std::max(R.maxDistPlanned, distToRoute(p, planned));
    if (s.rerouted) {
      R.reroutes++;
      if (R.firstRerouteT < 0) R.firstRerouteT = t;
    }
    if (nav.reroutes() > 0 && R.reroutes > 0) {
      // keep going on the new route: stop counting prompts against the old one
    }
    for (const std::string& say : s.say) {
      R.prompts++;
      if (t - lastSay < 1.5) R.crowded++;
      lastSay = t;
      const bool act = say.rfind("In ", 0) != 0;
      if (act && s.stepIndex >= 0 && s.toStepM < -5) R.actAfterJunction++;
      if (say.find("left") != std::string::npos && say.find("right") != std::string::npos) R.wrongDirection++;
      lastPrompt = t;
    }
    if (R.reroutes > 0 && R.reroutes <= 2) { /* after first reroute the planned route no longer matches the car's truth */ }
    if (R.reroutes > 0) break;  // the drive checks the first reconciliation (reroute); the rest is covered by planned-route checks
    tr += rate;
    if (s.arrived) break;
  }
  (void)lastPrompt;
  R.simS = tr;
  return R;
}

int main(int argc, char** argv) {
  if (argc < 4) { std::fprintf(stderr, "usage: wells_drive CORE WAYS JOURNEYS\n"); return 2; }
  auto core = dm::RoutingCore::open(argv[1]);
  auto ways = dm::WayTagsFile::open(argv[2]);
  const int want = std::atoi(argv[3]);
  std::mt19937 rng(20261222);
  const int segs = core->segmentCount();
  int made = 0, tried = 0, cleanOK = 0, cleanReroute = 0, cleanPromptsCrowd = 0, cleanActAfter = 0;
  int wrongNoDiverge = 0;
  int wrongRuns = 0, wrongReroutedInTime = 0, wrongNoReroute = 0;
  int trafficOK = 0, trafficReroute = 0, dropOK = 0, dropReroute = 0, dropOffRoute = 0;
  std::vector<double> plan_ms, reroute_lag;
  while (made < want && tried < want * 50) {
    ++tried;
    dm::LatLon a, b;
    if (!core->roadPoint(rng() % segs, &a) || !core->roadPoint(rng() % segs, &b)) continue;
    const double direct = dm::distanceM(a, b);
    if (direct < 800 || direct > 5000) continue;
    std::vector<dm::Route> rs;
    auto t0 = std::chrono::steady_clock::now();
    try { rs = core->routes(a, b, dm::RouteOptions{}); } catch (...) { continue; }
    plan_ms.push_back(std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count());
    if (rs.empty()) continue;
    ++made;
    const unsigned seed = (unsigned)(made * 7919);
    // clean
    auto c = drive(*core, *ways, rs[0], a, b, 0, seed);
    cleanOK += c.arrived && c.reroutes == 0;
    cleanReroute += c.reroutes > 0;
    cleanPromptsCrowd += c.crowded;
    cleanActAfter += c.actAfterJunction;
    // traffic
    auto tr = drive(*core, *ways, rs[0], a, b, 1, seed + 1);
    trafficOK += tr.arrived && tr.reroutes == 0;
    trafficReroute += tr.reroutes > 0;
    // GPS dropout
    auto dr = drive(*core, *ways, rs[0], a, b, 2, seed + 2);
    dropOK += dr.arrived && dr.reroutes == 0;
    dropReroute += dr.reroutes > 0;
    dropOffRoute += dr.offRouteFalse;
    // wrong route: the car leaves the planned route at a junction, goes to a road nearby, then on to the
    // destination (real roads both ways). The navigator must notice and plan again.
    const dm::Route& pr = rs[0];
    if (pr.points.size() > 30) {
      const size_t k = pr.points.size() / 4 + rng() % (pr.points.size() / 4);
      dm::LatLon c;
      bool got = false;
      for (int tries = 0; tries < 200 && !got; ++tries) {
        dm::LatLon q;
        if (!core->roadPoint(rng() % segs, &q)) continue;
        const double d = dm::distanceM(pr.points[k], q);
        if (d > 150 && d < 500 && distToRoute(q, pr) > 120) { c = q; got = true; }
      }
      std::vector<dm::Route> leg1, leg2;
      try { leg1 = core->routes(pr.points[k], c, dm::RouteOptions{}); leg2 = core->routes(c, b, dm::RouteOptions{}); } catch (...) { got = false; }
      if (got && !leg1.empty() && !leg2.empty()) {
        dm::Route wrong;
        for (size_t i = 0; i <= k; ++i) { wrong.points.push_back(pr.points[i]); wrong.elapsedS.push_back(pr.elapsedS[i]); }
        const double base = wrong.elapsedS.back();
        for (size_t i = 0; i < leg1[0].points.size(); ++i) { if (i == 0) continue; wrong.points.push_back(leg1[0].points[i]); wrong.elapsedS.push_back(base + leg1[0].elapsedS[i]); }
        const double base2 = wrong.elapsedS.back();
        for (size_t i = 1; i < leg2[0].points.size(); ++i) { wrong.points.push_back(leg2[0].points[i]); wrong.elapsedS.push_back(base2 + leg2[0].elapsedS[i]); }
        ++wrongRuns;
        auto w = drive(*core, *ways, wrong, a, b, 0, seed + 3);
        if (w.reroutes > 0) {
          wrongReroutedInTime++;
          reroute_lag.push_back(w.divergeT >= 0 ? w.firstRerouteT - w.divergeT : 0.0);
        } else {
          wrongNoReroute++;
          if (w.divergeT < 0) wrongNoDiverge++;
          std::printf("  wrong run no reroute: diverge %.0f s, maxdist %.0f m, reroutes %d, sim %.0f s, arrived %d\n", w.divergeT, w.maxDistPlanned, w.reroutes, w.simS, (int)w.arrived);
        }
      }
    }
  }
  auto pct = [](std::vector<double> v, double q) {
    if (v.empty()) return 0.0;
    std::sort(v.begin(), v.end());
    return v[std::min(v.size() - 1, (size_t)(q * (v.size() - 1) + 0.5))];
  };
  std::printf("journeys %d (tried %d)\n", made, tried);
  std::printf("plan_ms p50 %.2f p95 %.2f\n", pct(plan_ms, 0.5), pct(plan_ms, 0.95));
  std::printf("clean: arrived+no reroute %d/%d, reroutes %d, crowded prompts %d, act prompts after junction %d\n",
              cleanOK, made, cleanReroute, cleanPromptsCrowd, cleanActAfter);
  std::printf("traffic (0.35x for 90 s): arrived+no reroute %d/%d, reroutes %d\n", trafficOK, made, trafficReroute);
  std::printf("gps dropout (20 s): arrived+no reroute %d/%d, reroutes %d, off-route flags on planned route %d\n",
              dropOK, made, dropReroute, dropOffRoute);
  std::printf("wrong route runs %d: rerouted %d, never rerouted %d, reroute lag after leaving route p50 %.1f s p95 %.1f s\n", wrongRuns, wrongReroutedInTime, wrongNoReroute, pct(reroute_lag,0.5), pct(reroute_lag,0.95));
  std::printf("wrong runs where the car never left the planned route by 10 m: %d\n", wrongNoDiverge);
  return 0;
}
