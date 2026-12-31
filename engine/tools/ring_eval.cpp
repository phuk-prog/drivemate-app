// ring_eval CORE WAYS ROADSIDE.tsv,... ROUNDABOUTS.txt EACH OFFSET [list]
// Drives round every roundabout with bad GPS, stops half way round and missed exits, and marks every word against where the car really is.
#include <cstdio>
#include <iostream>
#include <map>
#include <regex>
#include <set>

#include "dm/gps_filter.hpp"
#include "dm/navigator.hpp"
#include "sim.hpp"
using namespace dm;
using sim::Path;
int num(const std::string& s) {
  std::smatch m;
  if (std::regex_search(s, m, std::regex("(\\d+)(st|nd|rd|th) exit"))) return stoi(m[1]);
  return 0;
}
int main(int c, char** v) {
  if (c < 7) return std::fprintf(stderr, "usage: see the top of ring_eval.cpp\n"), 2;
  auto core = RoutingCore::open(v[1]);
  auto ways = WayTagsFile::open(v[2]);
  const std::string sp = v[3];
  const Roadside side = Roadside::read(sp);
  std::ifstream in(v[4]);
  const int skip = atoi(v[5]), off = atoi(v[6]);
  const bool list = c > 7;
  double la, lo;
  int ring = 0;
  std::set<std::pair<int64_t, int64_t>> seen;
  struct Rx {
    const char* n;
    double sigma, bias, acc;
  };
  const Rx rx[3] = {{"good", 3, 0, 4}, {"usual", 4.5, 3, 7}, {"poor", 7, 9, 14}};
  std::map<std::string, int> N;
  std::map<std::string, int> E;
  std::map<std::string, int> shown;
  auto err = [&](const std::string& k, const std::string& d) {
    ++E[k];
    if (list && shown[k]++ < 10) printf("  %s: %s\n", k.c_str(), d.c_str());
  };
  while (in >> la >> lo) {
    if (ring++ % skip != off) continue;
    std::mt19937 rng(ring);
    for (int a = 0; a < 360; a += 60)
      for (int b = 30; b < 390; b += 60) {
        Route r;
        try {
          r = core->routes(destination({la, lo}, a, 700), destination({la, lo}, b, 700), {})[0];
        } catch (...) {
          continue;
        }
        if (r.metres > 5000) continue;
        Guidance g;
        try {
          g = buildGuidance(r, *ways, r.points.back(), nullptr, &side);
        } catch (...) {
          continue;
        }
        int k = -1;
        for (size_t i = 1; i < g.steps.size(); ++i)
          if (g.steps[i].type == Maneuver::Roundabout && g.steps[i].roundaboutExit >= 1 &&
              distanceM(r.points[g.steps[i].point], {la, lo}) < 250 && g.steps[i].atM > 150 && g.steps[i].leaveAtM + 80 < r.metres) {
            k = (int)i;
            break;
          }
        if (k < 0) continue;
        const Step st = g.steps[k];
        size_t q = st.point;
        while (q < r.ways.size() && g.pointAtM[q] < st.leaveAtM - .5) ++q;
        if (q >= r.ways.size() || !seen.insert({r.ways[st.point - 1], r.ways[q]}).second) continue;
        ++N["ways through"];
        N["plans"] += st.ring.known;
        const Path p = sim::pathOf(r, *ways, r.points.back(), &side);
        for (int x = 0; x < 3; ++x)
          for (int stop = 0; stop < 4; ++stop) {  // 0 none, 1 before it, 2 half way round
            if (stop && x == 2) continue;
            const bool miss = stop == 3;
            Path again;
            if (miss) {
              auto e = r.exits.find((int)q);
              if (e == r.exits.end()) continue;
              bool ok = false;
              for (auto& o : e->second) {
                auto* tg = ways->way(o.way);
                const auto j = tg->get("junction");
                if (j != "roundabout" && j != "circular") continue;
                try {
                  RouteOptions op;
                  op.headingDeg = o.bearingDeg;
                  Route z = core->routes(destination(r.points[q], o.bearingDeg, 6), r.points.back(), op)[0];
                  if (z.points.size() > 3 && distanceM(z.points[0], r.points[q]) < 30 &&
                      bearingDiffDeg(bearingDeg(z.points[0], z.points[1]), o.bearingDeg) < 60) {
                    again = sim::pathOf(z, *ways, r.points.back(), &side);
                    ok = again.length() > 150;
                  }
                } catch (...) {
                }
              }
              if (!ok) continue;
              ++N["missed exits"];
            }
            bool off2 = false;
            int mv = 0;
            ++N["drives"];
            std::normal_distribution<double> n01(0, 1);
            const double sg = rng() % 2 ? 1 : -1;
            Navigator nav(*core, *ways);
            nav.setRoadside(&side);
            nav.startWith(r, r.points.back());
            GpsFilter fl;
            double along = std::max(0.0, std::min(st.atM - 300, 40.0)), ex = 0, ey = 0, vv = p.mps(along);
            int stood = 0;
            bool heard = false, next = false, gone = false;
            double talk = -1;
            std::string lastTxt;
            const Path* P = &p;
            const double stopAt = stop == 1 ? st.atM - 12 : (st.atM + st.leaveAtM) / 2;
            for (int t = 0; t < 700; ++t) {
              double tgt = std::min(P->mps(along + vv), off2 || (along > st.atM - 40 && along < st.leaveAtM) ? 9.0 : 22.0);
              if (stop && !miss && stood < 25 && along < stopAt) {
                tgt = std::min(tgt, std::sqrt(std::max(0.0, 2 * 2.0 * (stopAt - along - 1))));
              }
              vv += std::clamp(tgt - vv, -3.5, 1.8);
              if (stop && !miss && stood < 25 && stopAt - along < 3) {
                vv = 0;
                ++stood;
              }
              vv = std::max(0.0, vv);
              along += vv;
              if (miss && !off2 && along >= st.leaveAtM - 3) {
                off2 = true;
                P = &again;
                along = 0;
              }
              if (off2 && vv > 2) ++mv;
              if (off2 && (mv > 25 || along > again.length() - 20)) {
                {
                  double aa, oo;
                  const LatLon z = again.point(along);
                  if (sim::placeOn(p, z, again.bearing(along), &aa, &oo) && oo < 12) {
                    ++N["came round again, back on the route"];
                    break;
                  }
                }
                ++N[again.length() < 260 ? "missed, short way" : "missed, long way"];
                err("missed exit never noticed", std::to_string(la) + "," + std::to_string(lo) + " " + rx[x].n + " " +
                                                     std::to_string((int)mv) + " s, " + std::to_string((int)along) + " m on");
                break;
              }
              if (!off2)
                if (along > st.leaveAtM + 70 || along > p.length() - 15) {
                  gone = along > st.leaveAtM;
                  break;
                }
              const LatLon l = P->point(along);
              const double h = P->bearing(along);
              ex = .95 * ex + .31 * rx[x].sigma * n01(rng);
              ey = .95 * ey + .31 * rx[x].sigma * n01(rng);
              GpsFix f;
              f.t = t;
              f.pos = destination(destination(destination(l, h + 90, sg * rx[x].bias), 90, ex), 0, ey);
              f.accuracyM = rx[x].acc;
              f.speedMps = std::max(0.0, vv + .2 * n01(rng));
              f.bearingDeg = vv > .7 ? std::fmod(h + 3 * n01(rng) + 360, 360) : kNoValue;
              const NavState s = nav.update(fl.update(f));
              char w[160];
              snprintf(w, 160, "%.5f,%.5f %s stop %d at %+.0f of %.0f, exit %d, v %.0f", la, lo, rx[x].n, stop, along - st.atM,
                       st.leaveAtM - st.atM, st.roundaboutExit, vv);
              const std::string at = w;
              if (off2) {
                for (auto& q2 : s.say)
                  if (q2.find("next exit") != std::string::npos && along > 8 && !s.rerouted) {
                    err("told of an exit already missed", at + " | " + q2);
                  }
                if (s.rerouted || s.offRoute) {
                  ++N["missed exit noticed"];
                  N["seconds to notice, sum"] += mv;
                  if (mv > 10) err("missed exit noticed after 10 s", at + " " + std::to_string(mv));
                  break;
                }
                continue;
              }
              if (s.rerouted || s.offRoute) {
                err(std::string("needless new route") + (t < 30 ? " at the start" : ""),
                    at + " | " + std::string(s.why ? s.why : "") + " off " + std::to_string((int)s.match.offsetM));
                gone = false;
                heard = true;
                break;
              }
              int passed = 0, maybe = 0;
              for (double m : st.roundaboutExitsAtM) maybe += m < st.leaveAtM - 1 && std::fabs(m - along) < 4;
              for (double m : st.roundaboutExitsAtM)
                if (m < st.leaveAtM - 1 && m < along) ++passed;
              for (const auto& txt : s.say) {
                const double says = .3 + txt.size() / 14.0;
                if (t < talk - 0.6 && txt.find("camera") == std::string::npos) err("talks over itself", at + " | " + lastTxt + " / " + txt);
                talk = std::max<double>(t, talk) + says;
                const std::string was = lastTxt;
                lastTxt = txt;
                const bool mine = txt.find("roundabout, take") != std::string::npos || txt.rfind("At the roundabout", 0) == 0;
                if (mine && along > st.atM - 500 && along < st.atM + 3) heard = true;
                if (txt.find("next exit") != std::string::npos) {
                  next = true;
                  ++N["next exit said"];
                  if (along < st.atM - 5) continue;
                  if (passed != st.roundaboutExit - 1 && !maybe)
                    err("next exit at the wrong place", at + " passed " + std::to_string(passed) + " | " + txt);
                  if ((st.leaveAtM - along) / std::max(vv, 3.0) < says)
                    err("next exit too late", at + " " + std::to_string((int)(st.leaveAtM - along)) + " m | " + txt);
                  if (txt.rfind("Use", 0) == 0) {
                    ++N["lanes at the way out said"];
                  }
                } else if (along > st.atM - 5 && txt.find("exit from here") != std::string::npos) {
                  if (num(txt) != st.roundaboutExit - passed && !maybe)
                    err("wrong count from here", at + " passed " + std::to_string(passed) + " | " + txt);
                } else if (along > st.atM + 8 && along < st.leaveAtM - 3 && mine && num(txt) == st.roundaboutExit && passed > 0 &&
                           txt.find("next roundabout") == std::string::npos)
                  err("full count said when some are passed", at + " passed " + std::to_string(passed) + " | " + txt);
              }
            }
            if (gone && !heard)
              err("roundabout never said", std::to_string(la) + "," + std::to_string(lo) + " " + rx[x].n + " stop " + std::to_string(stop) +
                                               " exit " + std::to_string(st.roundaboutExit));
          }
      }
  }
  for (auto& [a, b] : N) printf("%s %d\n", a.c_str(), b);
  puts("-- errors");
  for (auto& [a, b] : E) printf("%s %d\n", a.c_str(), b);
  for (const char* k :
       {"next exit at the wrong place", "next exit too late", "wrong count from here", "needless new route", "roundabout never said"}) {
    std::string m = k;
    for (char& ch : m)
      if (ch == ' ') ch = '_';
    printf("METRIC ring.%s %d\n", m.c_str(), E.count(k) ? E[k] : 0);
  }
  printf("METRIC ring.drives %d\n", N["drives"]);
}
