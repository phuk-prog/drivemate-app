// journey_eval CORE WAYS SEARCH JOURNEYS.tsv [--roadside F,F] [--only NAME] [--take N] [--max-km K] [--log OUT.txt]
//
// Whole journeys, from typing the first letters to "you have arrived", with
// things going wrong on the way. The driver is a separate, simulated person in
// a real car on the real UK roads: they follow what DriveMate says, make
// mistakes, and follow the new route when one comes. Only the phone's GPS
// fixes reach the app; everything is scored against where the car truly is.
//
// Each journey is driven once per fault (kFaults). What is scored:
//  - search: the place is found as it is typed, before the last letter;
//  - arrival: said, and only when the car is there;
//  - turns: each spoken before the car reaches it, on whichever route is current;
//  - wrong words: "turn left" with the junction already behind or far away;
//  - new routes: soon after a real mistake, never while the car is on its route;
//  - position: the arrow's distance from the car, with GPS and without;
//  - arrival time: what was shown against what it took, with the traffic told.

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <map>
#include <random>
#include <sstream>
#include <string>
#include <vector>

#include "dm/gps_filter.hpp"
#include "dm/navigator.hpp"
#include "dm/roadside.hpp"
#include "dm/search/search_index.hpp"
#include "dm/trip_time.hpp"

