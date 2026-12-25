// reroute_eval CORE WAYS JOURNEYS.tsv ROADSIDE.tsv,... [--log OUT] [--max-km K] [--turns N] [--size N] [--routes OUT]
//
// --size N takes N journeys spread evenly over the file. --routes writes every new route to OUT.jsonl and OUT.jsonl.nodes, as
// tools/guidance/legal.py reads them, with where the car was, the seconds since the mistake and whether it says to turn round.
//
// Is the new route a good one? On each journey the driver turns off by mistake at up to N places (default 4), a drive
// each. When a new route comes it is held against where the car really is:
//  - it starts on the road the car is on, going the way the car goes;
//  - its first turn is far enough off to be told and taken (else the driver misses it, carries on, and waits for another);
//  - it is about as quick as the best one from the car's true place;
//  - the driver, doing as told, needs one new route, not one after another;
// and how long the whole mistake cost against a perfect passenger with a map.

#include <chrono>
#include <cstdio>
#include <map>

#include "dm/gps_filter.hpp"
#include "dm/navigator.hpp"
#include "sim.hpp"

namespace {

using sim::pct;
using sim::Path;

struct Totals {
  int mistakes = 0, unseen = 0, routes = 0, wrongPlace = 0, backwards = 0, tooSoon = 0, told = 0, unsaid = 0, slower = 0, chased = 0, unsettled = 0, back = 0, turnRound = 0;
  std::vector<double> fromFar, notice, lead, lostS, planMs;
};

std::ofstream routesOut, nodesOut;
int routesN = 0;

// A new route as dm_guidance_dump writes one, less the road details.
void writeRoute(const std::string& id, const dm::Navigator& nav, dm::LatLon car, double heading, double sinceS, int nth) {
  const dm::Route& r = nav.route();
  const dm::Guidance& g = nav.guidance();
  const std::string key = id + "#" + std::to_string(++routesN);
  char b[200];
  routesOut << "{\"id\":\"" << key << "\",\"points\":[";
  for (size_t i = 0; i < r.points.size(); ++i) std::snprintf(b, sizeof b, "%s[%.6f,%.6f]", i ? "," : "", r.points[i].lat, r.points[i].lon), routesOut << b;
  routesOut << "],\"at\":[";
  for (size_t i = 0; i < g.pointAtM.size(); ++i) std::snprintf(b, sizeof b, "%s%.1f", i ? "," : "", g.pointAtM[i]), routesOut << b;
  routesOut << "],\"ways\":[";
  for (size_t i = 0; i < r.ways.size(); ++i) routesOut << (i ? "," : "") << r.ways[i];
  std::snprintf(b, sizeof b, "],\"car\":[%.6f,%.6f,%.0f],\"since\":%.1f,\"nth\":%d,\"seconds\":%.0f", car.lat, car.lon, heading, sinceS, nth, r.seconds);
  routesOut << b << ",\"roads\":[],\"passes\":[],\"steps\":[";
  for (size_t k = 0; k < g.steps.size(); ++k) {
    const dm::Step& s = g.steps[k];
    routesOut << (k ? "," : "") << "{\"type\":" << static_cast<int>(s.type) << ",\"point\":" << s.point << ",\"at\":" << s.atM << ",\"text\":\"";
    for (char c : s.text) if (c != '"' && c != '\\') routesOut << c;
    routesOut << "\",\"lanes\":[";
    for (size_t j = 0; j < s.lanes.arrows.size(); ++j) routesOut << (j ? "," : "") << "\"" << s.lanes.arrows[j] << (s.lanes.use[j] ? "**" : "") << "\"";
    routesOut << "]}";
  }
  routesOut << "]}\n";
  nodesOut << key << "\t1\t0\t0\t" << r.metres << "\t" << r.seconds << "\t";
  for (size_t i = 0; i < r.nodeIds.size(); ++i) nodesOut << (i ? "," : "") << r.nodeIds[i];
  nodesOut << "\n";
}

constexpr double kReact = 4.0;  // seconds to hear a new instruction and start to do it

void mistake(const sim::World& w, const sim::Trip& trip, const dm::Route& route, const std::vector<double>& at, double after, double before, unsigned seed, Totals& T,
             std::vector<std::string>& log) {
  std::mt19937 rng(seed);
  std::normal_distribution<double> n01(0, 1);
  Path off;
  double leaveM = 0;
  if (!sim::detour(w, route, at, after, before, rng, &off, &leaveM, 40, 170)) return;
  dm::Navigator nav(w.core, w.ways);
  nav.setRoadside(&w.side);
  nav.startWith(route, trip.to);
  const Path main = sim::pathOf(route, w.ways, trip.to, &w.side);
  dm::GpsFilter filter;
  ++T.mistakes;

  const Path* path = &main;
  Path fresh;
  double along = std::max(0.0, leaveM - 500), v = main.mps(along);
  int onAgain = 0;
  double tLeft = -1, followed = -1, tTurn = -1, pending = -1;
  bool counted = false;
  double againstAt = -1;
  std::string againstSays;
  bool roundNoted = false;
  double farT = -1;  // when the car was really 25 m from the route
  bool wentOff = false, saidSome = false, firstRoute = true;
  int routes = 0;
  double ex = 0, ey = 0, best = -1;
  std::string turnText;
  char where[200];
  auto note = [&](const std::string& what) { log.push_back(std::string(where) + what); };
  for (int tick = 0; tick < 6000; ++tick) {
    const double t = tick * 0.1;
    const double toEnd = path->length() - along;
    double target = path->mps(along + v / 2);
    if (path == &main && !wentOff && along > leaveM - 60) target = std::min(target, 9.0);
    v = std::max(0.0, v + std::clamp(target - v, -0.3, 0.18));
    if (toEnd < 5) return;  // ran out of road
    along += v * 0.1;
    if (!wentOff && along >= leaveM) {
      wentOff = true;
      tLeft = t;
      along = along - leaveM;
      path = &off;
      // What a perfect passenger would do from here.
      dm::RouteOptions o;
      o.headingDeg = off.bearing(along + 25);
      try {
        best = w.core.routes(off.point(along + 25), trip.to, o).front().seconds + 3;
      } catch (const std::exception&) {
        return;
      }
    }
    const dm::LatLon line = path->point(along);
    const double heading = path->bearing(along);
    std::snprintf(where, sizeof where, "%s-%u t=%.0f+%.0f %.5f,%.5f v=%.0f h=%.0f ", trip.id.c_str(), seed, tLeft, t - tLeft, line.lat, line.lon, v, heading);
    if (pending >= 0) pending += 0.1;
    if (tick % 10) continue;
    ex = 0.95 * ex + 0.31 * 4 * n01(rng);
    ey = 0.95 * ey + 0.31 * 4 * n01(rng);
    dm::GpsFix f;
    f.t = t;
    f.pos = dm::destination(dm::destination(dm::destination(line, heading - 90, 2.5), 90, ex), 0, ey);
    f.accuracyM = 6;
    f.speedMps = std::max(0.0, v + 0.2 * n01(rng));
    f.bearingDeg = v > 0.5 ? std::fmod(heading + 3 * n01(rng) + 360, 360) : dm::kNoValue;
    const auto c0 = std::chrono::steady_clock::now();
    const dm::NavState s = nav.update(filter.update(f));
    if (s.arrived) return;
    if (s.turnRound && !roundNoted) {
      roundNoted = true;
      note("ROUND: told to turn round");
    }
    if (againstAt >= 0) {
      if (s.turnRound) {
        ++T.told;  // finds a drive to turn in
        return;
      }
      if (s.rerouted) againstAt = -1;  // put right before the driver could act on it
      if (againstAt >= 0 && t - againstAt > 6) {
        ++T.backwards;
        againstAt = -1;
        note(againstSays);
      }
    }
    if (wentOff && farT < 0) {
      double a = 0, o = 0;
      if (!sim::placeOn(main, line, std::nan(""), &a, &o, leaveM - 200, leaveM + 1500) || o > 25) farT = t;
    }
    // His own way led him back onto the route (a service road beside it): the mistake begins where he leaves it for good.
    if (wentOff && firstRoute) {
      double a = 0, o = 0;
      const bool on = v > 2.0 && sim::placeOn(main, line, heading, &a, &o, leaveM - 200, leaveM + 1500) && o < 8;
      onAgain = on ? onAgain + 1 : v > 2.0 ? 0 : onAgain;
      if (onAgain >= 10) tLeft = t, farT = -1;
    }
    if (s.rerouted && firstRoute && wentOff) {
      std::snprintf(where, sizeof where, "%s-%u %.5f,%.5f ", trip.id.c_str(), seed, line.lat, line.lon);
      note("SEEN after " + std::to_string(t - tLeft).substr(0, 4) + " s, " + (farT < 0 ? "never 25 m away" : std::to_string(t - farT).substr(0, 4) + " s after it was 25 m away") + ", v=" + std::to_string(static_cast<int>(v)));
      T.fromFar.push_back(farT < 0 ? 0 : t - farT);
    }
    if (s.rerouted) {
      T.planMs.push_back(std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - c0).count());
      if (!wentOff) return note("NEEDLESS before the mistake");
      ++routes;
      ++T.routes;
      if (routesOut.is_open()) writeRoute(trip.id + "-" + std::to_string(seed), nav, line, heading, t - tLeft, routes);
      if (firstRoute) T.notice.push_back(t - tLeft);
      firstRoute = false;
      const dm::Route& r = nav.route();
      fresh = sim::pathOf(r, w.ways, trip.to, &w.side);
      double a = 0, o = 0;
      const bool there = sim::placeOn(fresh, line, heading, &a, &o, 0, 250);
      double any = 0, anyOff = 0;
      sim::placeOn(fresh, line, std::nan(""), &any, &anyOff, 0, 250);
      if (anyOff > 15) {
        ++T.wrongPlace;
        note("NOT WHERE THE CAR IS: starts " + std::to_string(static_cast<int>(anyOff)) + " m off");
      } else if (!there || o > 15) {
        // The word comes a few seconds later: until the car has straightened up, its direction is not sure.
        againstAt = t;
        againstSays = "BACKWARDS: the new route sets off against the car; card: " + (nav.guidance().steps.size() > 1 ? nav.guidance().steps[0].text + "; " + nav.guidance().steps[1].text : "");
      } else {
        // As quick as from the true place?
        dm::RouteOptions op;
        op.headingDeg = heading;
        try {
          const double ideal = w.core.routes(line, trip.to, op).front().seconds;
          const double rest = r.seconds * (1 - a / std::max(1.0, fresh.length()));
          if (rest > ideal + 20 && rest > ideal * 1.05) ++T.slower, note("SLOWER by " + std::to_string(static_cast<int>(rest - ideal)) + " s than from the car's true place");
        } catch (const std::exception&) {
        }
        // Where it parts from the road the driver is on.
        double part = -1;
        for (double x = 0; x < 3000 && along + x < path->length() && a + x < fresh.length(); x += 5)
          if (double pa, po; !sim::placeOn(*path, fresh.point(a + x), fresh.bearing(a + x), &pa, &po, along + x - 60, along + x + 60) || po > 12) {
            part = std::max(0.0, x - 12);
            break;
          }
        const double lead = part < 0 ? 60 : part / std::max(v, 3.0);
        T.lead.push_back(std::min(60.0, lead));
        if (lead < kReact) {
          ++T.tooSoon;
          note("TOO SOON: its first turn is " + std::to_string(static_cast<int>(part)) + " m ahead, " + std::to_string(lead).substr(0, 3) + " s: " + (nav.guidance().steps.size() > 1 ? nav.guidance().steps[1].text : ""));
          // The driver misses it and carries on.
          followed = -1;
        } else {
          for (const auto& st : nav.guidance().steps)
            if (st.type == dm::Maneuver::UTurn && st.atM < 400 && routes == 1) ++T.turnRound;
          static Path own;
          own = fresh;
          path = &own;
          along = a;
          followed = t;
          pending = 0;
          // (Where the wrong road itself turns off and the new route goes straight on, there is nothing to say.)
          tTurn = -1;
          for (const auto& st : nav.guidance().steps)
            if (part >= 0 && st.type != dm::Maneuver::Depart && st.type != dm::Maneuver::Continue && st.atM > a && st.atM < a + part + 40) {
              tTurn = st.atM;
              turnText = st.text;
              break;
            }
          saidSome = false;
        }
      }
      if (routes == 3) ++T.chased, note("CHASED: a third new route");
    }
    if (followed >= 0) {
      for (const auto& x : s.say)
        if (x.rfind("Head ", 0) && x.rfind("Continue", 0) && x.rfind("Speed", 0)) saidSome = true;
      if (tTurn >= 0 && along > tTurn) {
        if (!saidSome) ++T.unsaid, note("UNSAID: the first turn of the new route came without a word: " + turnText);
        tTurn = -1;
      }
      if (t - followed > 40 && !counted) {
        counted = true;
        // Settled. What it cost: from the mistake to here and on, against the best there was.
        const double rest = nav.route().seconds * (1 - along / std::max(1.0, path->length()));
        T.lostS.push_back(std::max(0.0, (t - tLeft) + rest - best));
        if (T.lostS.back() > 180) note("COST " + std::to_string(static_cast<int>(T.lostS.back())) + " s more than it need have");
      }
      if (counted && tTurn < 0) return;
    }
    if (wentOff && routes == 0 && t - tLeft > 40) {
      // The wrong road led back onto the route.
      if (s.match.onRoute && dm::distanceM(line, s.match.snapped) < 15) {
        ++T.back;
        return;
      }
      ++T.unseen;
      return note("UNSEEN: no new route after 40 s, " + std::to_string(static_cast<int>(s.match.offsetM)) + " m off, on it " + std::to_string(s.match.onRoute) + ", its way differs by " + std::to_string(static_cast<int>(s.match.headingDiffDeg)) + ", joined " + std::to_string(s.match.alongM - leaveM));
    }
    if (wentOff && t - tLeft > 240) {
      if (followed >= 0 && t - followed > 40) return;
      ++T.unsettled;
      return note("UNSETTLED after four minutes");
    }
  }
}

}  // namespace

