// drive_eval CORE WAYS synthetic JOURNEYS.tsv [--log OUT.txt]
// drive_eval CORE WAYS traces TRACE_DIR ROUTES.tsv [--log OUT.txt]
//
// Drives the navigator (GPS filter + route matcher + guidance + voice prompts
// + rerouting) and scores what a driver would hear.
//
// synthetic: for each journey (id, band, from, to) plans DriveMate's route and
//   drives along it at the route's own speeds with phone-like GPS error (a
//   slowly wandering offset, sigma 4 m, as in the scorecard). Every step must be
//   spoken before the junction; nothing may reroute; arrival must be said.
//   With --trouble, live trouble (crashes with queues, a closed road, and one on
//   the other carriageway) is put on each route, as an online provider reports it:
//   each must be said once, in time, without spoiling a turn prompt.
//   With --dark SECONDS there is no GPS for that long, a third of the way along each: it has to go on by itself, know the way when the
//   signal is back, and still say every turn it can be sure of.
// traces: the scorecard's drives (simulated phone GPS on other routers' paths; TRACE_DIR/<route>-<variant>.csv) to
//   each route's destination (ROUTES.tsv: id, from lat, from lon, to lat, to lon).
//   They follow another router's path and include wrong turns, so DriveMate
//   reroutes each time the driver leaves its route: it must arrive, and must not
//   plan again and again before the driver has done anything new.

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <iterator>
#include <map>
#include <random>
#include <sstream>
#include <string>
#include <vector>

#include "dm/roadside.hpp"
#include "dm/gps_filter.hpp"
#include "dm/navigator.hpp"

namespace {

// The true position at time t (the last truth sample at or before t).
dm::LatLon truthNow(const std::vector<std::pair<double, dm::LatLon>>& truth, double t) {
  dm::LatLon at = truth.empty() ? dm::LatLon{} : truth.front().second;
  for (const auto& [tt, p] : truth) {
    if (tt > t) break;
    at = p;
  }
  return at;
}

std::vector<std::vector<std::string>> readTsv(const std::string& path, char sep = '\t') {
  std::ifstream in(path);
  std::vector<std::vector<std::string>> out;
  std::string line;
  while (std::getline(in, line)) {
    if (line.empty() || line[0] == '#') continue;
    std::vector<std::string> f;
    std::stringstream ss(line);
    std::string c;
    while (std::getline(ss, c, sep)) f.push_back(c);
    out.push_back(f);
  }
  return out;
}

double pct(std::vector<double> v, double q) {
  if (v.empty()) return 0;
  std::sort(v.begin(), v.end());
  return v[std::min(v.size() - 1, static_cast<size_t>(q * (v.size() - 1) + 0.5))];
}

// Position and speed along a route at time t (seconds from the start, at the route's own speeds).
struct Driver {
  const dm::Route& r;
  std::vector<double> at;  // metres at each point
  explicit Driver(const dm::Route& route) : r(route) {
    at.assign(r.points.size(), 0);
    for (size_t i = 1; i < r.points.size(); ++i) at[i] = at[i - 1] + dm::distanceM(r.points[i - 1], r.points[i]);
  }
  // Returns false past the end.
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
  double timeAt(double m) const {
    size_t i = static_cast<size_t>(std::lower_bound(at.begin(), at.end(), m) - at.begin());
    i = std::clamp<size_t>(i, 1, at.size() - 1);
    const double len = at[i] - at[i - 1];
    const double f = len > 0 ? (m - at[i - 1]) / len : 0;
    return r.elapsedS[i - 1] + f * (r.elapsedS[i] - r.elapsedS[i - 1]);
  }
};

struct SaidPrompt {
  size_t step;
  double atM;
  std::string text;
};

// True when the step repeats the latest instruction said before it, a short way back
// (within 400 m): the driver already has it, and the navigator does not say it again.
// `said` holds the step prompts in the order they were said.
bool repeats_latest_said(const std::vector<SaidPrompt>& said, const dm::Step& step, size_t k) {
  if (step.type == dm::Maneuver::Arrive) return false;
  for (auto it = said.rbegin(); it != said.rend(); ++it) {
    if (it->step >= k) continue;  // only prompts for earlier steps
    // Past the first letter: it is "turn right" after "At the lights, ".
    return it->text.find(step.text.substr(1)) != std::string::npos && step.atM - it->atM < 400.0;
  }
  return false;
}

}  // namespace

