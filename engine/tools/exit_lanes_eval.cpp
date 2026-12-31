// exit_lanes_eval CORE WAYS
// Another provider's lanes put before every way off to the left on random journeys, right ones and wrong ones, ending 5 to 590 m short of
// it: the card must stay on the exit and light the lane that leads there.
#include <cstdio>
#include <random>

#include "dm/guidance.hpp"
#include "dm/provider.hpp"
#include "dm/routing_core.hpp"
using namespace dm;
int main(int c, char** v) {
  if (c < 3) return std::fprintf(stderr, "usage: see the top of exit_lanes_eval.cpp\n"), 2;
  auto r = RoutingCore::open(v[1]);
  auto t = WayTagsFile::open(v[2]);
  const LatLon towns[] = {{53.48, -2.24}, {52.48, -1.9},  {51.5, -0.12},  {53.8, -1.55},  {53.4, -2.97},  {51.45, -2.59}, {52.95, -1.15},
                          {53.38, -1.47}, {54.97, -1.61}, {55.86, -4.25}, {55.95, -3.19}, {51.48, -3.18}, {50.9, -1.4},   {52.63, 1.29},
                          {52.2, 0.12},   {50.72, -3.53}, {53.0, -2.18},  {52.4, -1.51},  {54.6, -1.2},   {53.76, -2.7},  {51.75, -1.25},
                          {52.04, -0.76}, {51.88, 0.9},   {53.23, -0.54}, {51.27, 0.52}};
  std::mt19937 rnd(7);
  std::uniform_real_distribution<double> u(-0.12, 0.12);
  long exits = 0, cases = 0, straight = 0, wrong = 0, none = 0, real = 0, agree = 0, wrongStages = 0;
  for (int n = 0; n < 260; ++n) {
    LatLon a = towns[rnd() % 25], b = towns[rnd() % 25];
    a.lat += u(rnd);
    a.lon += u(rnd);
    b.lat += u(rnd);
    b.lon += u(rnd);
    if (distanceM(a, b) < 8000 || distanceM(a, b) > 220000) continue;
    Route x;
    Guidance g0;
    try {
      RouteOptions o;
      x = r->routes(a, b, o)[0];
      g0 = buildGuidance(x, *t, x.points.back(), nullptr, nullptr);
    } catch (...) {
      continue;
    }
    for (size_t k = 0; k < g0.steps.size(); ++k) {
      const Step& s = g0.steps[k];
      if (s.type != Maneuver::ExitLeft || s.atM < 1500) continue;
      ++exits;
      for (double before : {5., 30., 55., 70., 90., 110., 170., 240., 320., 450., 590.})
        for (int mode = 0; mode < 3; ++mode) {
          if (k && s.atM - before - 60 < std::max(g0.steps[k - 1].atM, g0.steps[k - 1].leaveAtM)) continue;
          bool between = false;
          for (auto* m : {&x.exits, &x.barred})
            for (auto& [p, e] : *m)
              if (!e.empty() && g0.pointAtM[p] > s.atM - before - 60 && g0.pointAtM[p] < s.atM - 5) between = true;
          if (between) {
            ++real;
            continue;
          }
          Guidance g = g0;
          LaneStretch l;
          l.fromM = s.atM - before - 400;
          l.toM = s.atM - before;
          l.lanes.arrows = {"left", "through", "through", "through"};
          l.lanes.use = mode == 0   ? std::vector<bool>{false, true, false, false}
                        : mode == 1 ? std::vector<bool>{false, true, true, true}
                                    : std::vector<bool>{true, false, false, false};
          useProvider(x, g, {}, {l});
          ++cases;
          for (auto& p : g.passes)
            if (p.atM > s.atM - before - 5 && p.atM < s.atM + 5 && !p.ring && p.lanes.use.size() == 4 && p.lanes.arrows[0] == "left")
              ++straight;
          const auto& q = g.steps[k];
          if (q.lanes.use.empty())
            ++none;
          else if (!q.lanes.use[0])
            ++wrong;
          for (auto& st : q.stages)
            if (!st.lanes.use.empty() && !st.lanes.use[0] && st.fromM >= l.fromM) ++wrongStages;
          if (q.lanes.arrows == l.lanes.arrows) ++agree;
        }
    }
  }
  printf(
      "%ld exits, %ld cases (%ld left out: a real junction between)\nextra straight-on cards %ld, exit lanes without the left one %ld, "
      "none %ld, stages wrong %ld, painted lanes used %ld\n",
      exits, cases, real, straight, wrong, none, wrongStages, agree);
  printf("METRIC exit_lanes.exits %ld\nMETRIC exit_lanes.straight_on_cards %ld\nMETRIC exit_lanes.wrong_lane %ld\n", exits, straight,
         wrong + wrongStages);
  return exits < 300 || straight || wrong || wrongStages;
}