int main(int argc, char** argv) {
  if (argc < 5) return std::fprintf(stderr, "usage: see the top of reroute_eval.cpp\n"), 2;
  const auto core = dm::RoutingCore::open(argv[1]);
  const auto ways = dm::WayTagsFile::open(argv[2]);
  const dm::Roadside side = dm::Roadside::read(argv[4]);
  std::ofstream out;
  double maxKm = 1e9;
  int turns = 4;
  size_t size = 1000000;
  for (int i = 5; i + 1 < argc; i += 2) {
    if (std::string(argv[i]) == "--log") out.open(argv[i + 1]);
    if (std::string(argv[i]) == "--max-km") maxKm = std::stod(argv[i + 1]);
    if (std::string(argv[i]) == "--turns") turns = std::stoi(argv[i + 1]);
    if (std::string(argv[i]) == "--size") size = std::stoul(argv[i + 1]);
    if (std::string(argv[i]) == "--routes") routesOut.open(argv[i + 1]), nodesOut.open(std::string(argv[i + 1]) + ".nodes");
  }
  const sim::World w{*core, *ways, side, nullptr};
  Totals T;
  std::vector<std::string> log;
  std::vector<sim::Trip> trips = sim::readTrips(argv[3]);
  std::erase_if(trips, [&](const sim::Trip& t) { return dm::distanceM(t.from, t.to) > maxKm * 1000; });
  for (size_t k = 0, all = trips.size(); k < std::min(size, all); ++k) {
    const sim::Trip trip = trips[size < all ? k * all / size : k];
    dm::Route r;
    try {
      r = core->routes(trip.from, trip.to, {}).front();
    } catch (const std::exception&) {
      continue;
    }
    std::vector<double> at(r.points.size(), 0);
    for (size_t i = 1; i < at.size(); ++i) at[i] = at[i - 1] + dm::distanceM(r.points[i - 1], r.points[i]);
    if (at.back() < 3000) continue;
    for (int k = 0; k < turns; ++k)
      mistake(w, trip, r, at, 600 + (at.back() - 1600) * k / turns, 600 + (at.back() - 1600) * (k + 1) / turns, static_cast<unsigned>(k + 1), T, log);
  }
  if (out.is_open())
    for (const auto& x : log) out << x << "\n";
  std::printf("%d wrong turns (%d led back by themselves), %d new routes\n", T.mistakes, T.back, T.routes);
  std::printf("noticed after: median %.0f s, 95%% within %.0f s, 99%% within %.0f s; not at all: %d\n", pct(T.notice, 0.5), pct(T.notice, 0.95), pct(T.notice, 0.99), T.unseen);
  std::printf("  from when it was 25 m off the route: median %.0f s, 95%% within %.0f s, 99%% within %.0f s\n", pct(T.fromFar, 0.5), pct(T.fromFar, 0.95), pct(T.fromFar, 0.99));
  std::printf("starts somewhere else: %d; sets off against the car: %d without a word, %d saying to turn round; slower than it need be: %d\n", T.wrongPlace, T.backwards, T.told, T.slower);
  std::printf("time to its first turn: median %.0f s, 5%% under %.0f s; too soon to take: %d; not said: %d; begins with turning round: %d\n", pct(T.lead, 0.5), pct(T.lead, 0.05), T.tooSoon,
              T.unsaid, T.turnRound);
  std::printf("three or more new routes: %d; not settled in four minutes: %d\n", T.chased, T.unsettled);
  std::printf("cost of the mistake over the best there was: median %.0f s, 95%% within %.0f s, 99%% within %.0f s\n", pct(T.lostS, 0.5), pct(T.lostS, 0.95), pct(T.lostS, 0.99));
  std::printf("planning took: median %.0f ms, 99%% within %.0f ms\n", pct(T.planMs, 0.5), pct(T.planMs, 0.99));
  int failed = 0;
  auto mark = [&](const char* what, double got, double most) {
    if (got <= most) return;
    ++failed;
    std::printf("TARGET MISSED: %s %.1f (at most %.1f)\n", what, got, most);
  };
  const double wrong = std::max(1, T.mistakes) / 100.0, routes = std::max(1, T.routes) / 100.0;
  mark("wrong turns not seen, %", T.unseen / wrong, 1);
  mark("seconds until a new route, 95%", pct(T.notice, 0.95), 20);
  mark("new routes that start elsewhere or against the car, %", (T.wrongPlace + T.backwards) / routes, 1.5);
  mark("new routes with a first turn too soon to take, %", T.tooSoon / routes, 7);
  mark("first turns not said, %", T.unsaid / routes, 1.5);
  mark("a third new route, %", T.chased / wrong, 1);
  mark("not settled in four minutes, %", T.unsettled / wrong, 1);
  mark("seconds the mistake cost, 95%", pct(T.lostS, 0.95), 120);
  std::printf(failed ? "FAIL (%d targets missed)\n" : "PASS (%d targets missed)\n", failed);
  return failed ? 1 : 0;
}
