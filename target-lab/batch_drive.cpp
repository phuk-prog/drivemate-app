// batch_drive CORE WAYS ROADSIDE SEED OUT.jsonl [DRIVES 1-4]
//
// One small batch of new, random UK drives with the app's own engine: one local, one regional, one national, one long.
// Never more than four, so many batches can run side by side as separate processes that share nothing.
// Each drive has one of four conditions, which change with the seed: clean, a missed turn, 20 s without GPS, a poor GPS.
// It judges nothing: it writes down what the engine planned, said and did, and how long that took. judge.py and score.py judge.
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <random>
#include <string>
#include <vector>

#include "dm/gps_filter.hpp"
#include "dm/guidance.hpp"
#include "dm/navigator.hpp"
#include "dm/roadside.hpp"
#include "dm/routing_core.hpp"
#include "dm/way_tags.hpp"

using Clock = std::chrono::steady_clock;
static double msSince(Clock::time_point t) { return std::chrono::duration<double, std::milli>(Clock::now() - t).count(); }

static std::string q(const std::string& s) {
  std::string o = "\"";
  for (char c : s) {
    if (c == '"' || c == '\\') o += '\\';
    if (static_cast<unsigned char>(c) >= 0x20) o += c;
  }
  return o + "\"";
}
template <class T> static std::string list(const std::vector<T>& v) {
  std::string o = "[";
  char b[40];
  for (size_t i = 0; i < v.size(); ++i) std::snprintf(b, sizeof b, "%s%.10g", i ? "," : "", double(v[i])), o += b;
  return o + "]";
}
static std::string ids(const std::vector<int64_t>& v) {
  std::string o = "[";
  for (size_t i = 0; i < v.size(); ++i) o += (i ? "," : "") + std::to_string(v[i]);
  return o + "]";
}

static std::string routeJson(const char* kind, const dm::Route& r, const dm::Guidance& g) {
  std::string o = std::string("{\"kind\":\"") + kind + "\",\"km\":" + std::to_string(r.metres / 1000) + ",\"seconds\":" + std::to_string(r.seconds) +
                  ",\"nodes\":" + ids(r.nodeIds) + ",\"ways\":" + ids(r.ways) + ",\"at\":" + list(g.pointAtM) + ",\"points\":[";
  char b[64];
  for (size_t i = 0; i < r.points.size(); ++i) std::snprintf(b, sizeof b, "%s[%.6f,%.6f]", i ? "," : "", r.points[i].lat, r.points[i].lon), o += b;
  o += "],\"steps\":[";
  for (size_t k = 0; k < g.steps.size(); ++k) {
    const dm::Step& s = g.steps[k];
    o += std::string(k ? "," : "") + "{\"type\":" + std::to_string(int(s.type)) + ",\"point\":" + std::to_string(s.point) + ",\"at\":" + std::to_string(s.atM) +
         ",\"leave\":" + std::to_string(s.leaveAtM) + ",\"turn\":" + std::to_string(s.turnDeg) + ",\"exit\":" + std::to_string(s.roundaboutExit) + ",\"text\":" + q(s.text) + "}";
  }
  return o + "]}";
}

// The true car: a line and when it is at each point of it.
struct Truth {
  std::vector<dm::LatLon> p;
  std::vector<double> t;
  void add(dm::LatLon x, double at) { p.push_back(x), t.push_back(at); }
  dm::LatLon at(double when, double* v, double* course) const {
    size_t i = 1;
    i = std::clamp<size_t>(std::upper_bound(t.begin(), t.end(), when) - t.begin(), 1, t.size() - 1);
    while (i + 1 < p.size() && dm::distanceM(p[i - 1], p[i]) < 0.05) ++i;
    const double dt = t[i] - t[i - 1], f = dt > 0 ? std::clamp((when - t[i - 1]) / dt, 0.0, 1.0) : 1;
    *course = dm::bearingDeg(p[i - 1], p[i]);
    *v = when >= t.back() ? 0 : dt > 0 ? dm::distanceM(p[i - 1], p[i]) / dt : 0;
    return {p[i - 1].lat + (p[i].lat - p[i - 1].lat) * f, p[i - 1].lon + (p[i].lon - p[i - 1].lon) * f};
  }
};
// How far a place is from a line, and how far along it that is.
// `from`, `most`: only so many pieces from there on. A route may come back along the same road.
static double offLine(dm::LatLon c, const std::vector<dm::LatLon>& line, size_t* piece, double* frac, size_t from = 0, size_t most = ~size_t{0}) {
  double best = 1e18;
  for (size_t i = from; i + 1 < line.size() && i - from < most; ++i) {
    if (std::abs(line[i].lat - c.lat) > 0.02 && std::abs(line[i + 1].lat - c.lat) > 0.02) continue;
    const auto x = dm::projectOntoSegment(c, line[i], line[i + 1]);
    if (x.distanceM < best) best = x.distanceM, *piece = i, *frac = x.fraction;
  }
  return best;
}

