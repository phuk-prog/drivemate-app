// screen_eval CORE WAYS JOURNEYS.tsv ROADSIDE.tsv,... [--log OUT.txt]
//
// Watches the driving screen for whole drives, twice a second, and scores what the driver sees and hears together:
// does the panel flicker, are the lanes up long enough, does the voice name lanes that are on the screen, does the
// distance only count down, do the arrival time and the speed limit sign hold still. Drives the route DriveMate
// planned, at that road's usual speed, with phone-like GPS error.

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <map>
#include <random>
#include <sstream>
#include <string>
#include <vector>

#include "dm/gps_filter.hpp"
#include "dm/navigator.hpp"
#include "dm/roadside.hpp"
#include "dm/trip_time.hpp"

namespace {

double pct(std::vector<double> v, double q) {
  if (v.empty()) return 0;
  std::sort(v.begin(), v.end());
  return v[static_cast<size_t>(q * static_cast<double>(v.size() - 1) + 0.5)];
}

struct Score {
  int drives = 0, arrived = 0, panels = 0, flickers = 0, lanePanels = 0, laneShort = 0, laneWords = 0, laneWordsWrong = 0, wentUp = 0, wentBack = 0,
      etaJumps = 0, signs = 0, signBlips = 0, prompts = 0, busy = 0, reroutes = 0, steps = 0, unseen = 0, stale = 0, leaving = 0, leavingUnsaid = 0, fastPanels = 0, fastWrong = 0;
  double miles = 0, seconds = 0;
  std::vector<double> laneFor;  // seconds the lanes for a turn were up before it
  std::vector<std::string> log;
  void add(const Score& o) {
    for (int Score::*x : {&Score::drives, &Score::arrived, &Score::panels, &Score::flickers, &Score::lanePanels, &Score::laneShort, &Score::laneWords, &Score::laneWordsWrong, &Score::wentUp, &Score::wentBack, &Score::etaJumps, &Score::signs, &Score::signBlips, &Score::prompts, &Score::busy, &Score::reroutes, &Score::steps, &Score::unseen, &Score::stale, &Score::leaving, &Score::leavingUnsaid, &Score::fastPanels, &Score::fastWrong})
      this->*x += o.*x;
    miles += o.miles;
    seconds += o.seconds;
    laneFor.insert(laneFor.end(), o.laneFor.begin(), o.laneFor.end());
    log.insert(log.end(), o.log.begin(), o.log.end());
  }
};

struct World {
  const dm::RoutingCore& core;
  const dm::TagSource& tags;
  const dm::Roadside& roadside;
};

// What the panel shows, as DriveScreen.kt decides it.
struct Panel {
  char kind = 'c';  // c: turn card, l: the lanes for the turn, s: the lanes for straight on
  int index = -1;
  bool operator==(const Panel&) const = default;
};

Score drive(const World& w, const std::string& id, dm::LatLon from, dm::LatLon to, unsigned seed) {
  Score sc;
  dm::Navigator nav(w.core, w.tags);
  nav.setRoadside(&w.roadside);
  std::string why;
  if (!nav.start(from, to, std::nan(""), &why)) return sc;
  sc.drives = 1;
  const dm::Route r = nav.route();
  const dm::Guidance g = nav.guidance();
  const std::vector<double> at = g.pointAtM, elapsed = dm::driveTiming(r, g);
  sc.miles = at.back() / 1609.344;
  sc.steps = static_cast<int>(g.steps.size()) - 2;
  auto note = [&](double along, const std::string& what) {
    const size_t i = std::min(r.points.size() - 1, static_cast<size_t>(std::lower_bound(at.begin(), at.end(), along) - at.begin()));
    char b[96];
    std::snprintf(b, sizeof b, " @%.0f %.5f,%.5f ", along, r.points[i].lat, r.points[i].lon);
    sc.log.push_back(id + b + what);
  };
  dm::GpsFilter filter;
  std::mt19937 rng(seed);
  std::normal_distribution<double> gauss(0, 1);
  double e = 0, n = 0, speed = 0;
  Panel shown, before;
  double shownSince = 0, lastTo = 1e9, lastEta = -1, signSince = 0;
  int sign = -1, lastStep = -1, signBefore = -1;
  std::map<int, double> lanesFrom;  // step: when its lanes came up
  std::map<int, bool> seen, told;  // steps on the screen; passes whose lanes were said
  size_t passed = 0;
  std::map<int, int> wrongFor;
  std::vector<double> said;
  // A car cannot change speed at once: the usual pace, every 5 m, within what brakes and engine do.
  constexpr double kCell = 5.0;
  std::vector<double> pace;
  {
    size_t i = 1;
    const auto timeAt = [&](double m) {
      while (i + 1 < at.size() && at[i] < m) ++i;
      const double len = at[i] - at[i - 1];
      return elapsed[i - 1] + (len > 0 ? std::clamp((m - at[i - 1]) / len, 0.0, 1.0) : 1.0) * (elapsed[i] - elapsed[i - 1]);
    };
    double prev = 0;
    for (double m = kCell; m < at.back() + kCell; m += kCell) {
      const double now = timeAt(std::min(m, at.back()));
      pace.push_back(std::clamp(kCell / std::max(0.05, now - prev), 1.0, 33.0));
      prev = now;
    }
    pace.back() = 1.5;
    for (size_t k = pace.size(); k-- > 1;) pace[k - 1] = std::min(pace[k - 1], std::sqrt(pace[k] * pace[k] + 2 * 2.5 * kCell));
    pace[0] = std::min(pace[0], 3.0);
    for (size_t k = 1; k < pace.size(); ++k) pace[k] = std::min(pace[k], std::sqrt(pace[k - 1] * pace[k - 1] + 2 * 1.5 * kCell));
  }
  double along = 0;
  size_t i = 1;
  const double end = 3 * elapsed.back() + 600;
  for (double t = 0; t <= end; t += 0.5) {
    speed = along >= at.back() ? 0.0 : pace[std::min(pace.size() - 1, static_cast<size_t>(along / kCell))];
    along = std::min(at.back(), along + 0.5 * speed);
    while (i + 1 < at.size() && at[i] < along) ++i;
    const dm::LatLon a = r.points[i - 1], b = r.points[i];
    const double len = at[i] - at[i - 1], f = len > 0 ? std::clamp((along - at[i - 1]) / len, 0.0, 1.0) : 1;
    const dm::LatLon car{a.lat + (b.lat - a.lat) * f, a.lon + (b.lon - a.lon) * f};
    dm::GpsEstimate est;
    if (std::fmod(t, 1.0) == 0.0) {
      e = 0.95 * e + 1.2 * gauss(rng);
      n = 0.95 * n + 1.2 * gauss(rng);
      dm::GpsFix fix;
      fix.t = t;
      fix.pos = dm::destination(dm::destination(car, 90, 0.01 + e), 0, n);
      fix.accuracyM = 6;
      fix.speedMps = std::max(0.0, speed + 0.3 * gauss(rng));
      fix.bearingDeg = speed > 1 ? std::fmod(dm::bearingDeg(a, b) + 3 * gauss(rng) + 360, 360) : std::nan("");
      est = filter.update(fix);
    } else {
      est = filter.predict(t);
    }
    if (!est.valid) continue;
    const dm::NavState s = nav.update(est);
    if (!s.active) continue;
    sc.reroutes += s.rerouted;
    if (s.arrived) {
      sc.arrived = 1;
      break;
    }
    if (s.rerouted || s.offRoute || s.stepIndex < 0 || nav.reroutes() > 0) continue;  // another route: the indexes are its own
    sc.seconds += 0.5;

    // The panel.
    const dm::Step& st = g.steps[static_cast<size_t>(s.stepIndex)];
    Panel p{'c', s.stepIndex};
    if (s.passIndex >= 0) p = {'s', s.passIndex};
    else if (!st.lanes.arrows.empty() && s.toStepM > 0 && s.toStepM <= s.laneRangeM) p = {'l', s.stepIndex};
    const dm::LaneHint* up = p.kind == 's' ? dm::lanesAt(g.passes[static_cast<size_t>(p.index)].lanes, g.passes[static_cast<size_t>(p.index)].stages, s.match.alongM)
                                           : dm::lanesAt(st.lanes, st.stages, s.match.alongM);
    if (p.kind == 'l' && !up) p.kind = 'c';
    // On a motorway (not its slip roads, which widen at their end), away from where the number changes: are the lanes on the screen the lanes on the road?
    if (p.kind != 'c' && up && w.tags.way(r.ways[i - 1])->get("highway") == "motorway") {
      const auto count = [&](double m) {
        const size_t k = static_cast<size_t>(std::lower_bound(at.begin(), at.end(), m) - at.begin());
        if (k < 1 || k >= at.size()) return 0;
        // Arrows painted lane by lane are surer than the bare number, unless they are for fewer lanes: then one was missed
        // (so in photos of the M6 at junction 21A and the A1(M) at Bramham).
        const dm::Tags& t = *w.tags.way(r.ways[k - 1]);
        const std::string& paint = t.get("turn:lanes");
        const int number = std::atoi(t.get("lanes").c_str());
        return paint.empty() ? number : std::max(number, static_cast<int>(std::count(paint.begin(), paint.end(), '|')) + 1);
      };
      const int road = count(along);
      if (road > 0 && road == count(along - 40) && road == count(along + 40)) {
        ++sc.fastPanels;
        if (road != static_cast<int>(up->arrows.size())) {
          ++sc.fastWrong;
          if (!wrongFor[p.kind == 's' ? -1 - p.index : p.index]++) note(along, "LANES on the screen " + std::to_string(up->arrows.size()) + ", on the road " + std::to_string(road) + " (" + p.kind + ")");
        }
      }
    }
    if (!(p == shown)) {
      ++sc.panels;
      // Up for under 2.5 s, and not because the car passed the place it was about.
      if (t > 5 && t - shownSince < 2.5 && shown.index >= 0) {
        const double was = shown.kind == 's' ? g.passes[static_cast<size_t>(shown.index)].atM : std::max(g.steps[static_cast<size_t>(shown.index)].atM, g.steps[static_cast<size_t>(shown.index)].leaveAtM);
        const bool passed = along > was - 25;
        if (!passed || (p == before && !passed)) {
          ++sc.flickers;
          note(along, std::string("FLICKER ") + shown.kind + std::to_string(shown.index) + " to " + p.kind + std::to_string(p.index) + " after " + std::to_string(t - shownSince).substr(0, 3) + " s");
        }
      }
      before = shown;
      shown = p;
      shownSince = t;
      if (p.kind == 'l' && !lanesFrom.count(p.index)) lanesFrom[p.index] = t;
    }
    if (p.kind != 's') seen[s.stepIndex] = true;
    if (p.kind == 's')
      for (const std::string& text : s.say) told[p.index] |= text.find(" to stay on ") != std::string::npos || text.find("straight on") != std::string::npos;
    // A motorway lane that people are in has left the road: were they told?
    for (; passed < g.passes.size() && g.passes[passed].atM < along; ++passed) {
      const dm::LanePass& x = g.passes[passed];
      const double turnBefore = s.stepIndex > 0 ? std::max(g.steps[static_cast<size_t>(s.stepIndex) - 1].atM, g.steps[static_cast<size_t>(s.stepIndex) - 1].leaveAtM) : 0;
      if (!x.say || !g.pieces[static_cast<size_t>(x.point) - 1].motorway || x.atM - turnBefore < 400) continue;
      ++sc.leaving;
      if (!told[static_cast<int>(passed)]) ++sc.leavingUnsaid, note(x.atM, "LANE LEAVES " + x.road + " without a word");
    }
    // A turn is passed: how long were its lanes up?
    if (lastStep >= 0 && s.stepIndex > lastStep)
      for (int k = lastStep; k < s.stepIndex; ++k) {
        const dm::Step& x = g.steps[static_cast<size_t>(k)];
        if (!x.lanes.arrows.empty()) {
          ++sc.lanePanels;
          // At most the time since the turn before it.
          const double prev = k > 0 ? std::max(g.steps[static_cast<size_t>(k) - 1].atM, g.steps[static_cast<size_t>(k) - 1].leaveAtM) : 0;
          const double room = x.atM - prev;
          const double up = lanesFrom.count(k) ? t - lanesFrom[k] : 0;
          sc.laneFor.push_back(up);
          if (up < 8 && room > 220) ++sc.laneShort, note(x.atM, "LANES up only " + std::to_string(up).substr(0, 4) + " s: " + x.text);
        }
        if (!seen[k] && x.type != dm::Maneuver::Arrive) ++sc.unseen, note(x.atM, "NEVER ON SCREEN: " + x.text);
      }
    if (s.stepIndex < lastStep) ++sc.wentBack, note(along, "STEP went back");
    // The distance counts down (a GPS wobble apart).
    if (s.stepIndex == lastStep && s.toStepM > lastTo + 12) ++sc.wentUp, note(along, "DISTANCE went up by " + std::to_string(static_cast<int>(s.toStepM - lastTo)) + " m");
    lastTo = s.toStepM;
    lastStep = s.stepIndex;
    // The arrival time.
    const double eta = t + s.remainingS;
    if (lastEta > 0 && std::fabs(eta - lastEta) > 45) ++sc.etaJumps, note(along, "ARRIVAL jumps by " + std::to_string(static_cast<int>(eta - lastEta)) + " s");
    lastEta = eta;
    // The speed limit sign: gone again within 3 s, back to what it was.
    if (s.speedLimitMph != sign) {
      ++sc.signs;
      if (sign >= 0 && t - signSince < 3 && s.speedLimitMph == signBefore) ++sc.signBlips, note(along, "SIGN " + std::to_string(signBefore) + " shows " + std::to_string(sign) + " for " + std::to_string(t - signSince).substr(0, 3) + " s");
      signBefore = sign;
      sign = s.speedLimitMph;
      signSince = t;
    }
    for (const std::string& text : s.say) {
      ++sc.prompts;
      said.push_back(t);
      const auto recent = std::count_if(said.begin(), said.end(), [&](double x) { return x > t - 30; });
      if (recent > 6) ++sc.busy, note(along, "TALKS a lot: " + std::to_string(recent) + " in 30 s, now " + text);
      // Lanes in the words are the lanes on the screen.
      if (const size_t k = text.find("se the "); k != std::string::npos && text.find(" lane") != std::string::npos) {
        ++sc.laneWords;
        const dm::LaneHint* lanes = p.kind == 'c' ? nullptr : up;
        dm::LaneHint any = lanes ? *lanes : dm::LaneHint{};
        any.best.clear();
        const auto in = [&](const std::string& advice) { return advice.size() > 1 && text.find(advice.substr(1)) != std::string::npos; };
        if (!lanes || !(in(dm::laneAdvice(*lanes)) || in(dm::laneAdvice(any)))) ++sc.laneWordsWrong, note(along, std::string("VOICE and screen differ (") + p.kind + "): " + text);
      }
      // A turn that is behind the car already.
      if (along > std::max(st.atM, st.leaveAtM) + 15 && text.rfind("Speed", 0) != 0 && text.find("camera") == std::string::npos) ++sc.stale, note(along, "TOO LATE: " + text);
    }
  }
  return sc;
}

}  // namespace