namespace {

enum class Fault {
  Clean,         // phone-like GPS, no mistakes
  WrongTurn,     // takes another road at a junction
  WrongTurns3,   // three times on one journey
  Outage30,      // no GPS for 30 s
  Outage60,      // no GPS for 60 s
  OutageQueue,   // no GPS for 90 s, and the car slows, stops and goes on in it
  OutageTurn,    // no GPS for 25 s across a turn
  OutageWrong,   // the wrong road while there is no GPS
  City,          // tall buildings: 25 m off to one side for a minute, the phone says 8 m
  Noisy,         // a poor receiver: 12 m wandering error all the way
  Jumps,         // single fixes 60 to 500 m away
  Spoof,         // eight fixes in a row 400 m away, all agreeing (jamming, reflections)
  Frozen,        // the receiver repeats one place for 15 s
  NoSpeed,       // fixes with no speed or direction
  Muddled,       // fixes late, twice, and out of order; some with no sense in them
  Asleep,        // the phone stops the app for 20 s
  ColdStart,     // the first fixes are 100 m out
  Jam,           // five minutes of stop and start
  Services,      // turns off the road, parks for three minutes, carries on
  Closure,       // told of a closed road ahead, and goes round it
  Everything,    // several at once
  Count
};
const char* kFaults[] = {"clean",  "wrong-turn", "wrong-turns-3", "outage-30s", "outage-60s", "outage-queue", "outage-turn",
                         "outage-wrong", "city", "noisy", "jumps", "spoof", "frozen", "no-speed", "muddled", "asleep",
                         "cold-start", "jam", "services", "closure", "everything"};

double pct(std::vector<double> v, double q) {
  if (v.empty()) return 0;
  std::sort(v.begin(), v.end());
  return v[std::min(v.size() - 1, static_cast<size_t>(q * static_cast<double>(v.size() - 1) + 0.5))];
}

// A road the car is driving: the points, and how fast people drive each piece.
struct Path {
  std::vector<dm::LatLon> pts;
  std::vector<double> at;
  std::vector<double> speed;  // every kCell metres, m/s; slow enough before each stop to brake for it
  static constexpr double kCell = 5;
  double mps(double m) const {
    return speed.empty() ? 10 : speed[std::min(speed.size() - 1, static_cast<size_t>(std::max(0.0, m) / kCell))];
  }
  double length() const { return at.empty() ? 0 : at.back(); }
  size_t piece(double m) const {
    const auto it = std::upper_bound(at.begin(), at.end(), m);
    return static_cast<size_t>(std::clamp<std::ptrdiff_t>(it - at.begin() - 1, 0, static_cast<std::ptrdiff_t>(at.size()) - 2));
  }
  dm::LatLon point(double m) const {
    const size_t i = piece(m);
    const double len = at[i + 1] - at[i], f = len > 0 ? std::clamp((m - at[i]) / len, 0.0, 1.0) : 0;
    return {pts[i].lat + (pts[i + 1].lat - pts[i].lat) * f, pts[i].lon + (pts[i + 1].lon - pts[i].lon) * f};
  }
  double bearing(double m) const {
    size_t i = piece(m);
    while (i + 2 < pts.size() && at[i + 1] - at[i] < 0.3) ++i;
    return dm::bearingDeg(pts[i], pts[i + 1]);
  }
};

Path pathOf(const dm::Route& r, const dm::WayTagsFile& ways, dm::LatLon to, const dm::Roadside* side) {
  Path p;
  p.pts = r.points;
  const dm::Guidance g = dm::buildGuidance(r, ways, to, nullptr, side);
  const auto t = dm::driveTiming(r, g);
  p.at.assign(p.pts.size(), 0);
  for (size_t i = 1; i < p.pts.size(); ++i) {
    p.at[i] = p.at[i - 1] + dm::distanceM(p.pts[i - 1], p.pts[i]);
  }
  // The time people take over each few metres, waits at lights and turns included.
  auto timeAt = [&](double m) {
    const size_t i = p.piece(m);
    const double l = p.at[i + 1] - p.at[i], f = l > 0 ? std::clamp((m - p.at[i]) / l, 0.0, 1.0) : 1;
    return t[i] + f * (t[i + 1] - t[i]);
  };
  for (double m = 0; m < p.length(); m += Path::kCell)
    p.speed.push_back(std::clamp(Path::kCell / std::max(1e-6, timeAt(std::min(m + Path::kCell, p.length())) - timeAt(m)), 0.2, 33.0));
  for (size_t i = p.speed.size(); i-- > 1;)
    p.speed[i - 1] = std::min(p.speed[i - 1], std::sqrt(p.speed[i] * p.speed[i] + 2 * 3.0 * Path::kCell));
  return p;
}

// The nearest place on a path going the car's way, between two distances along it.
bool placeOn(const Path& p, dm::LatLon c, double bearing, double* along, double* off, double fromM = 0, double toM = 1e12) {
  double best = 1e18;
  for (size_t i = 0; i + 1 < p.pts.size(); ++i) {
    if (p.at[i + 1] < fromM || p.at[i] > toM || p.at[i + 1] - p.at[i] < 0.05) continue;
    const auto q = dm::projectOntoSegment(c, p.pts[i], p.pts[i + 1]);
    if (q.distanceM >= best) continue;
    if (!std::isnan(bearing) && dm::bearingDiffDeg(bearing, dm::bearingDeg(p.pts[i], p.pts[i + 1])) > 60) continue;
    best = q.distanceM;
    *along = p.at[i] + q.fraction * (p.at[i + 1] - p.at[i]);
  }
  *off = best;
  return best < 1e18;
}

struct Score {
  int drives = 0, arrived = 0, earlyArrival = 0, falseRoutes = 0, mistakes = 0, found = 0, turns = 0, spoken = 0, wrongWords = 0,
      crowded = 0, prompts = 0, reroutes = 0, stuck = 0, noStart = 0;
  std::vector<double> lag, posOn, posOff, eta, lead;
};

struct World {
  const dm::RoutingCore& core;
  const dm::WayTagsFile& ways;
  const dm::Roadside& side;
  std::ofstream* log;
};

// Another road out of a junction on the route: drives down it, then on towards somewhere else.
bool detour(const World& w, const dm::Route& r, const std::vector<double>& at, double afterM, double beforeM, std::mt19937& rng, Path* out,
            double* leaveM) {
  std::vector<int> junctions;
  for (const auto& [i, exits] : r.exits)
    if (!exits.empty() && at[static_cast<size_t>(i)] > afterM && at[static_cast<size_t>(i)] < beforeM) junctions.push_back(i);
  std::sort(junctions.begin(), junctions.end());
  std::shuffle(junctions.begin(), junctions.end(), rng);
  int tries = 0;
  for (int i : junctions) {
    if (++tries > 40) return false;
    const auto k = static_cast<size_t>(i);
    const dm::LatLon j = r.points[k];
    for (const auto& x : r.exits.at(i)) {
      const double on = dm::bearingDeg(j, r.points[std::min(k + 1, r.points.size() - 1)]);
      if (dm::bearingDiffDeg(x.bearingDeg, on) < 30) continue;
      for (double far : {3000.0, 1500.0, 6000.0}) {
        dm::RouteOptions o;
        o.headingDeg = x.bearingDeg;
        try {
          const dm::LatLon s = dm::destination(j, x.bearingDeg, 25);
          const dm::Route b = w.core.routes(s, dm::destination(j, x.bearingDeg, far), o).front();
          if (b.metres < 600 || b.ways.empty() || b.ways.front() != x.way) continue;
          if (dm::distanceM(b.points.front(), j) > 45) continue;
          if (dm::bearingDiffDeg(dm::bearingDeg(b.points[0], b.points[1]), x.bearingDeg) > 40) continue;
          *out = pathOf(b, w.ways, b.points.back(), &w.side);
          // From the junction itself.
          const double gap = dm::distanceM(j, out->pts.front());
          if (gap > 0.5) {
            out->pts.insert(out->pts.begin(), j);
            for (double& a : out->at) a += gap;
            out->at.insert(out->at.begin(), 0);
            out->speed.insert(out->speed.begin(), static_cast<size_t>(gap / Path::kCell), 6.0);
          }
          *leaveM = at[k];
          return true;
        } catch (const std::exception&) {
        }
      }
    }
  }
  return false;
}

void drive(const World& w, const std::string& id, dm::LatLon from, dm::LatLon to, Fault fault, Score& sc) {
  std::mt19937 rng(static_cast<unsigned>(std::hash<std::string>{}(id) * 31 + static_cast<unsigned>(fault)));
  std::normal_distribution<double> n01(0, 1);
  std::uniform_real_distribution<double> u01(0, 1);
  auto has = [&](Fault f) { return fault == f; };
  const bool all = has(Fault::Everything);

  dm::Navigator nav(w.core, w.ways);
  nav.setRoadside(&w.side);
  std::string err;
  if (!nav.start(from, to, std::nan(""), &err)) {
    ++sc.noStart;
    return;
  }
  dm::Route route = nav.route();
  Path path = pathOf(route, w.ways, to, &w.side);
  if (path.length() < 1500) return;  // too short for anything to go wrong on
  ++sc.drives;
  auto say = [&](const std::string& s) {
    if (w.log) *w.log << kFaults[static_cast<int>(fault)] << " " << id << " " << s << "\n";
  };

  // When and where things go wrong.
  const double len = path.length();
  std::vector<double> mistakesAt;
  if (has(Fault::WrongTurn) || has(Fault::OutageWrong)) mistakesAt = {len * (0.2 + 0.4 * u01(rng))};
  if (has(Fault::WrongTurns3) || all) mistakesAt = {len * 0.15, len * 0.35, len * 0.55};
  double outFromM = 1e12, outS = 0;
  if (has(Fault::Outage30)) outFromM = len * 0.4, outS = 30;
  if (has(Fault::Outage60)) outFromM = len * 0.4, outS = 60;
  if (has(Fault::OutageQueue)) outFromM = len * 0.4, outS = 90;
  if (all) outFromM = len * 0.75, outS = 40;
  if (has(Fault::OutageTurn)) {
    const auto& st = nav.guidance().steps;
    std::vector<double> turns;
    for (const auto& s : st)
      if (std::fabs(s.turnDeg) > 45 && s.type != dm::Maneuver::Arrive && s.atM > 500 && s.atM < len - 300) turns.push_back(s.atM);
    if (turns.empty()) {
      --sc.drives;
      return;
    }
    const double t = turns[static_cast<size_t>(u01(rng) * static_cast<double>(turns.size() - 1))];
    outFromM = t - path.mps(t) * 12;
    outS = 25;
  }

  double leaveM = 1e12;
  Path other, was;
  double wasFrom = 0;
  bool strayed = false;
  size_t mistake = 0;
  auto planMistake = [&](double alongNow) {
    leaveM = 1e12;
    while (mistake < mistakesAt.size()) {
      const double left = path.length() - alongNow;
      const double a = alongNow + std::max(200.0, mistake == 0 ? mistakesAt[0] - alongNow : left * 0.2);
      ++mistake;
      if (left < 1200) continue;
      if (detour(w, route, path.at, a, std::min(path.length() - 500, a + 8000), rng, &other, &leaveM)) return;
    }
  };
  planMistake(0);
  if (has(Fault::OutageWrong)) {
    if (leaveM > 1e11) {
      --sc.drives;
      return;
    }
    outFromM = std::max(50.0, leaveM - 150);
    outS = 35;
  }
  const double specialM = len * 0.45;
  // The queue is 300 s of stop and start: about 500 m. The app is told, as live traffic would.
  double etaJam = -1, etaJamAt = 0;
  if (has(Fault::Jam)) {
    double usual = 0;
    for (double m = specialM; m < specialM + 500 && m < len; m += Path::kCell) usual += Path::kCell / path.mps(m);
    dm::RouteDelays d;
    d.queues = {{specialM, std::min(len, specialM + 500), 2, std::max(0.0, 300 - usual)}};
    nav.setDelays(d);
  }
  double jamLeft = has(Fault::Jam) || all ? 300 : 0;
  double parkLeft = has(Fault::Services) ? 180 : 0;
  bool closureDue = has(Fault::Closure);
  double closureAtM = len * 0.3;
  std::shared_ptr<const dm::LiveRoads> live;

  // The car.
  double along = 0, v = 0;
  bool onRoute = true;       // the path driven is the app's route now, so distances along it agree
  double routeSince = 0;     // when that began
  double leftAt = -1;        // when the car truly left the route, until there is a new one
  double adoptAt = -1;       // the driver has seen the new route
  Path next;                 // that route, and which of the app's routes it was made from
  int nextOf = -1, version = 0;
  // The phone.
  dm::GpsFilter filter;
  double ex = 0, ey = 0, lastFixT = -1, outUntil = -1, burstUntil = -1, sleepUntil = -1, frozenUntil = -1, cityUntil = -1;
  bool burstDone = false, sleepDone = false, frozenDone = false, cityDone = false, outDone = false;
  dm::GpsFix frozen;
  std::vector<dm::GpsFix> late;
  std::vector<int> stepSaid(nav.guidance().steps.size(), 0);
  size_t scored = 1;
  double lastSay = -1e9, etaShown = -1, etaAt = 0;
  bool arrived = false;
  std::string lastMatch;
  double endT = -1;
  double t = 0;
  const double limitS = path.length() / 4 + 3600;

  for (; t < limitS; t += 1) {
    // ---- the car moves
    double target = path.mps(along + v / 2);
    const bool special = onRoute && along > specialM;
    const bool inOutage = outUntil > t;
    if (jamLeft > 0 && special) {
      jamLeft -= 1;
      target = std::fmod(jamLeft, 40) < 22 ? 0 : 3.5;
    }
    if (has(Fault::OutageQueue) && inOutage) {
      const double left = outUntil - t;
      target = left > 65 ? 5 : left > 40 ? 0 : target;
    }
    double side = 0;
    if (parkLeft > 0 && special) {
      parkLeft -= 1;
      // Off the road to the left and back: 45 m away.
      side = 45 * std::clamp(std::min(180 - parkLeft, parkLeft) / 12, 0.0, 1.0);
      target = parkLeft > 168 || parkLeft < 12 ? 5 : 0;
    }
    if (onRoute && path.length() - along < 60) target = std::min(target, std::max(1.0, (path.length() - along) / 5));
    v += std::clamp(target - v, -4.0, 2.5);
    v = std::max(0.0, v);
    const double before = along;
    along += v;
    if (along >= leaveM && onRoute) {
      // The mistake.
      say("t=" + std::to_string(int(t)) + " MISTAKE at " + std::to_string(int(leaveM)) + " m");
      along -= leaveM;
      was = path;
      wasFrom = leaveM;
      path = other;
      onRoute = false;
      leftAt = -1;
      strayed = true;
      leaveM = 1e12;
    }
    along = std::min(along, path.length());
    dm::LatLon car = path.point(along);
    const double heading = path.bearing(along);
    if (strayed) {
      // It counts from when the car is truly off the route: another way out can run back onto it.
      double a, off;
      const bool there = placeOn(was, car, heading, &a, &off, wasFrom - 50, wasFrom + 4000) && off < 20;
      if (!there && leftAt < 0 && v > 1) leftAt = t;
      if (there && leftAt >= 0 && t - leftAt < 5) leftAt = -1;
      if (leftAt >= 0 && t - leftAt == 5) ++sc.mistakes;
      if (leftAt >= 0 && t - leftAt >= 6 && t - leftAt < 60 && outUntil < t) say("t=" + std::to_string(int(t)) + " SLOW, truly " + std::to_string(int(off)) + " m off " + lastMatch);
    }
    if (side > 0) car = dm::destination(car, heading - 90, side);
    if (onRoute && along >= path.length() - 1) {
      v = 0;
      if (endT < 0) endT = t;
      if (t > endT + 25) break;
    }
    if (!onRoute && along >= path.length() - 1) v = 0;  // nowhere left to go: waits for a route

    // ---- the phone's receiver
    if (!outDone && onRoute && along >= outFromM) outUntil = t + outS, outDone = true;
    const double sigma = has(Fault::Noisy) ? 12 : 4, rho = 0.92;
    ex = rho * ex + std::sqrt(1 - rho * rho) * n01(rng) * sigma;
    ey = rho * ey + std::sqrt(1 - rho * rho) * n01(rng) * sigma;
    dm::GpsFix f;
    f.t = t;
    f.pos = dm::destination(dm::destination(car, 90, ex), 0, ey);
    f.accuracyM = 1.5 * sigma;
    f.speedMps = std::max(0.0, v + n01(rng) * 0.3);
    f.bearingDeg = v > 0.5 ? std::fmod(heading + n01(rng) * 3 + 360, 360) : dm::kNoValue;
    bool got = outUntil <= t;
    if ((has(Fault::City) || all) && !cityDone && along > len * 0.25) cityUntil = t + 60, cityDone = true;
    if (cityUntil > t) {
      const double k = std::min({1.0, (t - cityUntil + 61) / 8, (cityUntil - t) / 8});
      f.pos = dm::destination(f.pos, heading + 90, 25 * k);
      f.accuracyM = 8;
    }
    if ((has(Fault::Jumps) || all) && u01(rng) < 0.02) f.pos = dm::destination(f.pos, 360 * u01(rng), 60 + 440 * u01(rng));
    if (has(Fault::Spoof) && !burstDone && along > len * 0.35) burstUntil = t + 8, burstDone = true;
    if (burstUntil > t) f.pos = dm::destination(f.pos, heading + 90, 400);
    if (has(Fault::Frozen) && !frozenDone && along > len * 0.35 && v > 6) frozen = f, frozenUntil = t + 15, frozenDone = true;
    if (frozenUntil > t) f = frozen, f.t = t;
    if (has(Fault::NoSpeed)) f.speedMps = f.bearingDeg = dm::kNoValue;
    if (has(Fault::ColdStart) && t < 10) {
      f.pos = dm::destination(f.pos, 200, 100 * (1 - t / 10));
      f.accuracyM = 100 * (1 - t / 10) + 6;
      f.speedMps = f.bearingDeg = dm::kNoValue;
    }
    if (has(Fault::Asleep) && !sleepDone && along > len * 0.4) sleepUntil = t + 20, sleepDone = true;

    std::vector<dm::GpsFix> give;
    if (got) give.push_back(f);
    if (has(Fault::Muddled)) {
      const double x = u01(rng);
      if (x < 0.10 && got) {  // held back three seconds
        late.push_back(f);
        give.clear();
      } else if (x < 0.15) {
        give.push_back(f);
      } else if (x < 0.17) {
        dm::GpsFix bad = f;
        bad.pos = x < 0.16 ? dm::LatLon{0, 0} : dm::LatLon{std::nan(""), std::nan("")};
        give.push_back(bad);
      }
      while (!late.empty() && t - late.front().t >= 3) {
        give.push_back(late.front());
        late.erase(late.begin());
      }
    }
    if (sleepUntil > t) continue;

    // ---- the app, as GpsSource and DriveController run it
    std::vector<dm::GpsEstimate> ests;
    for (const auto& g : give) {
      ests.push_back(filter.update(g));
      lastFixT = g.t;
    }
    if (give.empty() && lastFixT >= 0 && t - lastFixT > 1.2) ests.push_back(filter.predict(t));
    if (closureDue && onRoute && along > closureAtM) {
      // The news: the road is shut from 1.5 miles or a fifth of the way on, for 300 m.
      closureDue = false;
      const double a = along + std::clamp((path.length() - along) * 0.3, 600.0, 2500.0);
      dm::LiveLine l;
      l.closed = true;
      for (size_t i = 0; i < path.pts.size(); ++i)
        if (path.at[i] >= a && path.at[i] <= a + 300) l.points.push_back(path.pts[i]);
      if (l.points.size() > 1) {
        live = w.core.liveRoads({l});
        nav.setLive(live);
        const auto& e = filter.last();
        if (nav.replan(e.pos, e.speedMps >= 3 ? e.headingDeg : std::nan(""))) {
          adoptAt = t;
          onRoute = false;
          ++version;
          if (nav.route().closed) say("closure: no way round");
        }
      }
    }
    for (const auto& e : ests) {
      const std::string was_ = w.log && nav.active() ? lastMatch : "";
      const dm::NavState s = nav.update(e);
      if (w.log) {
        char b[200];
        std::snprintf(b, sizeof b, "[off %.0f m, heading %.0f, acc %.0f, v %.0f, est err %.0f, along %.0f]", s.match.offsetM, s.match.headingDiffDeg,
                      e.accuracyM, e.speedMps, dm::distanceM(e.pos, car), s.match.alongM);
        lastMatch = b;
      }
      if (s.rerouted) {
        ++sc.reroutes;
        ++version;
        // Truly on the route it had? Then the new one was not needed.
        const bool good = onRoute && leftAt < 0 && side < 15 && t - routeSince > 5;
        if (good) {
          ++sc.falseRoutes;
          say("t=" + std::to_string(int(t)) + " FALSE new route, car on its route at " + std::to_string(int(along)) + " m " + was_);
        } else if (leftAt >= 0) {
          if (t - leftAt < 5) ++sc.mistakes;
          ++sc.found;
          sc.lag.push_back(t - std::max(leftAt, outUntil > 0 && outUntil <= t && outUntil > leftAt ? outUntil : leftAt));
          say("t=" + std::to_string(int(t)) + " new route after " + std::to_string(int(t - leftAt)) + " s");
          leftAt = -1;
        }
        onRoute = false;
        strayed = false;
        adoptAt = t + 2;  // the driver looks
      }
      if (s.arrived && !arrived) {
        arrived = true;
        const double gap = std::min(dm::distanceM(car, to), dm::distanceM(car, nav.route().points.back()));
        // Or right beside it, but with the way in still to drive round to.
        if (gap > 80 || (onRoute && path.length() - along > 150 && v > 1)) {
          ++sc.earlyArrival;
          say("t=" + std::to_string(int(t)) + " ARRIVED " + std::to_string(int(gap)) + " m away");
        }
      }
      // Where the arrow is. Not in the seconds after a mistake: the app cannot know yet.
      if (e.valid && !arrived && leftAt < 0 && side == 0 && t > 12) {
        const double off = dm::distanceM(s.match.snapped, car);
        (outUntil > t ? sc.posOff : sc.posOn).push_back(off);
      }
      const bool known = onRoute && leftAt < 0;
      for (const auto& text : s.say) {
        ++sc.prompts;
        if (t - lastSay < 1.5) {
          ++sc.crowded;
          say("t=" + std::to_string(int(t)) + " CROWDED: " + text);
        }
        lastSay = t;
        if (w.log) say("t=" + std::to_string(int(t)) + " at " + std::to_string(int(along)) + ": " + text);
        const bool other_ = text.find("camera") != std::string::npos || text.rfind("Speed limit", 0) == 0 || text.rfind("In ", 0) == 0 ||
                            text.rfind("Head ", 0) == 0;
        const bool guess = text.rfind("No GPS", 0) == 0;
        if (other_ || s.stepIndex < 1 || s.arrived) continue;
        int more = 0;
        for (size_t p = text.find(", then "); p != std::string::npos; p = text.find(", then ", p + 1)) ++more;
        for (int c = 0; c <= more; ++c)
          if (static_cast<size_t>(s.stepIndex + c) < stepSaid.size() && !stepSaid[static_cast<size_t>(s.stepIndex + c)])
            stepSaid[static_cast<size_t>(s.stepIndex + c)] = 1;
        if (known && !guess) {
          const dm::Step& st = nav.guidance().steps[static_cast<size_t>(s.stepIndex)];
          const double ahead = st.atM - along;
          const double past = along - std::max(st.atM, st.leaveAtM);
          if (past > 15 || ahead > std::max(150.0, v * 20)) {
            ++sc.wrongWords;
            say("t=" + std::to_string(int(t)) + " WRONG WORDS, " + std::to_string(int(ahead)) + " m ahead: " + text);
          }
        }
      }
      if (etaShown < 0 && t >= 30 && e.valid) etaShown = s.remainingS + std::max(0.0, s.liveDelayS), etaAt = t;
      if (has(Fault::Jam) && etaJam < 0 && jamLeft <= 150) etaJam = s.remainingS + std::max(0.0, s.liveDelayS), etaJamAt = t;
      // The driver takes up the new route once on it.
      if (adoptAt >= 0 && t >= adoptAt && !nav.route().points.empty()) {
        if (nextOf != version) next = pathOf(nav.route(), w.ways, to, &w.side), nextOf = version;
        double a, off;
        // Near its start, or stopped with nowhere to go: turns round.
        if ((placeOn(next, car, heading, &a, &off, 0, 600) && off < 12) ||
            (v < 0.5 && !onRoute && placeOn(next, car, std::nan(""), &a, &off, 0, 200) && off < 40)) {
          path = next;
          route = nav.route();
          along = a;
          onRoute = true;
          routeSince = t;
          leftAt = -1;
          adoptAt = -1;
          stepSaid.assign(nav.guidance().steps.size(), 0);
          // What was said while the driver was looking counts.
          scored = 1;
          while (scored < stepSaid.size() && nav.guidance().steps[scored].atM < along + v * 8 + 20) ++scored;
          planMistake(along);
        }
      }
    }
    // Each turn as the car passes it.
    if (onRoute && leftAt < 0 && adoptAt < 0) {
      const auto& st = nav.guidance().steps;
      while (scored + 1 < st.size() && st[scored].atM <= along) {
        const auto& x = st[scored];
        const bool real = x.type != dm::Maneuver::Continue && std::fabs(x.atM - before) < 60;
        // Not one that the car was dropped onto.
        if (real) {
          ++sc.turns;
          // The same words again a moment later (a junction in two parts) need no second telling.
          if (stepSaid[scored] || (scored > 1 && stepSaid[scored - 1] && st[scored - 1].text == x.text && x.atM - st[scored - 1].atM < 100)) ++sc.spoken;
          else say("t=" + std::to_string(int(t)) + " SILENT TURN at " + std::to_string(int(x.atM)) + ": " + x.text);
        }
        ++scored;
      }
    }
  }
  sc.arrived += arrived;
  if (!arrived) {
    ++sc.stuck;
    say("NEVER ARRIVED, on its route " + std::to_string(onRoute) + ", " + std::to_string(int(path.length() - along)) + " m left");
  }
  if (etaJam > 0 && endT > etaJamAt + 60) sc.eta.push_back(100 * std::fabs(etaJam - (endT - etaJamAt)) / (endT - etaJamAt));
  if (arrived && endT > 0 && etaShown > 0 && (has(Fault::Clean) || has(Fault::Outage60) || has(Fault::Jam)))
    sc.eta.push_back(100 * std::fabs(etaShown - (endT - etaAt)) / (endT - etaAt));
}

}  // namespace

