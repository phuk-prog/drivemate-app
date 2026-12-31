// exit_miss_eval CORE WAYS ROADSIDE.tsv,... JOURNEYS.tsv MOST [list]
// Exits off motorways and dual carriageways that the route takes: driven past by mistake, and taken.
#include <cstdio>
#include <iostream>

#include "dm/gps_filter.hpp"
#include "dm/navigator.hpp"
#include "sim.hpp"
using namespace dm;
using sim::Path;
int main(int c, char** v) {
  if (c < 6) return std::fprintf(stderr, "usage: see the top of exit_miss_eval.cpp\n"), 2;
  auto core = RoutingCore::open(v[1]);
  auto ways = WayTagsFile::open(v[2]);
  const std::string sp = v[3];
  const Roadside side = Roadside::read(sp);
  std::ofstream nolog;
  sim::World w{*core, *ways, side, &nolog};
  std::ifstream in(v[4]);
  std::string line;
  int most = atoi(v[5]);
  int n = 0;
  const bool list = c > 6;
  std::vector<double> late[3], after[3];
  int never[3] = {0, 0, 0}, falseOff[3] = {0, 0, 0}, taken[3] = {0, 0, 0}, early[3] = {0, 0, 0};
  struct Rx {
    const char* name;
    double sigma, bias, acc;
  };
  const Rx rx[3] = {{"good", 3, 0, 4}, {"usual", 4, 3, 6}, {"slid", 5, 8, 8}};
  while (std::getline(in, line) && n < most) {
    if (line.empty() || line[0] == '#') continue;
    std::istringstream f(line);
    std::string id, band;
    double a, b, x, y;
    f >> id >> band >> a >> b >> x >> y;
    if (!f) continue;
    Route r;
    try {
      r = core->routes({a, b}, {x, y}, {})[0];
    } catch (...) {
      continue;
    }
    Guidance g;
    try {
      g = buildGuidance(r, *ways, {x, y}, nullptr, &side);
    } catch (...) {
      continue;
    }
    for (const Step& s : g.steps) {
      if (s.type != Maneuver::ExitLeft || s.atM < 1500 || n >= most) continue;
      const size_t k = s.point;
      const Tags* inT = ways->way(r.ways[k - 1]);
      const std::string hw = inT->get("highway");
      if (hw != "motorway" && hw != "trunk") continue;
      // the main road beyond
      int64_t on = 0;
      double br = 0;
      auto e = r.exits.find((int)k);
      if (e == r.exits.end()) continue;
      for (auto& q : e->second) {
        auto* t = ways->way(q.way);
        if (t && t->get("highway") == hw) on = q.way, br = q.bearingDeg;
      }
      if (!on) continue;
      const LatLon j = r.points[k];
      Route past;
      bool ok = false;
      for (double far : {2500.0, 4000.0}) {
        try {
          RouteOptions o;
          o.headingDeg = br;
          past = core->routes(destination(j, br, 25), destination(j, br, far), o)[0];
        } catch (...) {
          continue;
        }
        if (past.ways.empty() || past.metres < 1200) continue;
        bool main = true;
        double m = 0;
        for (size_t q = 0; q + 1 < past.points.size() && m < 900; ++q) {
          m += distanceM(past.points[q], past.points[q + 1]);
          if (ways->way(past.ways[q])->get("highway") != hw) main = false;
        }
        if (main) {
          ok = true;
          break;
        }
      }
      if (!ok) continue;
      ++n;
      const Path main = sim::pathOf(r, *ways, {x, y}, &side);
      Path off;
      off.pts.push_back(j);
      for (auto& p : past.points)
        if (distanceM(off.pts.back(), p) > 1 && distanceM(j, p) > 20) off.pts.push_back(p);
      off.at.assign(off.pts.size(), 0);
      for (size_t q = 1; q < off.pts.size(); ++q) off.at[q] = off.at[q - 1] + distanceM(off.pts[q - 1], off.pts[q]);
      for (int k3 = 0; k3 < 3; ++k3)
        for (int miss = 1; miss >= 0; --miss) {
          std::mt19937 rng(n * 10 + k3 + (miss ? 0 : 5));
          std::normal_distribution<double> n01(0, 1);
          Navigator nav(*core, *ways);
          nav.setRoadside(&side);
          nav.startWith(r, {x, y});
          GpsFilter fl;
          const double sgn = rng() % 2 ? 1 : -1;
          const double lane = miss ? (rng() % 2 ? -5.4 : -1.8) : -5.4;  // left of the carriageway's middle
          double sp = hw == "motorway" ? 28 : 26, along = s.atM - 900, ex = 0, ey = 0;
          bool went = false;
          double t0 = 0;
          const Path* p = &main;
          int state = 0;
          double farT = -1;
          for (int t = 0; t < 120; ++t) {
            along += sp;
            double lateral = lane;
            if (!went && along >= s.atM) {
              went = true;
              t0 = t;
              if (miss) along -= s.atM, p = &off;
            }
            if (!miss && went) {
              lateral = -1;
              if (along - s.atM > 90) sp = std::max(14.0, sp - 1.2);
            }
            if (went && (miss ? along > std::min(1500.0, off.length() - 20) : along - s.atM > std::min(700.0, main.length() - s.atM - 30)))
              break;
            LatLon q = p->point(along);
            double h = p->bearing(along);
            ex = 0.95 * ex + 0.31 * rx[k3].sigma * n01(rng);
            ey = 0.95 * ey + 0.31 * rx[k3].sigma * n01(rng);
            GpsFix fx;
            fx.t = t;
            fx.pos = destination(destination(destination(q, h + 90, lateral + sgn * rx[k3].bias), 90, ex), 0, ey);
            fx.accuracyM = rx[k3].acc;
            fx.speedMps = sp + 0.2 * n01(rng);
            fx.bearingDeg = std::fmod(h + 1.5 * n01(rng) + 360, 360);
            
            if (miss && went && farT < 0) {
              double aa, oo;
              if (!sim::placeOn(main, q, std::nan(""), &aa, &oo, s.atM - 100, s.atM + 2500) || oo > 12) farT = t;
            }
            const NavState st = nav.update(fl.update(fx));
            if (st.rerouted || st.offRoute) {
              if (!went) {
                ++early[k3];
                state = 1;
                break;
              }
              if (miss) {
                late[k3].push_back(t - t0);
                after[k3].push_back(farT < 0 ? -1 : t - farT);
                state = 1;
                if (list && t - t0 >= 8)
                  printf("late %.0f %s %d %.5f,%.5f %s\n", t - t0, rx[k3].name, n, j.lat, j.lon, st.why ? st.why : "");
              } else {
                ++falseOff[k3];
                state = 1;
                if (list) printf("false %s %d %.5f,%.5f %.0f %s\n", rx[k3].name, n, j.lat, j.lon, t - t0, st.why ? st.why : "");
              }
              break;
            }
          }
          if (!miss) ++taken[k3];
          if (miss && !state) ++never[k3];
        }
    }
  }
  for (int k = 0; k < 3; ++k) {
    printf("after 12 m apart: median %.0f, 90%% %.0f | ", sim::pct(after[k], .5), sim::pct(after[k], .9));
    printf("%-6s missed %zu: median %.0f s, 90%% %.0f s, worst %.0f, never %d | taken %d: false %d | early %d\n", rx[k].name,
           late[k].size(), sim::pct(late[k], .5), sim::pct(late[k], .9), sim::pct(late[k], 1), never[k], taken[k], falseOff[k], early[k]);
  }
  std::vector<double> all;
  int no = 0, wrong = 0;
  for (int k = 0; k < 3; ++k) all.insert(all.end(), late[k].begin(), late[k].end()), no += never[k], wrong += falseOff[k] + early[k];
  std::printf("METRIC exit_miss.noticed_median_s %.1f\nMETRIC exit_miss.noticed_p90_s %.1f\nMETRIC exit_miss.never %d\nMETRIC exit_miss.false_alarms %d\n", sim::pct(all, .5), sim::pct(all, .9), no, wrong);
}
