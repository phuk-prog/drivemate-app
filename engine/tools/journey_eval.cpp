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
#include <chrono>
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
  // The harder half (24 Dec 2026).
  Fork,          // the wrong side of a fork, or a slip road missed: 8 to 40 degrees apart
  TurnBack,      // turns round in the road and drives back
  Ignores,       // takes another road and keeps to it for two minutes, whatever the app says
  StopThenWrong, // a stop is added on the way, visited, and later a wrong turn
  ParksShort,    // parks in the street 90 m before the end and gets out
  CarPark,       // starts 60 m from any road and finds the way out
  LongTunnel,    // no GPS for three minutes at a steady pace
  Patchy,        // three minutes of 8 s without and 6 s with GPS (trees, bridges, high streets)
  Dragged,       // GPS slides 60 m to one side, a metre a second, claiming to be sure
  Behind,        // GPS 30 m behind for a minute
  Canyon,        // a minute of positions 25 m out in every direction, and headings and speeds wrong too
  Every3s,       // a fix only every three seconds (battery saver)
  LateNews,      // a road closed 250 m ahead, and another later
  WrongInCity,   // a wrong turn while tall buildings push the GPS
  Chaos,         // three to six of all these at once, at random
  Chaos2,
  Count
};
const char* kFaults[] = {"clean",  "wrong-turn", "wrong-turns-3", "outage-30s", "outage-60s", "outage-queue", "outage-turn",
                         "outage-wrong", "city", "noisy", "jumps", "spoof", "frozen", "no-speed", "muddled", "asleep",
                         "cold-start", "jam", "services", "closure", "everything", "fork", "turn-back", "ignores", "stop-wrong",
                         "parks-short", "car-park", "long-tunnel", "patchy", "dragged", "behind", "canyon", "every-3s", "late-news",
                         "wrong-in-city", "chaos", "chaos-2"};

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
  int storms = 0, nonsense = 0, shown = 0, shownRight = 0, backToStop = 0;
  std::vector<double> lag, posOn, posOff, eta, lead, etaReal, ms;
};

struct World {
  const dm::RoutingCore& core;
  const dm::WayTagsFile& ways;
  const dm::Roadside& side;
  std::ofstream* log;
};