int main(int argc, char** argv) {
  if (argc < 6) return std::fprintf(stderr, "batch_drive CORE WAYS ROADSIDE SEED OUT.jsonl [DRIVES 1-4]\n"), 2;
  const unsigned seed = std::strtoul(argv[4], nullptr, 10);
  const int drives = argc > 6 ? std::atoi(argv[6]) : 4;
  if (drives < 1 || drives > 4) return std::fprintf(stderr, "a batch has 1 to 4 drives: start more batches instead\n"), 2;
  auto core = dm::RoutingCore::open(argv[1]);
  auto ways = dm::WayTagsFile::open(argv[2]);
  const dm::Roadside side = dm::Roadside::read(argv[3]);
  std::ofstream out(argv[5]);
  std::mt19937 rng(seed * 2654435761u + 1);
  std::normal_distribution<double> n01(0, 1);
  const char* bands[] = {"local", "regional", "national", "long"};
  const double least[] = {1e3, 1e4, 6e4, 2.5e5}, most[] = {1e4, 6e4, 2.5e5, 6e5};
  const char* conditions[] = {"clean", "missed-turn", "gps-gap", "poor-gps"};

  for (int n = 0; n < drives; ++n) {
    const int cond = int((seed + n + seed / 4) % 4);
    dm::LatLon a, b;
    for (int k = 0; k < 2000000; ++k) {
      if (!core->roadPoint(rng() % core->segmentCount(), &a) || !core->roadPoint(rng() % core->segmentCount(), &b)) continue;
      const double d = dm::distanceM(a, b);
      if (d >= least[n] && d < most[n]) break;
    }
    const std::string id = std::to_string(seed) + "-" + bands[n] + "-" + conditions[cond];
    const std::string head = "{\"id\":" + q(id) + ",\"seed\":" + std::to_string(seed) + ",\"band\":\"" + bands[n] + "\",\"condition\":\"" + conditions[cond] + "\"";
    char from[120];
    std::snprintf(from, sizeof from, ",\"from\":[%.6f,%.6f],\"to\":[%.6f,%.6f]", a.lat, a.lon, b.lat, b.lon);
    try {
      dm::RouteOptions o;
      auto t0 = Clock::now();
      dm::Route r = core->routes(a, b, o).front();
      const double planMs = msSince(t0);
      o.wanted = 3;
      t0 = Clock::now();
      const auto three = core->routes(a, b, o);
      const double altMs = msSince(t0);
      o.wanted = 1;
      std::vector<std::string> routes;
      for (size_t k = 1; k < three.size(); ++k) routes.push_back(routeJson("alternative", three[k], dm::buildGuidance(three[k], *ways, b, nullptr, &side)));
      // A stop put in and taken out again.
      double addMs = -1, removeMs = -1;
      {
        dm::Navigator w(*core, *ways, o);
        w.setRoadside(&side);
        w.startWith(r, b);
        std::string e;
        const dm::LatLon mid = r.points[r.points.size() / 2];
        t0 = Clock::now();
        if (w.addStop(mid, a, std::nan(""), &e)) {
          addMs = msSince(t0);
          routes.push_back(routeJson("with-stop", w.route(), w.guidance()));
          t0 = Clock::now();
          if (w.setStops({}, a, std::nan(""), &e)) removeMs = msSince(t0);
        }
      }

      dm::Navigator nav(*core, *ways, o);
      nav.setRoadside(&side);
      t0 = Clock::now();
      nav.startWith(r, b);
      const double guideMs = msSince(t0);
      routes.insert(routes.begin(), routeJson("plan", nav.route(), nav.guidance()));

      // ---- the true drive
      Truth car;
      for (size_t i = 0; i < r.points.size(); ++i) car.add(r.points[i], r.elapsedS[i]);
      double leaveT = -1, apartT = -1;
      if (cond == 1) {
        std::vector<int> js;
        for (const auto& [i, x] : r.exits)
          if (i > 1 && size_t(i) + 2 < r.points.size() && nav.guidance().pointAtM[i] > 300 && nav.guidance().pointAtM.back() - nav.guidance().pointAtM[i] > 300) js.push_back(i);
        std::sort(js.begin(), js.end());
        std::shuffle(js.begin(), js.end(), rng);
        for (size_t k = 0; k < js.size() && k < 60 && leaveT < 0; ++k)
          for (const auto& x : r.exits.at(js[k])) {
            const dm::LatLon j = r.points[js[k]];
            if (x.accessOnly || dm::bearingDiffDeg(x.bearingDeg, dm::bearingDeg(j, r.points[js[k] + 1])) < 35) continue;
            dm::RouteOptions h;
            h.headingDeg = x.bearingDeg;
            try {
              const dm::Route away = core->routes(dm::destination(j, x.bearingDeg, 20), dm::destination(j, x.bearingDeg, 4000), h).front();
              if (away.ways.front() != x.way || away.metres < 1500 || dm::distanceM(away.points.front(), j) > 35) continue;
              car.p.resize(js[k] + 1), car.t.resize(js[k] + 1);
              leaveT = car.t.back();
              for (size_t i = 0; i < away.points.size(); ++i) car.add(away.points[i], leaveT + 2 + away.elapsedS[i]);
              break;
            } catch (const dm::RoutingError&) {
            }
          }
      }
      // When the car is first 20 m from the route it was given: nobody could be surer before that.
      if (leaveT >= 0)
        for (double t = leaveT; t < car.t.back() && apartT < 0; t += 0.5) {
          double v, c, f;
          size_t k;
          if (offLine(car.at(t, &v, &c), r.points, &k, &f) > 20) apartT = t;
        }
      const double gapFrom = cond == 2 ? std::min(120.0, r.elapsedS.back() / 3) : 1e18;
      // Open sky on the clean drives; the others as in a town.
      const double sigma = cond == 3 ? 9 : 4, speedNoise = cond == 0 ? 0.1 : 0.25, courseNoise = cond == 0 ? 1.0 : 2.5;
      dm::GpsFilter filter;
      std::vector<double> filterMs, updateMs, rerouteMs, headingErr, speedErr, placeErr, rerouteAt;
      std::vector<std::string> said, newRoutes;
      std::vector<dm::LatLon> line = nav.route().points;
      double ex = 0, ey = 0, noticedT = -1, freshT = -1, arrivedT = -1, arrivedOffM = -1, endT = 0, lastV = 0;
      int falseOff = 0, falseReroute = 0, reroutes = 0, routeNo = 0;
      // Seconds on the route, and those of them it did not know it; how soon it says that the GPS is gone, and is right again after.
      int onTicks = 0, wrongTicks = 0, late = 0, swings = 0;
      double staleS = -1, rightAgainS = -1, due = -1, turnT = -1e9;
      int lastWay = 0;
      size_t passed = 0;  // the piece of the route the car is on
      bool following = cond != 1 || leaveT < 0;  // the car does what it is told
      for (double t = 0; t < 60000; t += 1) {
        endT = t;
        double v, course;
        const dm::LatLon p = car.at(t, &v, &course);
        if (t > car.t.back() + 60) break;
        ex = 0.93 * ex + std::sqrt(1 - 0.93 * 0.93) * n01(rng) * sigma;
        ey = 0.93 * ey + std::sqrt(1 - 0.93 * 0.93) * n01(rng) * sigma;
        dm::GpsFix f;
        f.t = t, f.pos = dm::destination(dm::destination(p, 90, ex), 0, ey), f.accuracyM = 1.5 * sigma;
        f.speedMps = std::max(0.0, v + speedNoise * n01(rng)), f.bearingDeg = v > 1 ? course + courseNoise * n01(rng) : dm::kNoValue;
        t0 = Clock::now();
        const bool dark = t >= gapFrom && t < gapFrom + 20;
        const dm::GpsEstimate e = dark ? filter.predict(t) : filter.update(f);
        filterMs.push_back(msSince(t0));
        if (!dark && t > 10 && v > 5 && std::abs(v - lastV) < 0.5) headingErr.push_back(dm::bearingDiffDeg(e.headingDeg, course)), speedErr.push_back(std::abs(e.speedMps - v) * 2.23694);
        lastV = v;
        size_t piece = 0;
        double frac = 0;
        const double off = offLine(p, line, &piece, &frac, passed > 2 ? passed - 2 : 0, 60);
        if (off < 15) passed = piece;
        t0 = Clock::now();
        const dm::NavState s = nav.update(e);
        const double took = msSince(t0);
        (s.rerouted ? rerouteMs : updateMs).push_back(took);
        placeErr.push_back(dm::distanceM(s.match.snapped, p));
        const double along = off < 30 && piece + 1 < nav.guidance().pointAtM.size()
                                 ? nav.guidance().pointAtM[piece] + frac * (nav.guidance().pointAtM[piece + 1] - nav.guidance().pointAtM[piece]) : -1;
        if (off < 8 && following) ++onTicks, wrongTicks += !s.match.onRoute || s.offRoute;
        if (dark && staleS < 0 && (e.coasting || e.track != dm::TrackState::Tracked)) staleS = t - gapFrom + 1;
        if (t >= gapFrom + 20 && rightAgainS < 0 && dm::distanceM(s.match.snapped, p) < 20) rightAgainS = t - gapFrom - 20;
        // The time of arrival going one way by a minute or more and back again within a minute.
        const double now = t + s.remainingS;
        if (s.rerouted || due < 0) due = now, lastWay = 0;
        if (std::abs(now - due) >= 60) {
          const int w = now > due ? 1 : -1;
          if (lastWay == -w && t - turnT <= 60) ++swings;
          lastWay = w, turnT = t, due = now;
        }
        if (off < 8 && following) falseOff += s.offRoute, falseReroute += s.rerouted;
        if (leaveT >= 0 && t > leaveT && noticedT < 0 && (s.offRoute || s.rerouted)) noticedT = t;
        for (const std::string& x : s.say) {
          const auto c = nav.cueOf(x);
          // Said when its junction is already 15 m behind. (A roundabout's line may still hold on the way round.)
          if (!s.rerouted && c.step >= 0 && along >= 0 && size_t(c.step) < nav.guidance().steps.size()) {
            const dm::Step& st = nav.guidance().steps[c.step];
            if (along > std::max(st.atM, st.leaveAtM) + 15) ++late;
          }
          char m[96];
          std::snprintf(m, sizeof m, "[%.0f,%d,%d,%.0f,", t, routeNo, c.step, s.toStepM);
          said.push_back(m + q(x) + "]");
        }
        if (s.rerouted) {
          ++reroutes, ++routeNo, rerouteAt.push_back(t);
          if (leaveT >= 0 && t > leaveT && freshT < 0) freshT = t;
          line = nav.route().points;
          newRoutes.push_back(routeJson("reroute", nav.route(), nav.guidance()));
          // From here on the driver follows the new route, from where the car truly is.
          offLine(p, line, &piece, &frac, 0, 60);
          passed = piece;
          const dm::Route& w = nav.route();
          Truth next;
          next.add(p, t);
          double base = w.elapsedS[piece] + frac * (w.elapsedS[piece + 1] - w.elapsedS[piece]);
          for (size_t i = piece + 1; i < w.points.size(); ++i) next.add(w.points[i], t + std::max(0.5, w.elapsedS[i] - base));
          if (next.p.size() > 1) car = next;
          following = true;
        }
        if (s.arrived && arrivedT < 0) arrivedT = t, arrivedOffM = dm::distanceM(p, line.back());
        if (s.arrived) break;
      }
      out << head << from << ",\"planMs\":" << planMs << ",\"altMs\":" << altMs << ",\"alternatives\":" << three.size() - 1 << ",\"addStopMs\":" << addMs << ",\"removeStopMs\":" << removeMs
          << ",\"guidanceMs\":" << guideMs << ",\"filterMs\":" << list(filterMs) << ",\"updateMs\":" << list(updateMs) << ",\"rerouteMs\":" << list(rerouteMs)
          << ",\"headingErr\":" << list(headingErr) << ",\"speedErr\":" << list(speedErr) << ",\"placeErr\":" << list(placeErr) << ",\"leftAt\":" << leaveT << ",\"apartAt\":" << apartT
          << ",\"noticedAt\":" << noticedT << ",\"newRouteAt\":" << freshT << ",\"arrivedAt\":" << arrivedT << ",\"arrivedOffM\":" << arrivedOffM << ",\"endAt\":" << endT
          << ",\"falseOffRoute\":" << falseOff << ",\"falseReroutes\":" << falseReroute << ",\"reroutes\":" << reroutes << ",\"rerouteAt\":" << list(rerouteAt) << ",\"onTicks\":" << onTicks << ",\"wrongTicks\":" << wrongTicks << ",\"lateLines\":" << late << ",\"etaSwings\":" << swings
          << ",\"staleS\":" << staleS << ",\"rightAgainS\":" << rightAgainS << ",\"said\":[";
      for (size_t k = 0; k < said.size(); ++k) out << (k ? "," : "") << said[k];
      out << "],\"routes\":[";
      routes.insert(routes.end(), newRoutes.begin(), newRoutes.end());
      for (size_t k = 0; k < routes.size(); ++k) out << (k ? "," : "") << routes[k];
      out << "]}\n";
    } catch (const std::exception& e) {
      out << head << from << ",\"error\":" << q(e.what()) << "}\n";
    }
    out.flush();
  }
}