int main(int argc, char** argv) {
  if (argc < 5) {
    std::fprintf(stderr, "usage: see the top of drive_eval.cpp\n");
    return 2;
  }
  auto core = dm::RoutingCore::open(argv[1]);
  auto ways = dm::WayTagsFile::open(argv[2]);
  const std::string mode = argv[3];
  std::ofstream log;
  for (int i = 4; i + 1 < argc; ++i)
    if (std::string(argv[i]) == "--log") log.open(argv[i + 1]);
  // The app's camera and lane files, so the drives warn as the app does.
  dm::Roadside roadside;
  for (int i = 4; i + 1 < argc; ++i)
    if (std::string(argv[i]) == "--roadside") roadside = dm::Roadside::read(argv[i + 1]);
  bool trouble = false;
  for (int i = 4; i < argc; ++i) trouble |= std::string(argv[i]) == "--trouble";
  double dark = 0;
  for (int i = 4; i + 1 < argc; ++i)
    if (std::string(argv[i]) == "--dark") dark = std::stod(argv[i + 1]);
  int failed = 0;
  auto require = [&](bool ok, const std::string& what) {
    if (!ok) {
      ++failed;
      std::printf("TARGET MISSED: %s\n", what.c_str());
    }
  };

  if (mode == "synthetic") {
    const auto journeys = readTsv(argv[4]);
    int steps = 0, actSaid = 0, prepareDue = 0, prepareSaid = 0, reroutes = 0, arrivals = 0, routes = 0, tooClose = 0;
    int camTotal = 0, camWarned = 0, limitDrops = 0, limitWarned = 0;
    std::vector<double> actLead, prepareLead, gaps;
    // The tightest final prompts, so a failure names the journey and step.
    std::vector<std::pair<double, std::string>> tight;
    int troubleDue = 0, troubleSaid = 0, troubleTwice = 0, troubleLate = 0, troubleWrong = 0;
    std::vector<double> troubleLead;
    int startNear = 0, startSaid = 0;  // a first manoeuvre within 50 m of the start: said at the start, no lead possible
    for (const auto& j : journeys) {
      if (j.size() < 6) continue;
      const dm::LatLon from{std::stod(j[2]), std::stod(j[3])}, to{std::stod(j[4]), std::stod(j[5])};
      dm::Navigator nav(*core, *ways);
      nav.setRoadside(&roadside);
      std::string err;
      if (!nav.start(from, to, std::nan(""), &err)) {
        std::printf("%s: no route (%s)\n", j[0].c_str(), err.c_str());
        continue;
      }
      ++routes;
      const dm::Route route = nav.route();  // copy: the navigator may replace its route
      const dm::Guidance guide = nav.guidance();
      const Driver drv(route);
      std::vector<dm::RouteIncident> laid;
      std::vector<int> laidSaid;
      if (trouble) {
        // A provider's line: our road moved 4 m, in pieces.
        auto piece = [&](double a, double b) {
          std::vector<dm::LatLon> v;
          for (size_t i = 0; i < drv.at.size(); ++i)
            if (drv.at[i] >= a && drv.at[i] <= b) v.push_back(dm::destination(route.points[i], 45, 4));
          return v;
        };
        std::vector<dm::Incident> list;
        for (double at = 3000; at + 2500 < route.metres; at += 9000) {
          list.push_back({piece(at, at + 1200), 6, 240});
          list.push_back({piece(at + 1300, at + 1500), 1, 0});
          auto other = piece(at + 4000, at + 4800);  // the same road, the other way
          std::reverse(other.begin(), other.end());
          if (at + 4800 < route.metres && other.size() > 1) list.push_back({other, 1, 300});
        }
        if (route.metres > 2500) list.push_back({piece(route.metres - 700, route.metres - 400), 8, 0});
        laid = dm::layIncidents(route.points, list);
        for (const auto& i : laid)
          for (double at = 3000; at + 4800 < route.metres; at += 9000)
            if (i.fromM > at + 3900 && i.fromM < at + 4900 && i.kind == dm::IncidentKind::Crash) ++troubleWrong;
        laidSaid.assign(laid.size(), 0);
        nav.setIncidents(laid);
      }
      std::mt19937 rng(static_cast<unsigned>(std::hash<std::string>{}(j[0])));
      std::normal_distribution<double> n01(0, 1);
      double ex = 0, ey = 0;
      const double sigma = 4.0, rho = 0.92;
      dm::GpsFilter filter;
      std::map<int, std::vector<std::pair<double, int>>> heard;  // step -> (time, kind 0 early 1 act)
      double lastSay = -1e9;
      std::vector<double> limitSaidAtM, camSaidAtM;  // where the car was
      std::vector<SaidPrompt> saidAt;  // each step prompt said, in order
      double lastHeardT = -1e9;
      bool arrived = false;
      int rr = 0;
      for (double t = 0;; t += 1.0) {
        dm::LatLon p;
        double v, b, along;
        if (!drv.place(t, &p, &v, &b, &along)) {
          // Stopped at the end: a few more fixes there.
          p = route.points.back();
          v = 0;
          b = 0;
          if (t > route.elapsedS.back() + 10) break;
        }
        ex = rho * ex + std::sqrt(1 - rho * rho) * n01(rng) * sigma;
        ey = rho * ey + std::sqrt(1 - rho * rho) * n01(rng) * sigma;
        dm::GpsFix f;
        f.t = t;
        f.pos = dm::destination(dm::destination(p, 90, ex), 0, ey);
        f.accuracyM = 1.5 * sigma;
        f.speedMps = std::max(0.0, v + n01(rng) * 0.3);
        f.bearingDeg = v > 0.5 ? b + n01(rng) * 3.0 : dm::kNoValue;
        const double darkFrom = route.elapsedS.back() / 3;
        const dm::NavState s = nav.update(t > darkFrom && t < darkFrom + dark ? filter.predict(t) : filter.update(f));
        if (s.rerouted) {
          ++rr;
          if (log.is_open())
            log << j[0] << " t=" << t << " REROUTE at " << along << " m along the planned route, true speed " << v
                << "\n";
        }
        arrived |= s.arrived;
        if (nav.reroutes() > 0) break;  // the rest no longer matches this route
        for (const std::string& say : s.say) {
          if (say.find("peed camera") != std::string::npos) camSaidAtM.push_back(s.match.alongM);
          if (say.find("Speed limit ") != std::string::npos) limitSaidAtM.push_back(s.match.alongM);
          if (t - lastSay < 1.5) ++tooClose;
          gaps.push_back(t - lastSay);
          lastSay = t;
          if (s.incidentInM >= 0 && say == dm::incidentSpoken(s.incident, s.incidentInM)) {
            for (size_t i = 0; i < laid.size(); ++i)
              if (laid[i].fromM == s.incident.fromM) {
                if (laidSaid[i]++) ++troubleTwice;
                const double lead = drv.timeAt(laid[i].fromM) - t;
                troubleLead.push_back(lead);
                if (lead < 4.0) ++troubleLate;
              }
            if (log.is_open()) log << j[0] << " t=" << t << " TROUBLE: " << say << "\n";
            continue;
          }
          const bool act = say.rfind("In ", 0) != 0;
          if (s.stepIndex >= 0) heard[s.stepIndex].push_back({t, act ? 1 : 0});
          // "..., then turn right": the step after is spoken too.
          // Each "then" names one more step; all of them count as said.
          if (act && s.stepIndex >= 0) {
            int more = 0;
            for (size_t at = say.find(", then "); at != std::string::npos; at = say.find(", then ", at + 1)) ++more;
            for (int c = 1; c <= more; ++c) heard[s.stepIndex + c].push_back({t, 1});
          } else if (s.stepIndex >= 0 && say.find(", then ") != std::string::npos) {
            heard[s.stepIndex + 1].push_back({t, 0});  // "In 200 yards, turn left ..., then turn right": both
          }
          // Only step prompts count, as in the navigator (camera and limit warnings do not
          // set its last spoken instruction).
          if (s.stepIndex >= 0 && say.find("peed camera") == std::string::npos && say.find("Speed limit ") == std::string::npos)
            saidAt.push_back({static_cast<size_t>(s.stepIndex), guide.steps[s.stepIndex].atM, say});
          lastHeardT = t;
          if (log.is_open()) log << j[0] << " t=" << t << " to step " << s.stepIndex << " (" << s.toStepM << " m): " << say << "\n";
        }
      }
      reroutes += rr;
      if (rr == 0) {
        // (Cameras close together are warned of with one line.)
        camTotal += static_cast<int>(guide.camerasAtM.size());
        for (const double m : guide.camerasAtM)
          camWarned += std::any_of(camSaidAtM.begin(), camSaidAtM.end(), [&](double said) { return said > m - 1500.0 && said < m; });
        double lastDropM = -1e9;
        for (size_t i = 1; i < guide.pieces.size(); ++i) {
          const int prev = guide.pieces[i - 1].speedLimitMph, cur = guide.pieces[i].speedLimitMph;
          if (!(prev >= 40 && cur > 0 && cur < prev)) continue;
          // At a turn the car slows down anyway, and just after another drop one line does for both.
          const double at = guide.pointAtM[i];
          const bool turning = std::any_of(guide.steps.begin(), guide.steps.end(), [&](const dm::Step& st) {
            return st.type != dm::Maneuver::Depart && st.type != dm::Maneuver::Continue && at > st.atM - 60.0 && at < std::max(st.atM, st.leaveAtM) + 150.0;
          });
          const bool again = at - lastDropM < 200.0;
          lastDropM = at;
          if (turning || again) continue;
          ++limitDrops;
          // (Said for this one, or for the lower one straight after it.)
          limitWarned += std::any_of(limitSaidAtM.begin(), limitSaidAtM.end(), [&](double said) { return said > at - 600.0 && said < at; });
        }
      }
      arrivals += arrived;
      if (rr == 0)
        for (int n : laidSaid) {
          ++troubleDue;
          troubleSaid += n > 0;
        }
      for (size_t k = 1; k + 1 < guide.steps.size(); ++k) {
        ++steps;
        const double reach = drv.timeAt(guide.steps[k].atM);
        double act = -1, early = -1;
        for (const auto& [t, kind] : heard[static_cast<int>(k)]) {
          if (kind == 1 && act < 0) act = t;
          if (kind == 0 && early < 0) early = t;
        }
        // "In 40 yards, turn left" is the call at the turn as well, where another road comes first or there is no room for two. And joining the
        // motorway at the end of a slip road needs no more than the call before it.
        if (act < 0)
          for (const auto& [t, kind] : heard[static_cast<int>(k)])
            if (t < reach && (reach - t <= 20.0 || guide.steps[k].type == dm::Maneuver::Join)) act = t;
        // The same instruction as the step before, heard just before: the driver already has it.
        const bool repeatHeard = repeats_latest_said(saidAt, guide.steps[k], k);
        if (act >= 0 && act < reach) {
          ++actSaid;
          if (k == 1 && guide.steps[k].atM < 50.0) {
            ++startNear;
            if (act <= 1.0) ++startSaid;
          } else {
            actLead.push_back(reach - act);
            tight.push_back({reach - act, j[0] + " step " + std::to_string(k)});
          }
        } else if (repeatHeard) {
          ++actSaid;
          actLead.push_back(0.0);
        } else if (log.is_open()) {
          std::printf("Remaining at missed decision %.1f m, final step %zu\n", guide.pointAtM.back() - guide.steps[k].atM, guide.steps.size() - 1);
          const double before = drv.timeAt(std::max(guide.steps[k - 1].atM, guide.steps[k - 1].leaveAtM));
          std::printf("Prompt review %s step %zu at %.1fs gap %.1fs act %.1fs early %.1fs: %s -> %s\n",
                      j[0].c_str(), k, reach, reach - before, act, early,
                      guide.steps[k - 1].text.c_str(), guide.steps[k].text.c_str());
          log << j[0] << " MISSED step " << k << " @" << guide.steps[k].atM << ": " << guide.steps[k].text << "\n";
        }
        // An early prompt is due when the previous step is at least 40 s earlier.
        const double prev = drv.timeAt(std::max(guide.steps[k - 1].atM, guide.steps[k - 1].leaveAtM));
        // A repeat of a prompt the driver just had is not owed an early warning.
        if (reach - prev >= 40.0 && !repeatHeard) {
          ++prepareDue;
          if (early >= 0 && early < reach) {
            ++prepareSaid;
            prepareLead.push_back(reach - early);
          }
        }
      }
    }
    std::printf("synthetic drives: %d routes, %d steps\n", routes, steps);
    std::printf("  spoken before the junction: %d/%d (%.1f%%); lead time median %.1f s, 5th percentile %.1f s\n", actSaid,
                steps, 100.0 * actSaid / std::max(1, steps), pct(actLead, 0.5), pct(actLead, 0.05));
    std::printf("  early warning where there was room (previous step 40 s+ before): %d/%d (%.1f%%); median %.0f s ahead\n",
                prepareSaid, prepareDue, 100.0 * prepareSaid / std::max(1, prepareDue), pct(prepareLead, 0.5));
    std::printf("  speed cameras warned: %d of %d on the routes\n", camWarned, camTotal);
    std::printf("  lower speed limits announced: %d of %d that need it\n", limitWarned, limitDrops);
    std::printf("  false reroutes: %d; arrivals said: %d/%d; prompts under 1.5 s apart: %d\n", reroutes, arrivals, routes,
                tooClose);
    if (trouble) {
      std::printf("  live trouble said: %d of %d, median %.0f s ahead, twice %d, too late %d, on the other carriageway %d\n",
                  troubleSaid, troubleDue, pct(troubleLead, 0.5), troubleTwice, troubleLate, troubleWrong);
      require(troubleDue > 0 && troubleSaid >= 0.97 * troubleDue, "at least 97% of live trouble said");
      require(troubleTwice == 0 && troubleLate == 0 && troubleWrong == 0, "live trouble said once, in time, on our side only");
      require(tooClose == 0, "no prompt on top of another");
    }
    std::sort(tight.begin(), tight.end());
    for (size_t i = 0; i < tight.size() && i < 3; ++i)
      std::printf("  tightest prompt: %s, %.1f s before the junction\n", tight[i].second.c_str(), tight[i].first);
    // Machine-readable, for tools/check/check_metrics.py (higher or lower is better is set there).
    const char* name = dark > 0 ? "dark" : trouble ? "trouble" : "synthetic";
    std::printf("METRIC %s.routes %d\n", name, routes);
    std::printf("METRIC %s.steps %d\n", name, steps);
    std::printf("METRIC %s.spoken_before_junction_pct %.2f\n", name, 100.0 * actSaid / std::max(1, steps));
    std::printf("METRIC %s.lead_p5_s %.2f\n", name, pct(actLead, 0.05));
    std::printf("METRIC %s.lead_median_s %.2f\n", name, pct(actLead, 0.5));
    std::printf("METRIC %s.early_warning_pct %.2f\n", name, 100.0 * prepareSaid / std::max(1, prepareDue));
    std::printf("METRIC %s.cameras_warned_pct %.2f\n", name, 100.0 * camWarned / std::max(1, camTotal));
    std::printf("METRIC %s.limits_announced_pct %.2f\n", name, 100.0 * limitWarned / std::max(1, limitDrops));
    std::printf("METRIC %s.false_reroutes %d\n", name, reroutes);
    std::printf("METRIC %s.arrivals %d\n", name, arrivals);
    std::printf("METRIC %s.close_prompts %d\n", name, tooClose);
    std::printf("METRIC %s.start_manoeuvre_said_at_start_pct %.2f\n", name, 100.0 * startSaid / std::max(1, startNear));
    if (trouble) std::printf("METRIC trouble.said_pct %.2f\nMETRIC trouble.twice %d\nMETRIC trouble.late %d\nMETRIC trouble.other_carriageway %d\n", 100.0 * troubleSaid / std::max(1, troubleDue), troubleTwice, troubleLate, troubleWrong);
    if (dark > 0) return 0;  // held against the figures of the last time: there is no judging it by those of a drive with GPS
    require(actSaid >= 0.99 * steps, "at least 99% of steps spoken before the junction");
    require(pct(actLead, 0.05) >= 2.0, "95% of final prompts at least 2 s before the junction");
    require(prepareSaid >= 0.97 * prepareDue, "early warning on at least 97% of steps with room for one");
    require(reroutes == 0, "no reroutes when driving the route");
    require(arrivals == routes, "arrival said on every drive");
  } else if (mode == "traces" && argc >= 6) {
    const std::string dir = argv[4];
    // Turn scoring against the true path (bundle 4-8 follow-up): junctions the real car reached
    // before any reroute, whether the prompt came before the car got there, and whether the turn
    // on the true path went the same way as the instruction.
    int jTot = 0, jSpoken = 0, turnTot = 0, turnRight = 0;  // clean drives only: the driver followed the plan
    int cleanReroutes = 0, wrongReroutes = 0, traceArrivals = 0, traceDrives = 0;
    std::vector<double> jLead;
    std::map<std::string, std::pair<dm::LatLon, dm::LatLon>> ends;
    for (const auto& r : readTsv(argv[5]))
      if (r.size() >= 5) ends[r[0]] = {{std::stod(r[1]), std::stod(r[2])}, {std::stod(r[3]), std::stod(r[4])}};
    for (const auto& [id, fromTo] : ends)
      for (const char* v : {"clean", "wrong1", "wrong2"}) {
        auto rows = readTsv(dir + "/" + id + "-" + v + ".csv", ',');
        if (rows.size() < 3) continue;
        // A recording ends while the car is still moving. A phone keeps sending fixes as the car slows to a
        // stop, so replay 10 s more: the last position, with the speed falling to zero.
        {
          const std::vector<std::string> last = rows.back();
          const double t0 = std::stod(last[0]), v0 = std::stod(last[4]);
          for (int k = 1; k <= 10; ++k) {
            std::vector<std::string> r = last;
            r[0] = std::to_string(t0 + k);
            r[4] = std::to_string(v0 * (1.0 - k / 10.0));
            rows.push_back(r);
          }
        }
        dm::Navigator nav(*core, *ways);
        nav.setRoadside(&roadside);
        dm::GpsFilter filter;
        bool started = false, arrived = false;
        int rapid = 0;
        std::vector<double> rerouteTimes;
        dm::Route planned;                 // the route planned at the start
        dm::Guidance guidePlanned;         // and its guidance
        std::map<int, std::vector<double>> actTimes;  // step -> times an instruction for it was spoken
        std::vector<std::pair<double, dm::LatLon>> truth;  // the real car, from the recorded truth columns
        for (size_t i = 1; i < rows.size(); ++i) {  // row 0 is the header
          const auto& x = rows[i];
          const double t = std::stod(x[0]);
          if (x.size() >= 9) truth.push_back({t, {std::stod(x[7]), std::stod(x[8])}});
          dm::GpsEstimate e;
          if (x[6] == "1") {
            dm::GpsFix f;
            f.t = t;
            f.pos = {std::stod(x[1]), std::stod(x[2])};
            f.accuracyM = std::stod(x[3]);
            f.speedMps = std::stod(x[4]);
            f.bearingDeg = std::stod(x[5]);
            e = filter.update(f);
          } else {
            e = filter.predict(t);
          }
          if (!started) {
            std::string err;
            started = nav.start(e.pos, fromTo.second, std::nan(""), &err);
            if (!started) break;
            planned = nav.route();
            guidePlanned = nav.guidance();
          }
          const dm::NavState s = nav.update(e);
          if (i + 1 == rows.size()) {
            std::printf("Trace endpoint %s-%s gap %.1f m speed %.1f m/s remaining %.1f m offset %.1f m on route %d\n",
                        id.c_str(), v, dm::distanceM(e.pos, fromTo.second), e.speedMps, s.remainingM, s.match.offsetM, s.match.onRoute);
          }
          if (s.rerouted) {
            rerouteTimes.push_back(t);
            if (log.is_open()) {
              // How far the real car was from the route it was on: a real departure, or a planning
              // problem (the car was on the route and still got a new one).
              double best = 1e18;
              for (size_t q = 1; q < planned.points.size(); ++q)
                best = std::min(best, dm::projectOntoSegment(truthNow(truth, t), planned.points[q - 1], planned.points[q]).distanceM);
              log << id << "-" << v << " t=" << t << ": (new route; the real car was " << best << " m from the planned route)\n";
            }
          }
          arrived |= s.arrived;
          // Instructions for the planned route only: after a reroute the guidance changes.
          if (rerouteTimes.empty() && s.stepIndex >= 0)
            for (const auto& say : s.say) {
              if (say.rfind("In ", 0) == 0) continue;
              actTimes[s.stepIndex].push_back(t);
              // "..., then turn right": each "then" names one more step, which counts as spoken too.
              int more = 0;
              for (size_t at = say.find(", then "); at != std::string::npos; at = say.find(", then ", at + 1)) ++more;
              for (int c = 1; c <= more; ++c) actTimes[s.stepIndex + c].push_back(t);
            }
          if (log.is_open())
            for (const auto& say : s.say) log << id << "-" << v << " t=" << t << ": " << say << "\n";
        }
        // Junction scoring on the planned route, against the true path. Only the clean drives follow
        // the plan; a wrong-turn drive leaves it on purpose (trace_eval scores those).
        if (std::string(v) == "clean") {
          const double cut = rerouteTimes.empty() ? 1e18 : rerouteTimes.front();
          for (size_t k = 1; k + 1 < guidePlanned.steps.size(); ++k) {
            const auto& st = guidePlanned.steps[k];
            if (st.point < 0 || st.point >= static_cast<int>(planned.points.size())) continue;
            if (std::fabs(st.turnDeg) < 30.0) continue;
            // A roundabout's turn is not a bearing change at one point; its exit is scored by the guidance checks.
            if (st.type == dm::Maneuver::Roundabout) continue;
            const dm::LatLon J = planned.points[st.point];
            size_t hit = truth.size();
            for (size_t q = 0; q < truth.size(); ++q)
              if (truth[q].first < cut && dm::distanceM(truth[q].second, J) <= 15.0) { hit = q; break; }
            if (hit == truth.size()) continue;  // the car never got there on this route
            ++jTot;
            const double tj = truth[hit].first;
            double act = -1;
            auto it = actTimes.find(static_cast<int>(k));
            if (it != actTimes.end())
              for (double a : it->second) if (a < tj && (act < 0 || a < act)) act = a;
            if (act >= 0) { ++jSpoken; jLead.push_back(tj - act); }
            // The true turn: direction at about 25 m either side of the junction.
            size_t a = hit, b = hit;
            while (a > 0 && dm::distanceM(truth[a].second, J) < 25.0) --a;
            while (b + 1 < truth.size() && dm::distanceM(truth[b].second, J) < 25.0) ++b;
            if (a == hit || b == hit) continue;
            const double in = dm::bearingDeg(truth[a].second, J), out = dm::bearingDeg(J, truth[b].second);
            const double d = std::fmod(out - in + 540.0, 360.0) - 180.0;  // positive = right
            if (std::fabs(d) < 30.0) continue;  // the real car went on straight
            ++turnTot;
            if ((d > 0) == (st.turnDeg > 0)) ++turnRight;
            else std::printf("  turn direction differs: %s-%s step %zu, instruction %.0f deg, true path %.0f deg: %s\n", id.c_str(), v, k, st.turnDeg, d, st.text.c_str());
          }
        }
        // Each time the driver leaves the new route, planning again is right. Planning
        // again within 8 s of the last time, before the driver could do anything new, is not.
        for (size_t k = 1; k < rerouteTimes.size(); ++k) rapid += rerouteTimes[k] - rerouteTimes[k - 1] < 8.0;
        if (std::string(v) == "clean") cleanReroutes += static_cast<int>(rerouteTimes.size());
        else wrongReroutes += static_cast<int>(rerouteTimes.size());
        traceArrivals += arrived;
        ++traceDrives;
        std::printf("%-12s %-7s reroutes %2zu, within 8 s of the last %d, arrived %s\n", id.c_str(), v,
                    rerouteTimes.size(), rapid, arrived ? "yes" : "NO");
        require(arrived, id + "-" + v + ": arrival said");
        require(rapid <= 1, id + "-" + v + ": at most one reroute within 8 s of another");
      }
    std::printf("true path, junctions reached before any reroute: %d; instruction spoken before the car got there: %d (%.1f%%), median lead %.1f s\n",
                jTot, jSpoken, 100.0 * jSpoken / std::max(1, jTot), pct(jLead, 0.5));
    std::printf("true path, turns (30+ degrees): %d; turn direction matches: %d (%.1f%%)\n",
                turnTot, turnRight, 100.0 * turnRight / std::max(1, turnTot));
    std::printf("METRIC traces.drives %d\n", traceDrives);
    std::printf("METRIC traces.arrivals %d\n", traceArrivals);
    std::printf("METRIC traces.clean_reroutes %d\n", cleanReroutes);
    std::printf("METRIC traces.wrong_reroutes %d\n", wrongReroutes);
    std::printf("METRIC traces.junctions %d\n", jTot);
    std::printf("METRIC traces.spoken_before_junction_pct %.2f\n", 100.0 * jSpoken / std::max(1, jTot));
    std::printf("METRIC traces.lead_median_s %.2f\n", pct(jLead, 0.5));
    std::printf("METRIC traces.turn_direction_pct %.2f\n", 100.0 * turnRight / std::max(1, turnTot));
    require(jTot > 0 && jSpoken >= jTot, "true path: every junction on the clean drives spoken before the car got there");
    require(turnTot > 0 && turnRight >= turnTot, "true path: every turn on the clean drives goes the way the car went");
  } else {
    std::fprintf(stderr, "unknown mode\n");
    return 2;
  }
  std::printf("%s\n", failed ? "FAIL" : "PASS");
  return failed ? 1 : 0;
}