// Another road out of a junction on the route: drives down it, then on towards somewhere else.
bool detour(const World& w, const dm::Route& r, const std::vector<double>& at, double afterM, double beforeM, std::mt19937& rng, Path* out,
            double* leaveM, double minDeg = 30, double maxDeg = 181) {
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
      const double apart = dm::bearingDiffDeg(x.bearingDeg, on);
      if (apart < minDeg || apart > maxDeg) continue;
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

// Turning round in the road where that is allowed: the way back along the route.
bool turnBack(const World& w, const Path& p, double afterM, double beforeM, std::mt19937& rng, Path* out, double* leaveM) {
  std::uniform_real_distribution<double> u(afterM, std::max(afterM + 1, beforeM));
  for (int i = 0; i < 30; ++i) {
    const double at = u(rng);
    if (at < 700 || at > p.length() - 500) continue;
    bool both = true;
    for (double b = 10; b < 600 && both; b += 40) {
      dm::RoutingCore::NearRoad q;
      both = w.core.nearestRoad(p.point(at - b), p.bearing(at - b) + 180, 30, &q) && q.distanceM < 3;
    }
    if (!both) continue;
    Path r;
    const double end = std::max(0.0, at - 4000);
    for (double m = at; m > end; m -= 5) {
      r.at.push_back(at - m);
      r.pts.push_back(p.point(m));
      r.speed.push_back(at - m < 15 ? 1.5 : std::max(p.mps(m), 3.0));
    }
    if (r.pts.size() < 50) continue;
    *out = r;
    *leaveM = at;
    return true;
  }
  return false;
}

void drive(const World& w, const std::string& id, dm::LatLon from, dm::LatLon to, Fault fault, Score& sc) {
  std::mt19937 rng(static_cast<unsigned>(std::hash<std::string>{}(id) * 31 + static_cast<unsigned>(fault)));
  std::normal_distribution<double> n01(0, 1);
  std::uniform_real_distribution<double> u01(0, 1);
  std::vector<Fault> on = {fault};
  if (fault == Fault::Chaos || fault == Fault::Chaos2) {
    const int n = 3 + static_cast<int>(u01(rng) * 3.99);
    while (static_cast<int>(on.size()) <= n) {
      const auto f = static_cast<Fault>(1 + static_cast<int>(u01(rng) * (static_cast<int>(Fault::Chaos) - 1.001)));
      if (f != Fault::Everything && std::find(on.begin(), on.end(), f) == on.end()) on.push_back(f);
    }
  }
  auto has = [&](Fault f) { return std::find(on.begin(), on.end(), f) != on.end(); };
  const bool chaos = on.size() > 1;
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

  if (chaos) {
    std::string s = "FAULTS";
    for (size_t i = 1; i < on.size(); ++i) s += std::string(" ") + kFaults[static_cast<int>(on[i])];
    say(s);
  }
  // This driver: quicker or slower than most, and not always the same; keeps left of the middle of the road,
  // which the map draws a few metres out.
  const double pace = std::exp(0.12 * n01(rng));
  double mood = 0, mapE = 0, mapN = 0;

  // When and where things go wrong.
  const double len = path.length();
  std::vector<double> mistakesAt;
  if (has(Fault::WrongTurn) || has(Fault::OutageWrong) || has(Fault::Fork) || has(Fault::TurnBack) || has(Fault::Ignores) ||
      has(Fault::WrongInCity)) mistakesAt = {len * (0.2 + 0.4 * u01(rng))};
  if (has(Fault::WrongTurns3) || all) mistakesAt = {len * 0.15, len * 0.35, len * 0.55};
  double outFromM = 1e12, outS = 0;
  if (has(Fault::Outage30)) outFromM = len * 0.4, outS = 30;
  if (has(Fault::Outage60)) outFromM = len * 0.4, outS = 60;
  if (has(Fault::OutageQueue)) outFromM = len * 0.4, outS = 90;
  if (all) outFromM = len * 0.75, outS = 40;
  if (has(Fault::LongTunnel)) outFromM = len * 0.4, outS = 180;
  if (has(Fault::StopThenWrong)) mistakesAt = {len * 0.7};
  if (has(Fault::OutageTurn)) {
    const auto& st = nav.guidance().steps;
    std::vector<double> turns;
    for (const auto& s : st)
      if (std::fabs(s.turnDeg) > 45 && s.type != dm::Maneuver::Arrive && s.atM > 500 && s.atM < len - 300) turns.push_back(s.atM);
    if (turns.empty() && !chaos) {
      --sc.drives;
      return;
    }
    if (turns.empty()) turns.push_back(len / 2);
    const double t = turns[static_cast<size_t>(u01(rng) * static_cast<double>(turns.size() - 1))];
    outFromM = t - path.mps(t) * 12;
    outS = 25;
  }

  double leaveM = 1e12;
  Path other, was;
  double wasFrom = 0;
  bool strayed = false, rejoin = false;
  double offDriven = 0, backFor = 0, goneFor = 0;
  size_t mistake = 0;
  auto planMistake = [&](double alongNow) {
    leaveM = 1e12;
    while (mistake < mistakesAt.size()) {
      const double left = path.length() - alongNow;
      const double a = alongNow + std::max(200.0, mistake == 0 ? mistakesAt[0] - alongNow : left * 0.2);
      ++mistake;
      if (left < 1200) continue;
      const double b = std::min(path.length() - 500, a + 8000);
      if (has(Fault::TurnBack) ? turnBack(w, path, a, b, rng, &other, &leaveM)
          : has(Fault::Fork)   ? detour(w, route, path.at, std::min(a, len * 0.15), path.length() - 400, rng, &other, &leaveM, 8, 40)
                               : detour(w, route, path.at, a, b, rng, &other, &leaveM)) return;
      leaveM = 1e12;
    }
  };
  // With a stop, the wrong turn comes after it.
  if (!has(Fault::StopThenWrong)) planMistake(0);
  if ((has(Fault::Fork) || has(Fault::TurnBack)) && leaveM > 1e11 && !chaos) {
    --sc.drives;  // no such place on this road
    return;
  }
  if (has(Fault::OutageWrong)) {
    if (leaveM > 1e11 && !chaos) {
      --sc.drives;
      return;
    }
    if (leaveM < 1e11) outFromM = std::max(50.0, leaveM - 150), outS = 35;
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
  int closuresDue = has(Fault::LateNews) ? 2 : has(Fault::Closure) ? 1 : 0;
  double closureAtM = len * 0.3;
  // A stop somewhere to one side of the way, asked for a third of the way along.
  bool stopDue = has(Fault::StopThenWrong), stopVisited = false;
  dm::LatLon stopAt{};
  double stopWait = 0, ignoreUntil = -1, manoeuvre = 0, parkedFor = 0, shortM = has(Fault::ParksShort) ? 90 : 0;
  double exitLeft = has(Fault::CarPark) ? 45 : 0;
  std::vector<double> newRoutes;  // when, for storms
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
  double patchy = 0, dragged = 0, behind = 0, canyon = 0;
  const double dragDir = 360 * u01(rng);
  bool burstDone = false, sleepDone = false, frozenDone = false, cityDone = false, outDone = false;
  dm::GpsFix frozen;
  std::vector<dm::GpsFix> late;
  std::vector<int> stepSaid(nav.guidance().steps.size(), 0);
  std::map<int, double> saidAt;
  size_t scored = 1;
  double lastSay = -1e9, etaShown = -1, etaAt = 0;
  bool arrived = false;
  std::string lastMatch;
  double endT = -1;
  double t = 0;
  double limitS = path.length() / 4 + 3600;

  for (; t < limitS; t += 1) {
    // ---- the car moves
    mood = 0.98 * mood + std::sqrt(1 - 0.98 * 0.98) * 0.12 * n01(rng);
    double target = path.mps(along + v / 2) * std::clamp(pace * (1 + mood), 0.6, 1.5);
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
    if (manoeuvre > 0) manoeuvre -= 1, target = 0, v = 0;  // turning round
    if (exitLeft > 0) {
      // Round a car park: slow, off the map, no nearer to anywhere.
      exitLeft -= 1;
      side = 60 * std::min(1.0, exitLeft / 15);
      target = exitLeft > 15 ? 0 : 3;
    }
    if (stopWait > 0) stopWait -= 1, target = 0, v = std::min(v, 2.0);
    if (shortM > 0 && onRoute && path.length() - along < shortM + v * v / 6) target = 0;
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
      offDriven = backFor = 0;
      leaveM = 1e12;
      if (has(Fault::TurnBack)) manoeuvre = 6, v = 0, along = 0;
      if (has(Fault::Ignores)) ignoreUntil = t + 120;
      if (has(Fault::WrongInCity)) cityUntil = t + 40, cityDone = true;
    }
    along = std::min(along, path.length());
    const dm::LatLon line = path.point(along);
    double heading = path.bearing(along);
    mapE = 0.995 * mapE + std::sqrt(1 - 0.995 * 0.995) * 2.0 * n01(rng);
    mapN = 0.995 * mapN + std::sqrt(1 - 0.995 * 0.995) * 2.0 * n01(rng);
    dm::LatLon car = dm::destination(dm::destination(dm::destination(line, heading - 90, 2.5), 90, mapE), 0, mapN);
    if (strayed) {
      // It counts from when the car is truly off the route: another way out can run back onto it.
      double a, off;
      const bool there = placeOn(was, car, heading, &a, &off, wasFrom - (has(Fault::TurnBack) ? 4000 : 50), 1e12) && off < 20;
      // From when it has driven a car's length or three that way: standing still tells nobody anything.
      offDriven = there ? 0 : offDriven + v;
      if (!there && leftAt < 0 && offDriven > 15) leftAt = t;
      // The road it took came back to the route: carries on along it.
      backFor = there ? backFor + 1 : 0;
      // Seconds of driving away from the route with GPS on. Waiting at a junction tells nobody anything.
      goneFor = leftAt < 0 ? 0 : goneFor + (v > 2 && outUntil <= t);
      if (backFor > 8 && leftAt >= 0) {
        if (t - leftAt >= 5) --sc.mistakes;  // back on the route before anyone needed to know
        leftAt = -1;
      }
      if (backFor > 8 && leftAt < 0 && adoptAt < 0 && t >= ignoreUntil) adoptAt = t, rejoin = true;
      if (there && leftAt >= 0 && t - leftAt < 5) leftAt = -1;
      if (leftAt >= 0 && t - leftAt == 5) ++sc.mistakes;
      if (leftAt >= 0 && t - leftAt >= 6 && t - leftAt < 60 && outUntil < t) say("t=" + std::to_string(int(t)) + " SLOW, truly " + std::to_string(int(off)) + " m off " + lastMatch);
    }
    if (side > 0) car = dm::destination(car, heading - 90, side);
    if (exitLeft > 15) {
      // Round and round at 2 m/s.
      car = dm::destination(car, 40 * exitLeft, 15);
      heading = std::fmod(40 * exitLeft + 270, 360);
    }
    if (nav.hasStop() && stopWait <= 0 && !stopVisited && onRoute && dm::distanceM(car, stopAt) < 60) {
      stopVisited = true;
      stopWait = 60;
    }
    if (stopVisited && stopWait == 1 && onRoute) planMistake(along);
    if (shortM > 0 && onRoute && v >= 0.1 && endT >= 0) endT = -1;  // it was a red light
    if (shortM > 0 && onRoute && v < 0.1 && path.length() - along < shortM + 40) {
      if (endT < 0) endT = t;
      if (t > std::max(endT, outUntil) + 150) break;
    }
    if (onRoute && along >= path.length() - 1) {
      v = 0;
      if (endT < 0) endT = t;
      if (t > std::max(endT, outUntil) + 25) break;
    }
    if (!onRoute && along >= path.length() - 1) v = 0;  // nowhere left to go: waits for a route

    // ---- the phone's receiver
    if (!outDone && onRoute && along >= outFromM) outUntil = t + outS, outDone = true;
    const double sigma = has(Fault::Noisy) ? 12 : 4, rho = 0.92;
    ex = rho * ex + std::sqrt(1 - rho * rho) * n01(rng) * sigma;
    ey = rho * ey + std::sqrt(1 - rho * rho) * n01(rng) * sigma;
    dm::GpsFix f;
    f.t = t + 0.15 * std::clamp(n01(rng), -2.0, 2.0);  // never quite once a second
    f.pos = dm::destination(dm::destination(car, 90, ex), 0, ey);
    f.accuracyM = 1.5 * sigma;
    f.speedMps = std::max(0.0, v + n01(rng) * 0.3);
    f.bearingDeg = v > 0.5 ? std::fmod(heading + n01(rng) * 3 + 360, 360) : dm::kNoValue;
    bool got = outUntil <= t;
    if (has(Fault::Patchy) && along > len * 0.3 && patchy < 180) got = got && std::fmod(patchy, 14) >= 8, patchy += 1;
    if (has(Fault::Every3s)) got = got && std::fmod(t, 3) == 0;
    if (has(Fault::Dragged) && along > len * 0.35 && dragged < 120) {
      dragged += 1;
      f.pos = dm::destination(f.pos, dragDir, std::min(dragged, 60.0) * std::min(1.0, (120 - dragged) / 10));
    }
    if (has(Fault::Behind) && along > len * 0.3 && behind < 60) {
      behind += 1;
      f.pos = dm::destination(f.pos, heading + 180, 30 * std::min({1.0, behind / 8, (60 - behind) / 8}));
    }
    if (has(Fault::Canyon) && along > len * 0.3 && canyon < 60) {
      canyon += 1;
      f.pos = dm::destination(f.pos, 23 * canyon, 25);
      f.accuracyM = 15;
      f.speedMps = std::max(0.0, f.speedMps + 1.5 * n01(rng));
      if (v > 0.5) f.bearingDeg = std::fmod(heading + 25 * n01(rng) + 720, 360);
    }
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
    if (stopDue && onRoute && along > len * 0.3 && filter.last().valid) {
      stopDue = false;
      stopAt = dm::destination(path.point(std::min(len - 500, len * 0.45)), 360 * u01(rng), 350);
      std::string why;
      const auto& e = filter.last();
      if (nav.addStop(stopAt, e.pos, e.speedMps >= 3 ? e.headingDeg : std::nan(""), &why)) {
        // The road nearest to it is where the car stops.
        try {
          stopAt = w.core.routes(e.pos, stopAt, {}).front().points.back();
        } catch (const std::exception&) {
        }
        adoptAt = t;
        onRoute = false;
        ++version;
      }
    }
    if (closuresDue > 0 && onRoute && along > closureAtM) {
      // The news: the road is shut from 1.5 miles or a fifth of the way on, for 300 m.
      --closuresDue;
      const double a = along + (has(Fault::LateNews) ? 250 : std::clamp((path.length() - along) * 0.3, 600.0, 2500.0));
      closureAtM = along + (path.length() - along) * 0.4;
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
      const auto clock0 = std::chrono::steady_clock::now();
      const dm::NavState s = nav.update(e);
      sc.ms.push_back(std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - clock0).count());
      if (s.active && !(std::isfinite(s.remainingM) && std::isfinite(s.remainingS) && s.remainingM >= 0 && s.remainingS >= 0 &&
                        std::isfinite(s.match.snapped.lat) && std::isfinite(s.match.snapped.lon) && 
                        // (With no GPS the app cannot know that the car went another way.)
                        (s.match.coasting || dm::distanceM(s.match.snapped, car) < 5000) &&
                        s.stepIndex < static_cast<int>(nav.guidance().steps.size()))) {
        ++sc.nonsense;
        say("t=" + std::to_string(int(t)) + " NONSENSE");
      }
      if (w.log) {
        char b[200];
        std::snprintf(b, sizeof b, "[off %.0f m, heading %.0f, acc %.0f, v %.0f, est err %.0f, along %.0f]", s.match.offsetM, s.match.headingDiffDeg,
                      e.accuracyM, e.speedMps, dm::distanceM(e.pos, car), s.match.alongM);
        lastMatch = b;
      }
      if (s.rerouted) {
        ++sc.reroutes;
        ++version;
        newRoutes.push_back(t);
        while (newRoutes.front() < t - 60) newRoutes.erase(newRoutes.begin());
        if (newRoutes.size() == 6) {
          ++sc.storms;
          say("t=" + std::to_string(int(t)) + " STORM: six new routes in a minute");
        }
        if (stopVisited && nav.hasStop()) {
          ++sc.backToStop;
          say("t=" + std::to_string(int(t)) + " BACK TO THE STOP already visited");
        }
        // Truly on the route it had? Then the new one was not needed.
        const bool good = onRoute && leftAt < 0 && side < 15 && t - routeSince > 5;
        if (good) {
          ++sc.falseRoutes;
          say("t=" + std::to_string(int(t)) + " FALSE new route, car on its route at " + std::to_string(int(along)) + " m " + was_);
        } else if (leftAt >= 0) {
          if (t - leftAt < 5) ++sc.mistakes;
          ++sc.found;
          // A driver who ignores the new routes gets fewer of them: that is meant.
          if (t >= ignoreUntil || newRoutes.size() < 3) sc.lag.push_back(goneFor);
          say("t=" + std::to_string(int(t)) + " new route after " + std::to_string(int(t - leftAt)) + " s");
          leftAt = -1;
        }
        onRoute = false;
        strayed = false;
        adoptAt = std::max(t + 2, ignoreUntil);  // the driver looks
      }
      if (s.arrived && !arrived) {
        arrived = true;
        const double gap = std::min(dm::distanceM(car, to), dm::distanceM(car, nav.route().points.back()));
        // Or right beside it, but with the way in still to drive round to.
        // (Standing for minutes a street away is as good as there.)
        if (gap > (shortM > 0 || (v < 0.1 && parkLeft > 0) ? 170 : 80) || (onRoute && path.length() - along > 150 && v > 1)) {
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
      // The turn on the screen is the one the car is coming to. Not within 40 m of the change-over.
      if (known && adoptAt < 0 && outUntil <= t && side == 0 && t - routeSince > 5 && !s.offRoute && !s.arrived && s.stepIndex > 0) {
        const auto& st = nav.guidance().steps;
        bool close = false;
        int truly = static_cast<int>(st.size()) - 1;
        for (int k = static_cast<int>(st.size()) - 1; k >= 1; --k) {
          const double done = std::max(st[static_cast<size_t>(k)].atM, st[static_cast<size_t>(k)].leaveAtM) + 5;
          close |= std::fabs(done - along) < 40;
          if (along < done) truly = k;
        }
        if (!close) ++sc.shown, sc.shownRight += truly == s.stepIndex;
      }
      for (const auto& text : s.say) {
        ++sc.prompts;
        if (t - lastSay < 1.5) {
          ++sc.crowded;
          say("t=" + std::to_string(int(t)) + " CROWDED: " + text);
        }
        lastSay = t;
        if (w.log) say("t=" + std::to_string(int(t)) + " at " + std::to_string(int(along)) + ": " + text);
        const bool other_ = text.find("camera") != std::string::npos || text.rfind("Speed limit", 0) == 0 || text.rfind("In ", 0) == 0 ||
                            text.rfind("Head ", 0) == 0 || text.rfind("Continue on ", 0) == 0 || text.rfind("Continue for ", 0) == 0 || text.rfind("You have", 0) == 0;
        const bool guess = text.rfind("No GPS", 0) == 0;
        if (other_ || s.stepIndex < 1 || s.arrived) continue;
        int more = 0;
        for (size_t p = text.find(", then "); p != std::string::npos; p = text.find(", then ", p + 1)) ++more;
        // Time enough: seconds from the words to the junction at this speed.
        if (known && !stepSaid[static_cast<size_t>(s.stepIndex)]) {
          const auto& st = nav.guidance().steps[static_cast<size_t>(s.stepIndex)];
          if (st.type != dm::Maneuver::Arrive) saidAt[s.stepIndex] = t;
        }
        // A step said while the one before it (nothing to do there) is still the next.
        for (size_t k = static_cast<size_t>(s.stepIndex) + 1; k < std::min(stepSaid.size(), nav.guidance().steps.size()) && k <= static_cast<size_t>(s.stepIndex) + 2; ++k)
          if (text.rfind(nav.guidance().steps[k].text, 0) == 0) stepSaid[k] = 1;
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
        if ((placeOn(next, car, heading, &a, &off, 0, rejoin || ignoreUntil > 0 ? 1e12 : 600) && off < 16) ||
            (v < 0.5 && !onRoute && placeOn(next, car, std::nan(""), &a, &off, 0, 1e12) && off < 40)) {
          rejoin = strayed = false;
          path = next;
          route = nav.route();
          limitS = std::max(limitS, t + path.length() / 4 + 3600);  // a stop can be a ferry ride away
          along = a;
          onRoute = true;
          routeSince = t;
          leftAt = -1;
          adoptAt = -1;
          stepSaid.assign(nav.guidance().steps.size(), 0);
          saidAt.clear();
          // What was said while the driver was looking counts.
          scored = 1;
          while (scored < stepSaid.size() && nav.guidance().steps[scored].atM < along + v * 8 + 20) ++scored;
          if (!has(Fault::StopThenWrong) || stopVisited) planMistake(along);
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
          if (saidAt.count(static_cast<int>(scored))) sc.lead.push_back(t - saidAt[static_cast<int>(scored)]);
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
  if (arrived && endT > 0 && etaShown > 0 && has(Fault::Clean)) sc.etaReal.push_back(100 * std::fabs(etaShown - (endT - etaAt)) / (endT - etaAt));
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
  std::vector<double> searchMs;
  int searches = 0, foundPlace = 0, typed = 0, typedRight = 0, letters = 0, needed = 0;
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
          const auto clock0 = std::chrono::steady_clock::now();
          const auto results = find->search(q, t.from, 5);
          searchMs.push_back(std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - clock0).count());
          for (const auto& r : results)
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
        // A slip of the finger, anywhere after the first letter: swapped, missing, doubled, and the key next door.
        if (name.size() >= 5) {
          static const std::map<char, char> beside = {{'a', 's'}, {'b', 'n'}, {'c', 'v'}, {'d', 'f'}, {'e', 'r'}, {'f', 'g'}, {'g', 'h'}, {'h', 'j'},
                                                      {'i', 'o'}, {'j', 'k'}, {'k', 'l'}, {'l', 'k'}, {'m', 'n'}, {'n', 'm'}, {'o', 'p'}, {'p', 'o'},
                                                      {'q', 'w'}, {'r', 't'}, {'s', 'd'}, {'t', 'y'}, {'u', 'i'}, {'v', 'b'}, {'w', 'e'}, {'x', 'c'},
                                                      {'y', 'u'}, {'z', 'x'}};
          std::mt19937 rng(static_cast<unsigned>(std::hash<std::string>{}(t.id)));
          for (int kind = 0; kind < 4; ++kind) {
            size_t k = 1 + rng() % (name.size() - 2);
            while (k > 1 && !(std::isalpha(static_cast<unsigned char>(name[k])) && std::isalpha(static_cast<unsigned char>(name[k + 1])))) --k;
            std::string typo = name;
            if (kind == 0) std::swap(typo[k], typo[k + 1]);
            if (kind == 1) typo.erase(k, 1);
            if (kind == 2) typo.insert(k, 1, typo[k]);
            const auto key = beside.find(static_cast<char>(std::tolower(static_cast<unsigned char>(typo[k]))));
            if (kind == 3 && key != beside.end()) typo[k] = key->second;
            ++typed;
            const bool ok = look(typo);
            typedRight += ok;
            if (!ok && w.log) log << "slip " << typo << " for " << name << "\n";
          }
        }
        if (!got && w.log) log << "search " << t.id << " NOT FOUND " << name << "\n";
      }
    }
    trips.push_back(t);
  }
  if (find)
    std::printf("search: %d of %d destinations found by typing the town (%.0f%% of its letters needed); with a slip %d of %d\n",
                foundPlace, searches, 100.0 * needed / std::max(1, letters), typedRight, typed);

  std::printf("%-14s %6s %7s %5s %5s %10s %7s %7s %7s %6s %5s %6s %6s %6s %6s %5s\n", "fault", "drives", "arrived", "early", "false", "found",
              "lag p95", "turns", "lead p2", "screen", "wrong", "crowd", "p50", "p95", "dark95", "other");
  Score sum;
  auto secondsOk = [](const Score& s) {  // turns with four seconds' notice or more
    size_t n = 0;
    for (double x : s.lead) n += x >= 4;
    return 100.0 * static_cast<double>(n) / static_cast<double>(std::max<size_t>(1, s.lead.size()));
  };
  for (int f = 0; f < static_cast<int>(Fault::Count); ++f) {
    if (!only.empty() && ("," + only + ",").find(std::string(",") + kFaults[f] + ",") == std::string::npos) continue;
    Score s;
    for (const auto& t : trips) drive(w, t.id, t.from, t.to, static_cast<Fault>(f), s);
    std::printf("%-14s %6d %7d %5d %5d %5d/%-4d %6.0fs %6.2f%% %6.0fs %5.1f%% %5d %6d %5.1fm %5.1fm %5.0fm %5d\n", kFaults[f], s.drives, s.arrived,
                s.earlyArrival, s.falseRoutes, s.found, s.mistakes, pct(s.lag, 0.95), 100.0 * s.spoken / std::max(1, s.turns), pct(s.lead, 0.02),
                100.0 * s.shownRight / std::max(1, s.shown), s.wrongWords, s.crowded, pct(s.posOn, 0.5), pct(s.posOn, 0.95), pct(s.posOff, 0.95),
                s.storms + s.nonsense + s.backToStop);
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
    sum.storms += s.storms;
    sum.nonsense += s.nonsense;
    sum.backToStop += s.backToStop;
    sum.shown += s.shown;
    sum.shownRight += s.shownRight;
    for (auto m : {&Score::lag, &Score::lead, &Score::etaReal, &Score::ms, &Score::eta}) (sum.*m).insert((sum.*m).end(), (s.*m).begin(), (s.*m).end());
  }
  const double screen = 100.0 * sum.shownRight / std::max(1, sum.shown), notice = secondsOk(sum);
  std::printf("all: %d drives, %d arrived, %d said it too early, %d new routes for nothing, %d of %d mistakes noticed (p50 %.0f s, p95 %.0f s, "
              "p99 %.0f s), %d of %d turns spoken (%.2f%%), %.1f%% with 4 s to spare, right turn on the screen %.2f%% of the time, %d wrong words and "
              "%d crowded in %d prompts\n",
              sum.drives, sum.arrived, sum.earlyArrival, sum.falseRoutes, sum.found, sum.mistakes, pct(sum.lag, 0.5), pct(sum.lag, 0.95),
              pct(sum.lag, 0.99), sum.spoken, sum.turns, 100.0 * sum.spoken / std::max(1, sum.turns), notice, screen, sum.wrongWords, sum.crowded, sum.prompts);
  std::printf("     %d storms of new routes, %d impossible states, %d sent back to a stop already visited; an update takes %.2f ms (99.9%%: %.0f ms, "
              "worst %.0f ms); arrival time out by %.0f%% (half of drives) and %.0f%% (95%%) for drivers of different speeds\n",
              sum.storms, sum.nonsense, sum.backToStop, pct(sum.ms, 0.5), pct(sum.ms, 0.999), pct(sum.ms, 1), pct(sum.etaReal, 0.5), pct(sum.etaReal, 0.95));
  if (!only.empty()) return 0;
  // Machine-readable, for tools/ci/check_metrics.py.
  std::printf("METRIC journey.drives %d\n", sum.drives);
  std::printf("METRIC journey.arrived_pct %.2f\n", 100.0 * sum.arrived / std::max(1, sum.drives));
  std::printf("METRIC journey.said_arrived_too_early %d\n", sum.earlyArrival);
  std::printf("METRIC journey.needless_new_routes %d\n", sum.falseRoutes);
  std::printf("METRIC journey.mistakes_noticed_pct %.2f\n", 100.0 * sum.found / std::max(1, sum.mistakes));
  std::printf("METRIC journey.new_route_p95_s %.1f\n", pct(sum.lag, 0.95));
  std::printf("METRIC journey.new_route_p99_s %.1f\n", pct(sum.lag, 0.99));
  std::printf("METRIC journey.turns_spoken_pct %.2f\n", 100.0 * sum.spoken / std::max(1, sum.turns));
  std::printf("METRIC journey.turns_4s_notice_pct %.2f\n", notice);
  std::printf("METRIC journey.right_turn_on_screen_pct %.2f\n", screen);
  std::printf("METRIC journey.wrong_words %d\n", sum.wrongWords);
  std::printf("METRIC journey.typing_slips_found_pct %.1f\n", 100.0 * typedRight / std::max(1, typed));
  int towns = 0, townsFirst = 0;
  if (find) {
    // A big town by its name, typed in another city: it comes first, before the local street or bank named after it.
    for (const char* q : {"London", "Birmingham", "Manchester", "Leeds", "Glasgow", "Liverpool", "Sheffield", "Edinburgh", "Bristol", "Cardiff", "Leicester",
                          "Coventry", "Bradford", "Nottingham", "Plymouth", "Stoke-on-Trent", "Derby", "Southampton", "Aberdeen", "Portsmouth", "York",
                          "Dundee", "Norwich", "Swindon", "Reading", "Oxford", "Cambridge", "Exeter", "Gloucester", "Lincoln", "Chester", "Bath", "Carlisle",
                          "Durham", "Lancaster", "Worcester", "Perth", "Preston", "Halifax", "Taunton"})
      for (const dm::LatLon at : {dm::LatLon{51.4545, -2.5879}, {51.5072, -0.1276}, {53.48, -2.24}, {55.95, -3.19}, {54.6, -5.93}}) {
        const auto got = find->search(q, at, 5);
        ++towns;
        townsFirst += !got.empty() && got[0].name == q && (got[0].kind == dm::search::Kind::City || got[0].kind == dm::search::Kind::Town);
      }
    std::printf("     a big town typed by name in another city comes first %d times of %d\n", townsFirst, towns);
    std::printf("     a key press in the search box takes %.0f ms (half), %.0f ms (99%%), %.0f ms at worst\n", pct(searchMs, 0.5), pct(searchMs, 0.99), pct(searchMs, 1));
    std::printf("METRIC journey.search_ms_p99 %.0f\n", pct(searchMs, 0.99));
  }
  int failed = 0;
  auto require = [&](bool ok, const char* what) {
    if (!ok) ++failed, std::printf("TARGET MISSED: %s\n", what);
  };
  require(!find || (foundPlace == searches && typedRight >= 0.90 * typed), "every place found; 90% with a slip of any kind anywhere in the name");
  require(townsFirst >= 0.99 * towns, "a big town typed by name comes first (99%)");
  require(!find || (pct(searchMs, 0.99) <= 400.0 && pct(searchMs, 1) <= 2000.0), "results within 0.4 s of a key press (99%), never over 2 s");
  require(sum.arrived >= 0.999 * sum.drives, "arrival said (99.9%)");
  require(sum.earlyArrival <= sum.drives / 1000, "'arrived' only when the car is there (1 in 1,000)");
  require(sum.falseRoutes <= sum.drives / 200, "new routes for nothing on at most 1 faulty drive in 200");
  require(sum.found >= 0.995 * sum.mistakes, "99.5% of mistakes noticed");
  require(pct(sum.lag, 0.95) <= 8.0, "a new route within 8 s (95%)");
  require(pct(sum.lag, 0.99) <= 15.0, "a new route within 15 s (99%)");
  require(sum.spoken >= 0.997 * sum.turns, "99.7% of turns spoken, whatever goes wrong");
  require(notice >= 98.0, "4 s or more between the words and the turn (98%)");
  require(screen >= 99.5, "the right turn on the screen 99.5% of the time");
  require(sum.wrongWords <= sum.prompts / 2000, "wrong words at most 1 in 2,000");
  require(sum.crowded <= sum.prompts / 10000, "no prompt on top of another (1 in 10,000)");
  require(sum.storms <= sum.drives / 1000, "no run of new routes (six in a minute)");
  require(sum.nonsense == 0 && sum.backToStop == 0, "nothing impossible shown, and never back to a stop already visited");
  require(pct(sum.ms, 0.999) <= 50.0 && pct(sum.ms, 1) <= 2000.0, "an update within 50 ms (99.9%), never over 2 s");
  std::printf("%s\n", failed ? "FAIL" : "PASS");
  return failed ? 1 : 0;
}
