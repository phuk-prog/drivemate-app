// exits_eval CORE WAYS ROADSIDE.tsv,... [MOST=1000] [LIST.tsv]
//
// Ways off motorways and dual carriageways, each once, from random journeys all over the UK, driven at the road's own pace with a phone's
// GPS error. Is each called, is the last word out in time to be in the lane for it, and is a lane ever lit that does not lead there?
#include <cstdio>
#include <iostream>
#include <map>
#include <set>

#include "dm/call_timing.hpp"
#include "dm/gps_filter.hpp"
#include "dm/navigator.hpp"
#include "sim.hpp"
using namespace dm;

int main(int c, char** v) {
  if (c < 4) return std::fprintf(stderr, "usage: see the top of exits_eval.cpp\n"), 2;
  const auto core = RoutingCore::open(v[1]);
  const auto ways = WayTagsFile::open(v[2]);
  const Roadside side = Roadside::read(v[3]);
  const int most = c > 4 ? std::atoi(v[4]) : 1000;
  std::FILE* list = c > 5 ? std::fopen(v[5], "w") : nullptr;
  const LatLon towns[] = {{53.48, -2.24}, {52.48, -1.9},  {51.5, -0.12},  {53.8, -1.55},  {53.4, -2.97},  {51.45, -2.59}, {52.95, -1.15},
                          {53.38, -1.47}, {54.97, -1.61}, {55.86, -4.25}, {55.95, -3.19}, {51.48, -3.18}, {50.9, -1.4},   {52.63, 1.29},
                          {52.2, 0.12},   {50.72, -3.53}, {53.0, -2.18},  {52.4, -1.51},  {54.6, -1.2},   {53.76, -2.7},  {51.75, -1.25},
                          {52.04, -0.76}, {51.88, 0.9},   {53.23, -0.54}, {51.27, 0.52},  {54.59, -5.93}, {56.46, -2.97}, {53.2, -3.0}};
  std::mt19937 rnd(20261231);
  std::uniform_real_distribution<double> u(-0.2, 0.2);
  std::set<int64_t> seen;
  int exits = 0, never = 0, wrong = 0, lit = 0, known = 0, lateForLane = 0, lateForSplit = 0, shortBeforeLane = 0;
  std::vector<double> lane, split, before, words;
  for (int n = 0; n < 6000 && exits < most; ++n) {
    LatLon a = towns[rnd() % 28], b = towns[rnd() % 28];
    a.lat += u(rnd), a.lon += u(rnd), b.lat += u(rnd), b.lon += u(rnd);
    if (distanceM(a, b) < 8000 || distanceM(a, b) > 160000) continue;
    Route r;
    Guidance g;
    try {
      r = core->routes(a, b, {})[0];
      g = buildGuidance(r, *ways, r.points.back(), nullptr, &side);
    } catch (const std::exception&) {
      continue;
    }
    bool pathMade = false;
    sim::Path path;
    for (size_t k = 1; k < g.steps.size() && exits < most; ++k) {
      const Step& s = g.steps[k];
      if ((s.type != Maneuver::ExitLeft && s.type != Maneuver::ExitRight) || s.point < 1) continue;
      const double from = std::max(s.atM - 2600.0, std::max(g.steps[k - 1].atM, g.steps[k - 1].leaveAtM) + 30.0);
      if (s.atM - from < 1200.0 || !seen.insert(r.ways[static_cast<size_t>(s.point)]).second) continue;
      if (!pathMade) path = sim::pathOf(r, *ways, r.points.back(), &side), pathMade = true;
      ++exits;
      const double ready = readyAtM(s), opens = s.atM - ready;
      if (opens > 0) ++known, lane.push_back(opens);
      Navigator nav(*core, *ways);
      nav.setRoadside(&side);
      nav.startWith(r, r.points.back());
      GpsFilter filter;
      std::normal_distribution<double> n01(0, 1);
      double along = from, ex = 0, ey = 0, lastEnd = -1;
      std::string last, all;
      bool bad = false, showed = false;
      for (int t = 0; along < s.atM + 5 && t < 400; ++t) {
        const double sp = std::max(8.0, path.mps(along)), h = path.bearing(along);
        ex = 0.95 * ex + 0.31 * 4 * n01(rnd), ey = 0.95 * ey + 0.31 * 4 * n01(rnd);
        GpsFix f;
        f.t = t, f.pos = destination(destination(path.point(along), 90, ex), 0, ey), f.accuracyM = 6, f.speedMps = sp + 0.2 * n01(rnd), f.bearingDeg = std::fmod(h + 2 * n01(rnd) + 360, 360);
        const NavState st = nav.update(filter.update(f));
        const auto& steps = nav.guidance().steps;
        if (st.rerouted) break;
        if (st.stepIndex == static_cast<int>(k) && st.passIndex < 0 && st.toStepM <= st.laneRangeM && st.laneStage >= 0) {
          const Step& now = steps[k];
          const LaneHint& l = now.stages.empty() ? now.lanes : now.stages[static_cast<size_t>(st.laneStage)].lanes;
          if (!l.use.empty()) {
            showed = true;
            // The outermost lane that is not for buses leads off, always.
            const bool left = s.type == Maneuver::ExitLeft;
            size_t q = left ? 0 : l.use.size() - 1;
            while (l.arrows[q] == "bus" && (left ? q + 1 < l.use.size() : q > 0)) left ? ++q : --q;
            bad |= !l.use[q];
          }
        }
        for (const std::string& say : st.say) {
          const auto cue = nav.cueOf(say);
          if (cue.step != static_cast<int>(k)) continue;
          last = say, lastEnd = along + sp * (0.5 + sayingS(say));
          words.push_back(sayingS(say));
          char num[40];
          std::snprintf(num, sizeof num, " | %.0f: ", s.atM - along);
          all += num + say;
        }
        along += sp;
      }
      lit += showed, wrong += bad;
      if (lastEnd < 0) ++never;
      else {
        before.push_back(ready - lastEnd), split.push_back(s.atM - lastEnd);
        const double sp = path.mps(ready);
        lateForLane += ready - lastEnd < 0, lateForSplit += s.atM - lastEnd < sp * 4.0, shortBeforeLane += ready - lastEnd < sp * 4.0;
      }
      if (list) std::fprintf(list, "%.6f\t%.6f\t%lld\topens %.0f\tlast word %.0f before the lane, %.0f before the roads part\t%s%s\t%s\n", r.points[static_cast<size_t>(s.point)].lat, r.points[static_cast<size_t>(s.point)].lon,
                             static_cast<long long>(r.ways[static_cast<size_t>(s.point)]), opens, ready - lastEnd, s.atM - lastEnd, bad ? "WRONG LANE " : "", lastEnd < 0 ? "NEVER" : "", all.c_str());
    }
  }
  std::printf("%d ways off, %d never called. Lanes lit at %d, a wrong one at %d\n", exits, never, lit, wrong);
  std::printf("the lane for it opens on the map at %d: median %.0f m before the roads part, 10%% %.0f, 90%% %.0f\n", known, sim::pct(lane, 0.5), sim::pct(lane, 0.1), sim::pct(lane, 0.9));
  std::printf("last word before the lane opens (or the roads part, where that is not known): median %.0f m, 10%% %.0f, 1%% %.0f; after it opens: %d, under 4 s before it: %d\n",
              sim::pct(before, 0.5), sim::pct(before, 0.1), sim::pct(before, 0.01), lateForLane, shortBeforeLane);
  std::printf("last word before the roads part: median %.0f m, 10%% %.0f; under 4 s: %d\n", sim::pct(split, 0.5), sim::pct(split, 0.1), lateForSplit);
  std::printf("METRIC exits.driven %d\nMETRIC exits.never_called %d\nMETRIC exits.wrong_lane %d\nMETRIC exits.last_word_after_lane %d\nMETRIC exits.last_word_under_4s %d\n", exits, never, wrong, lateForLane, shortBeforeLane);
  if (list) std::fclose(list);
  return exits < most / 2 || never || wrong;
}