int main(int argc, char** argv) {
  if (argc < 5) {
    std::fprintf(stderr, "usage: see the top of journey_eval.cpp\n");
    return 2;
  }
  auto core = dm::RoutingCore::open(argv[1]);
  auto ways = dm::WayTagsFile::open(argv[2]);
  auto find = std::strcmp(argv[3], "-") ? dm::search::SearchIndex::open(argv[3]) : nullptr;
  dm::Roadside side;
  std::string only;
  size_t take = 1000000;
  double maxKm = 1e9;
  std::ofstream log;
  for (int i = 5; i + 1 < argc; ++i) {
    const std::string a = argv[i];
    if (a == "--roadside") side = dm::Roadside::read(argv[i + 1]);
    if (a == "--only") only = argv[i + 1];
    if (a == "--take") take = static_cast<size_t>(std::stoul(argv[i + 1]));
    if (a == "--max-km") maxKm = std::stod(argv[i + 1]);  // as the crow flies
    if (a == "--log") log.open(argv[i + 1]);
  }
  const World w{*core, *ways, side, log.is_open() ? &log : nullptr};

  struct Trip {
    std::string id;
    dm::LatLon from, to;
  };
  std::vector<Trip> trips;
  std::ifstream in(argv[4]);
  std::string line;
  int searches = 0, foundPlace = 0, typedRight = 0, letters = 0, needed = 0;
  while (std::getline(in, line) && trips.size() < take) {
    std::stringstream ss(line);
    std::string f[6];
    for (auto& x : f) std::getline(ss, x, '\t');
    if (f[5].empty() || line[0] == '#') continue;
    Trip t{f[0], {std::stod(f[2]), std::stod(f[3])}, {std::stod(f[4]), std::stod(f[5])}};
    if (dm::distanceM(t.from, t.to) > maxKm * 1000) continue;
    if (find) {
      // The driver types the town the journey ends in, and taps it as soon as it shows in the first five.
      const std::string name = find->nearestPlace(t.to);
      if (!name.empty()) {
        ++searches;
        letters += static_cast<int>(name.size());
        bool got = false;
        dm::LatLon at;
        auto look = [&](const std::string& q) {
          for (const auto& r : find->search(q, t.from, 5))
            if (dm::distanceM(r.pos, t.to) < 12000) {
              at = r.pos;
              return true;
            }
          return false;
        };
        for (size_t n = 2; n <= name.size() && !got; ++n)
          if (look(name.substr(0, n))) {
            got = true;
            needed += static_cast<int>(n);
          }
        foundPlace += got;
        if (got) t.to = at;
        // Two letters the wrong way round.
        if (name.size() >= 6) {
          std::string typo = name;
          std::swap(typo[2], typo[3]);
          typedRight += typo == name || look(typo);
        } else {
          ++typedRight;
        }
        if (!got && w.log) log << "search " << t.id << " NOT FOUND " << name << "\n";
      }
    }
    trips.push_back(t);
  }
  if (find)
    std::printf("search: %d of %d destinations found by typing the town (%.0f%% of its letters needed); with two letters swapped %d\n",
                foundPlace, searches, 100.0 * needed / std::max(1, letters), typedRight);

  std::printf("%-14s %6s %7s %6s %6s %9s %8s %8s %6s %7s %7s %7s %7s %6s\n", "fault", "drives", "arrived", "early", "false", "found",
              "lag p95", "turns ok", "wrong", "crowded", "pos p50", "pos p95", "dark p95", "eta");
  Score sum;
  for (int f = 0; f < static_cast<int>(Fault::Count); ++f) {
    if (!only.empty() && ("," + only + ",").find(std::string(",") + kFaults[f] + ",") == std::string::npos) continue;
    Score s;
    for (const auto& t : trips) drive(w, t.id, t.from, t.to, static_cast<Fault>(f), s);
    std::printf("%-14s %6d %7d %6d %6d %4d/%-4d %7.0fs %7.2f%% %6d %7d %6.1fm %6.1fm %6.0fm %5.1f%%\n", kFaults[f], s.drives, s.arrived,
                s.earlyArrival, s.falseRoutes, s.found, s.mistakes, pct(s.lag, 0.95), 100.0 * s.spoken / std::max(1, s.turns), s.wrongWords,
                s.crowded, pct(s.posOn, 0.5), pct(s.posOn, 0.95), pct(s.posOff, 0.95), pct(s.eta, 0.95));
    std::fflush(stdout);
    sum.drives += s.drives;
    sum.arrived += s.arrived;
    sum.earlyArrival += s.earlyArrival;
    sum.falseRoutes += s.falseRoutes;
    sum.found += s.found;
    sum.mistakes += s.mistakes;
    sum.turns += s.turns;
    sum.spoken += s.spoken;
    sum.wrongWords += s.wrongWords;
    sum.crowded += s.crowded;
    sum.prompts += s.prompts;
    sum.lag.insert(sum.lag.end(), s.lag.begin(), s.lag.end());
  }
  std::printf("all: %d drives, %d arrived, %d said it too early, %d new routes for nothing, %d of %d mistakes noticed (p50 %.0f s, "
              "p95 %.0f s), %d of %d turns spoken in time, %d wrong words and %d crowded in %d prompts\n",
              sum.drives, sum.arrived, sum.earlyArrival, sum.falseRoutes, sum.found, sum.mistakes, pct(sum.lag, 0.5), pct(sum.lag, 0.95),
              sum.spoken, sum.turns, sum.wrongWords, sum.crowded, sum.prompts);
  if (!only.empty()) return 0;
  // Machine-readable, for tools/ci/check_metrics.py.
  std::printf("METRIC journey.drives %d\n", sum.drives);
  std::printf("METRIC journey.arrived_pct %.2f\n", 100.0 * sum.arrived / std::max(1, sum.drives));
  std::printf("METRIC journey.said_arrived_too_early %d\n", sum.earlyArrival);
  std::printf("METRIC journey.needless_new_routes %d\n", sum.falseRoutes);
  std::printf("METRIC journey.mistakes_noticed_pct %.2f\n", 100.0 * sum.found / std::max(1, sum.mistakes));
  std::printf("METRIC journey.new_route_p95_s %.1f\n", pct(sum.lag, 0.95));
  std::printf("METRIC journey.turns_spoken_pct %.2f\n", 100.0 * sum.spoken / std::max(1, sum.turns));
  std::printf("METRIC journey.wrong_words %d\n", sum.wrongWords);
  std::printf("METRIC journey.typing_slips_found_pct %.1f\n", 100.0 * typedRight / std::max(1, searches));
  int failed = 0;
  auto require = [&](bool ok, const char* what) {
    if (!ok) ++failed, std::printf("TARGET MISSED: %s\n", what);
  };
  require(!find || (foundPlace == searches && typedRight >= 0.85 * searches), "every place found; 85% with two letters swapped");
  require(sum.arrived == sum.drives, "every drive arrives");
  require(sum.earlyArrival <= sum.drives / 1000, "'arrived' only when the car is there (1 in 1,000)");
  require(sum.falseRoutes <= sum.drives / 100, "new routes for nothing on at most 1 faulty drive in 100");
  require(sum.found >= 0.99 * sum.mistakes, "99% of mistakes noticed");
  require(pct(sum.lag, 0.95) <= 8.0, "a new route within 8 s (95%)");
  require(sum.spoken >= 0.995 * sum.turns, "99.5% of turns spoken in time, whatever goes wrong");
  require(sum.wrongWords <= sum.prompts / 1000, "wrong words at most 1 in 1,000");
  require(sum.crowded <= sum.prompts / 5000, "no prompt on top of another (1 in 5,000)");
  std::printf("%s\n", failed ? "FAIL" : "PASS");
  return failed ? 1 : 0;
}