int main(int argc, char** argv) {
  if (argc < 5) return std::fprintf(stderr, "usage: screen_eval CORE WAYS JOURNEYS.tsv ROADSIDE.tsv,... [--log OUT]\n"), 2;
  const auto core = dm::RoutingCore::open(argv[1]);
  const auto ways = dm::WayTagsFile::open(argv[2]);
  const dm::Roadside roadside = dm::Roadside::read(argv[4]);
  const World w{*core, *ways, roadside};
  std::ifstream in(argv[3]);
  std::vector<std::vector<std::string>> jobs;
  for (std::string line; std::getline(in, line);) {
    std::vector<std::string> f;
    std::stringstream ss(line);
    for (std::string x; std::getline(ss, x, '\t');) f.push_back(x);
    if (f.size() >= 6) jobs.push_back(f);
  }
  Score all;
  for (size_t k = 0; k < jobs.size(); ++k) {
    const auto& f = jobs[k];
    all.add(drive(w, f[0], {std::stod(f[2]), std::stod(f[3])}, {std::stod(f[4]), std::stod(f[5])}, static_cast<unsigned>(k + 1)));
  }
  if (argc > 6 && std::string(argv[5]) == "--log") {
    std::ofstream out(argv[6]);
    for (const auto& x : all.log) out << x << "\n";
  }
  int failed = 0;
  auto mark = [&](bool ok, const char* text, double value, double most) {
    failed += !ok;
    std::printf("  %s %s: %.2f (mark %.2f)\n", ok ? "ok    " : "MISSED", text, value, most);
  };
  std::printf("%d drives, %.0f miles, %.0f hours on the road, %d prompts, %d changes of the panel\n", all.drives, all.miles, all.seconds / 3600, all.prompts, all.panels);
  const double miles100 = std::max(0.01, all.miles / 100);
  const auto least = [&](const char* text, int n, double most) { mark(n / miles100 <= most, text, n / miles100, most); };
  mark(all.arrived >= 0.995 * all.drives, "arrived, % of drives", 100.0 * all.arrived / std::max(1, all.drives), 99.5);
  least("needless new routes in 100 miles", all.reroutes, 0.02);
  least("panel up under 2.5 s, in 100 miles", all.flickers, 0.5);
  mark(all.unseen <= all.steps / 500, "turns never on the screen, % of turns", 100.0 * all.unseen / std::max(1, all.steps), 0.2);
  mark(all.laneShort <= all.lanePanels / 50, "lanes up under 8 s though there was room, %", 100.0 * all.laneShort / std::max(1, all.lanePanels), 2);
  std::printf("         lanes for a turn are up %.0f s before it (half), %.0f s (all but 5%%)\n", pct(all.laneFor, 0.5), pct(all.laneFor, 0.05));
  mark(all.laneWordsWrong <= all.laneWords / 200, "lanes said that are not the ones shown, %", 100.0 * all.laneWordsWrong / std::max(1, all.laneWords), 0.5);
  mark(all.leavingUnsaid <= all.leaving / 50, "motorway lanes that leave, and nobody told, %", 100.0 * all.leavingUnsaid / std::max(1, all.leaving), 2);
  std::printf("         (%d of them)\n", all.leaving);
  mark(all.fastWrong <= all.fastPanels / 50, "motorway lanes on the screen that are not the lanes on the road, % of the time", 100.0 * all.fastWrong / std::max(1, all.fastPanels), 2);
  least("distance to the turn goes up, in 100 miles", all.wentUp, 0.2);
  least("turn on the screen goes back, in 100 miles", all.wentBack, 0.02);
  least("arrival time jumps by 45 s, in 100 miles", all.etaJumps, 0.1);
  least("speed limit sign blinks, in 100 miles", all.signBlips, 1.0);
  least("over 6 prompts in 30 s, in 100 miles", all.busy, 0.2);
  least("a turn said when it is past, in 100 miles", all.stale, 0.05);
  std::printf("%s\n", failed ? "FAIL" : "PASS");
  return failed ? 1 : 0;
}
