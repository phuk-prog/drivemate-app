// track_eval CORE WAYS JOURNEYS.tsv ROADSIDE.tsv,... [--log OUT] [--only RECEIVER] [--max-km K]
//
// The arrow against the car, ten times a second as it is drawn, and the same drive again and again.
//
// Each journey is driven once with a perfect receiver and once with each of the others (kReceivers), by another driver
// in other traffic every time. Scored for each receiver:
//  - the arrow: how far from the car, whether it runs backwards, jumps, creeps while the car stands, points the wrong
//    way, or sits on another part of the route; the distance to the turn against the true one;
//  - differences: a turn said on the other drives and not on this one, in other words, or much later than usual.

#include <chrono>
#include <cstdio>
#include <map>
#include <set>

#include "dm/gps_filter.hpp"
#include "dm/map/follow.hpp"
#include "dm/navigator.hpp"
#include "sim.hpp"

namespace {

using sim::pct;

struct Receiver {
  const char* name;
  double sigma = 4, rho = 0.95;  // wandering error, and how slowly it wanders
  double accuracy = 6;           // what the phone claims
  double every = 1;              // seconds between fixes
  double late = 0.2;             // seconds from measuring to handing over
  bool stamped = true;           // the fix carries the time it was measured, not when it was handed over
  bool speed = true;             // has speed and direction
  double headingNoise = 3;
  double side = 0;               // a steady push to one side
  double reflections = 0;        // the share of time spent on a reflection 20 to 45 m off
  bool driftsStanding = false;   // walks about while the car stands, with a speed and any direction
  double gaps = 0;               // outages in an hour, 8 to 40 s each
  double speedLag = 0;           // speed and direction are this many seconds old
  bool rounded = false;          // positions to 4 decimals (11 m)
};

const Receiver kReceivers[] = {
    {.name = "perfect", .sigma = 0.01, .accuracy = 3, .late = 0, .headingNoise = 0},
    {.name = "good", .sigma = 2.5, .accuracy = 4},
    {.name = "usual", .sigma = 4, .accuracy = 6, .late = 0.6},
    {.name = "cheap", .sigma = 8, .accuracy = 12, .late = 1.0, .headingNoise = 8},
    {.name = "late-2s", .sigma = 4, .accuracy = 6, .late = 2.0},
    {.name = "stale-clock", .sigma = 4, .accuracy = 6, .late = 1.2, .stamped = false},
    {.name = "every-2s", .sigma = 4, .accuracy = 6, .every = 2},
    {.name = "every-5s", .sigma = 4, .accuracy = 6, .every = 5},
    {.name = "no-speed", .sigma = 4, .accuracy = 6, .speed = false},
    {.name = "old-speed", .sigma = 4, .accuracy = 6, .speedLag = 2},
    {.name = "pushed-15m", .sigma = 3, .accuracy = 5, .side = 15},
    {.name = "wanders", .sigma = 10, .rho = 0.985, .accuracy = 8},
    {.name = "reflections", .sigma = 4, .accuracy = 8, .reflections = 0.12},
    {.name = "restless", .sigma = 4, .accuracy = 8, .driftsStanding = true},
    {.name = "gaps", .sigma = 4, .accuracy = 6, .gaps = 20},
    {.name = "coarse", .sigma = 2, .accuracy = 10, .rounded = true},
};
const bool kOld = std::getenv("OLD_TICK") != nullptr;  // as before: by the age of the fix
const bool kSay = std::getenv("SAY") != nullptr;           // print what is said
constexpr size_t kCount = sizeof kReceivers / sizeof kReceivers[0];

struct Score {
  int drives = 0, arrived = 0, falseRoutes = 0, back = 0, jumps = 0, creeps = 0, wrongWay = 0, astray = 0, turns = 0, silent = 0, otherWords = 0, hurried = 0,
      worse = 0;
  double miles = 0, seconds = 0, offRoute = 0, froze = 0;
  std::vector<float> error, ahead, turnError, speedError;
  std::vector<double> lead;
};

struct Heard {
  bool blind = false;   // told with no GPS: "No GPS signal. Next, turn left onto ..."
  std::string words;    // the last instruction for the turn, without what follows ", then"
  double first = -1, last = -1;  // seconds before the turn
};

std::string plain(std::string s) {
  if (const size_t k = s.find(". Speed limit "); k != std::string::npos) s.resize(k);
  if (const size_t k = s.find(", then "); k != std::string::npos) s.resize(k);
  for (const char* lights : {"At the lights, ", "at the lights, "})
    if (s.rfind(lights, 0) == 0) s = s.substr(std::string(lights).size());
  if (!s.empty()) s[0] = static_cast<char>(std::tolower(static_cast<unsigned char>(s[0])));
  // The lanes come with whichever prompt is first: not a difference of the turn.
  if (s.rfind("use the ", 0) == 0) return "";
  return s;
}

using Log = std::vector<std::string>;

std::map<int, Heard> drive(const sim::World& w, const sim::Trip& trip, size_t which, Score& sc, Log& log) {
  const Receiver& rx = kReceivers[which];
  std::map<int, Heard> heard;
  std::mt19937 rng(static_cast<unsigned>(std::hash<std::string>{}(trip.id) * 31 + which));
  std::normal_distribution<double> n01(0, 1);
  std::uniform_real_distribution<double> u01(0, 1);
  dm::Navigator nav(w.core, w.ways);
  nav.setRoadside(&w.side);
  std::string why;
  if (!nav.start(trip.from, trip.to, std::nan(""), &why)) return heard;
  const dm::Route route = nav.route();
  const dm::Guidance g = nav.guidance();
  const sim::Path path = sim::pathOf(route, w.ways, trip.to, &w.side);
  if (path.length() < 1500) return heard;
  ++sc.drives;
  sc.miles += path.length() / 1609.344;
  dm::map::FollowCamera follow;
  follow.setRoute(route.points);
  dm::GpsFilter filter;

  const double pace = which == 0 ? 1 : std::exp(0.12 * n01(rng));
  double along = 0, v = 0, t = 0, standFor = 0, nextStop = which == 0 ? 1e18 : 600 + 3000 * u01(rng);
  double ex = 0, ey = 0, dE = 0, dN = 0, nextFix = 0, gapUntil = -1, bounceUntil = -1, bounceDir = 0, bounceM = 0, lastFixT = -1, nextTick = 1 + u01(rng), cameT = -1;
  std::vector<std::pair<double, dm::GpsFix>> way;  // handed over at
  std::vector<std::pair<double, double>> motion;   // speed and heading, each 0.1 s
  dm::NavState s;
  dm::LatLon drawnBefore{};
  double drawnAlong = -1, furthest = 0, standAlong = -1, carSince = 0, turnedFor = 0, strayFor = 0;
  bool seen = false, creptSaid = false;
  double endT = -1;
  size_t passed = 1;
  auto note = [&](const std::string& what) {
    const dm::LatLon p = path.point(along);
    char b[160];
    std::snprintf(b, sizeof b, "%s %s t=%.0f @%.0f %.5f,%.5f v=%.0f ", rx.name, trip.id.c_str(), t, along, p.lat, p.lon, v);
    log.push_back(b + what);
  };
  constexpr double kDt = 0.1;
  const double limit = path.length() / 2 + 7200;
  for (long tick = 0; t < limit; ++tick, t = static_cast<double>(tick) * kDt) {
    // ---- the car
    double target = path.mps(along + v / 2) * pace;
    if (standFor > 0) standFor -= kDt, target = 0;
    if (along >= nextStop && v > 1) standFor = 8 + 50 * u01(rng), nextStop = along + 800 + 4000 * u01(rng);
    const double toEnd = path.length() - along;
    if (toEnd < 60) target = std::min(target, std::max(1.0, toEnd / 5));
    if (toEnd < 0.5) target = 0;
    v = std::max(0.0, v + std::clamp(target - v, -3.0 * kDt, 1.8 * kDt));
    along = std::min(path.length(), along + v * kDt);
    const dm::LatLon line = path.point(along);
    const double heading = path.bearing(along);
    motion.emplace_back(v, heading);
    if (toEnd < 0.6 && v < 0.05) {
      if (endT < 0) endT = t;
      if (t > endT + 20) break;
    }
    // ---- the receiver
    if (rx.gaps > 0 && t > gapUntil + 20 && u01(rng) < rx.gaps / 3600 * kDt) gapUntil = t + 8 + 32 * u01(rng);
    if (t >= nextFix) {
      nextFix += rx.every;
      ex = rx.rho * ex + std::sqrt(1 - rx.rho * rx.rho) * n01(rng) * rx.sigma;
      ey = rx.rho * ey + std::sqrt(1 - rx.rho * rx.rho) * n01(rng) * rx.sigma;
      if (rx.driftsStanding && v < 0.3) {
        dE += n01(rng) * 1.5, dN += n01(rng) * 1.5;
        const double far = std::hypot(dE, dN);
        if (far > 18) dE *= 18 / far, dN *= 18 / far;
      } else {
        dE *= 0.7, dN *= 0.7;
      }
      if (rx.reflections > 0 && t > bounceUntil && u01(rng) < rx.reflections / 6) bounceUntil = t + 3 + 6 * u01(rng), bounceDir = 360 * u01(rng), bounceM = 20 + 25 * u01(rng);
      dm::GpsFix f;
      f.t = rx.stamped ? t : t + rx.late;
      const double off = which == 0 ? 0 : 2.5;
      f.pos = dm::destination(line, heading - 90, off - rx.side + 1e-3);
      f.pos = dm::destination(dm::destination(f.pos, 90, ex + dE), 0, ey + dN);
      if (t < bounceUntil) f.pos = dm::destination(f.pos, bounceDir, bounceM);
      if (rx.rounded) f.pos = {std::round(f.pos.lat * 1e4) / 1e4, std::round(f.pos.lon * 1e4) / 1e4};
      f.accuracyM = rx.accuracy;
      const auto& old = motion[motion.size() - 1 - std::min(motion.size() - 1, static_cast<size_t>(rx.speedLag / kDt))];
      if (rx.speed) {
        f.speedMps = std::max(0.0, old.first + 0.25 * n01(rng) * (which != 0));
        f.bearingDeg = old.first > 0.5 ? std::fmod(old.second + rx.headingNoise * n01(rng) + 360, 360) : dm::kNoValue;
        if (rx.driftsStanding && v < 0.3) f.speedMps = 1.4 * u01(rng), f.bearingDeg = 360 * u01(rng);
      }
      if (t >= gapUntil) way.emplace_back(t + rx.late, f);
    }
    // ---- the app, as GpsSource, DriveController and MapEngine run it
    std::vector<dm::GpsEstimate> ests;
    while (!way.empty() && way.front().first <= t + 1e-9) {
      ests.push_back(filter.update(way.front().second));
      lastFixT = way.front().second.t;
      cameT = t;
      way.erase(way.begin());
    }
    if (t >= nextTick) {
      nextTick += 1;
      if (lastFixT >= 0 && t - (kOld ? lastFixT : cameT) > 1.2) ests.push_back(filter.predict(t));
    }
    for (const auto& e : ests) {
      if (!e.valid) continue;
      const int stepWas = s.stepIndex;
      (void)stepWas;
      s = nav.update(e);
      if (s.rerouted) {
        if (!s.arrived) ++sc.falseRoutes, note("NEEDLESS new route");
        ++sc.arrived;  // not counted against arriving: the rest is another route
        return heard;
      }
      dm::map::FollowInput in;
      in.t = e.t;
      in.speedMps = e.speedMps;
      in.headingDeg = e.headingDeg;
      in.onRoute = s.match.onRoute;
      in.pos = s.match.onRoute ? s.match.snapped : e.pos;
      in.alongM = s.match.onRoute ? s.match.alongM : 0;
      follow.update(in);
      seen = true;
      if (v > 3 && !e.coasting) sc.speedError.push_back(static_cast<float>(std::fabs(e.speedMps - v)));
      if (kSay)
        for (const std::string& text : s.say) std::printf("%6.0f at %.0f drawn %.0f step %d in %.0f%s: %s\n", t, along, s.match.alongM, s.stepIndex, s.toStepM, e.coasting ? " (no GPS)" : "", text.c_str());
      for (const std::string& text : s.say) {
        if (s.stepIndex < 1 || s.arrived || (text.rfind("No GPS", 0) == 0 && text.find("Next, ") == std::string::npos) || text.rfind("You have", 0) == 0 || text.find("camera") != std::string::npos ||
            text.rfind("Speed limit", 0) == 0 || text.rfind("Head ", 0) == 0 || text.rfind("Continue on ", 0) == 0 || text.rfind("Continue for ", 0) == 0) continue;
        int more = 0;
        for (size_t p = text.find(", then "); p != std::string::npos; p = text.find(", then ", p + 1)) ++more;
        for (int c = 0; c <= more; ++c) {
          Heard& h = heard[s.stepIndex + c];
          if (h.first < 0) h.first = t;
          h.last = t;
          if (c == 0 && text.rfind("No GPS", 0) == 0) h.blind = true;
          if (c == 0 && text.rfind("In ", 0) != 0 && text.rfind("No GPS", 0) != 0)
            // The short reminder at the corner ("Turn left") is not other words, as long as it says the same turn.
            // Nor is it when there was no time for which lane to use as well: that is on the screen.
            if (const std::string p = plain(text.substr(0, text.find(". Use "))); !p.empty() && h.words.rfind(p + " ", 0) != 0 && !(h.blind && h.words.empty())) h.words = p;
        }
        // Said ahead of a junction where there is nothing to do.
        for (size_t k = static_cast<size_t>(s.stepIndex) + 1; k < std::min(g.steps.size(), static_cast<size_t>(s.stepIndex) + 3); ++k)
          if (text.rfind(g.steps[k].text, 0) == 0) {
            Heard& h = heard[static_cast<int>(k)];
            if (h.first < 0) h.first = t;
            h.last = t;
          }
      }
      if (s.arrived && sc.arrived < sc.drives) ++sc.arrived;
      // The distance on the card.
      if (s.stepIndex > 0 && s.match.onRoute && !e.coasting && !s.arrived && t > 12) {
        const double truly = g.steps[static_cast<size_t>(s.stepIndex)].atM - along;
        if (truly > 0 && truly < 800) sc.turnError.push_back(static_cast<float>(s.toStepM - truly));
      }
    }
    while (passed + 1 < g.steps.size() && g.steps[passed].atM <= along) {
      if (auto h = heard.find(static_cast<int>(passed)); h != heard.end()) h->second.first = t - h->second.first, h->second.last = t - h->second.last;
      ++passed;
    }
    if (!seen || t < 12 || endT >= 0) continue;
    // ---- what is drawn
    const dm::map::FollowPose p = follow.frame(t);
    const dm::LatLon where = p.pos;
    const bool dark = t < gapUntil + 3;
    sc.seconds += kDt;
    if (s.match.onRoute && tick % 5 == 0) {
      sc.error.push_back(static_cast<float>(dm::distanceM(where, line)));
      sc.ahead.push_back(static_cast<float>(p.alongM - along));
    }
    if (!s.match.onRoute) sc.offRoute += kDt;
    if (!drawnBefore.lat) drawnBefore = where, drawnAlong = p.alongM, furthest = p.alongM;
    if (s.match.onRoute) {
      // Backwards: more than 4 m from the furthest it had been.
      if (p.alongM > furthest) {
        furthest = p.alongM;
        turnedFor = 0;
      } else if (furthest - p.alongM > 4 && turnedFor == 0) {
        turnedFor = 1;
        if (!dark) ++sc.back, note("BACKWARDS " + std::to_string(furthest - p.alongM).substr(0, 4) + " m");
      }
      if (turnedFor > 0 && furthest - p.alongM > 40) furthest = p.alongM;  // it has moved for good
      if (dm::distanceM(where, drawnBefore) > v * kDt + 12) {
        if (!dark) ++sc.jumps, note("JUMP " + std::to_string(static_cast<int>(dm::distanceM(where, drawnBefore))) + " m");
      }
      // On another part of the route.
      strayFor = std::fabs(p.alongM - along) > 60 && !dark ? strayFor + kDt : 0;
      if (std::fabs(strayFor - 3) < kDt / 2) ++sc.astray, note("ASTRAY by " + std::to_string(static_cast<int>(p.alongM - along)) + " m");
      // Pointing the wrong way, away from corners.
      bool corner = false;
      for (double x = -40; x <= 40; x += 10) corner |= dm::bearingDiffDeg(path.bearing(std::clamp(along + x, 0.0, path.length())), heading) > 25;
      carSince = !corner && v > 3 && !dark && dm::bearingDiffDeg(p.headingDeg, heading) > 45 ? carSince + kDt : 0;
      if (std::fabs(carSince - 1) < kDt / 2) ++sc.wrongWay, note("WRONG WAY arrow by " + std::to_string(static_cast<int>(dm::bearingDiffDeg(p.headingDeg, heading))));
      // Creeping while the car stands.
      if (v < 0.05) {
        if (standAlong < 0 && standFor > 0) standAlong = -2 + 0;  // let the last prediction run out first
        if (standAlong > -1e6 && standAlong < 0) standAlong -= kDt;
        if (standAlong < -5) standAlong = p.alongM, creptSaid = false;
        if (standAlong > 0 && std::fabs(p.alongM - standAlong) > 10 && !creptSaid && !dark) ++sc.creeps, creptSaid = true, note("CREEPS " + std::to_string(static_cast<int>(p.alongM - standAlong)) + " m while standing");
      } else {
        standAlong = -1;
      }
      // Standing while the car drives.
      if (v > 5 && !dark && std::fabs(p.alongM - drawnAlong) < 0.02) sc.froze += kDt;
    }
    drawnBefore = where;
    drawnAlong = p.alongM;
  }
  return heard;
}

}  // namespace

int main(int argc, char** argv) {
  if (argc < 5) return std::fprintf(stderr, "usage: see the top of track_eval.cpp\n"), 2;
  const auto core = dm::RoutingCore::open(argv[1]);
  const auto ways = dm::WayTagsFile::open(argv[2]);
  const dm::Roadside side = dm::Roadside::read(argv[4]);
  std::string only;
  std::ofstream out;
  double maxKm = 1e9;
  for (int i = 5; i + 1 < argc; i += 2) {
    if (std::string(argv[i]) == "--log") out.open(argv[i + 1]);
    if (std::string(argv[i]) == "--only") only = argv[i + 1];
    if (std::string(argv[i]) == "--max-km") maxKm = std::stod(argv[i + 1]);
  }
  const sim::World w{*core, *ways, side, nullptr};
  std::vector<Score> scores(kCount);
  Log log;
  for (const sim::Trip& trip : sim::readTrips(argv[3])) {
    if (dm::distanceM(trip.from, trip.to) > maxKm * 1000) continue;
    std::vector<std::map<int, Heard>> all(kCount);
    std::vector<bool> ran(kCount, false);
    for (size_t k = 0; k < kCount; ++k) {
      if (!only.empty() && only != kReceivers[k].name) continue;
      const int routes = scores[k].falseRoutes;
      all[k] = drive(w, trip, k, scores[k], log);
      ran[k] = scores[k].falseRoutes == routes;
    }
    if (!only.empty()) continue;
    // The drives against each other, turn by turn.
    std::set<int> turns;
    for (const auto& h : all)
      for (const auto& [k, x] : h) turns.insert(k);
    // (The last is the arrival.)
    if (!turns.empty()) turns.erase(std::prev(turns.end()));
    for (int k : turns) {
      std::map<std::string, int> words;
      std::vector<double> firsts;
      int said = 0, drives = 0;
      for (size_t d = 0; d < kCount; ++d) {
        if (!ran[d]) continue;
        ++drives;
        const auto it = all[d].find(k);
        if (it == all[d].end()) continue;
        ++said;
        if (it->second.first < 1000) firsts.push_back(it->second.first);
        if (!it->second.words.empty()) ++words[it->second.words];
      }
      if (said * 2 < drives) continue;
      const auto usual = std::max_element(words.begin(), words.end(), [](const auto& a, const auto& b) { return a.second < b.second; });
      const double middle = pct(firsts, 0.5);
      for (size_t d = 0; d < kCount; ++d) {
        if (!ran[d]) continue;
        Score& sc = scores[d];
        ++sc.turns;
        const auto it = all[d].find(k);
        const std::string at = std::string(kReceivers[d].name) + " " + trip.id + " turn " + std::to_string(k) + " ";
        if (it == all[d].end()) {
          ++sc.silent;
          log.push_back(at + "SILENT here, said on " + std::to_string(said) + " of " + std::to_string(drives) + (usual == words.end() ? "" : ": " + usual->first));
          continue;
        }
        if (it->second.first < 1000) {
          sc.lead.push_back(it->second.first);
          if (it->second.first < 4 && middle >= 6) ++sc.hurried, log.push_back(at + "HURRIED " + std::to_string(it->second.first).substr(0, 4) + " s, usually " + std::to_string(middle).substr(0, 4) + (usual == words.end() ? "" : ": " + usual->first));
        }
        if (!it->second.words.empty() && usual != words.end() && it->second.words != usual->first && usual->second * 2 > said)
          ++sc.otherWords, log.push_back(at + "OTHER WORDS: " + it->second.words + " / usually: " + usual->first);
      }
    }
  }
  if (out.is_open())
    for (const auto& x : log) out << x << "\n";
  std::printf("%-12s %5s %6s | %5s %5s %5s | %6s %6s | %5s %5s %5s %5s %5s %6s | %5s %5s | %6s %6s %6s %5s\n", "receiver", "drive", "miles", "off50", "off95", "off99", "ahead", "turn95",
              "back", "jump", "creep", "wrong", "stray", "frozen", "false", "off%", "silent", "words", "hurry", "lead");
  int failed = 0;
  for (size_t k = 0; k < kCount; ++k) {
    Score& s = scores[k];
    if (!s.drives) continue;
    auto q = [](std::vector<float>& v, double x) {
      if (v.empty()) return 0.0f;
      const size_t i = static_cast<size_t>(x * static_cast<double>(v.size() - 1));
      std::nth_element(v.begin(), v.begin() + static_cast<std::ptrdiff_t>(i), v.end());
      return v[i];
    };
    std::vector<float> turnAbs = s.turnError;
    for (float& x : turnAbs) x = std::fabs(x);
    const double h = std::max(0.01, s.miles / 100);
    std::printf("%-12s %5d %6.0f | %5.1f %5.1f %5.1f | %6.1f %6.1f | %5.1f %5.1f %5.1f %5.1f %5.1f %6.1f | %5d %5.2f | %6d %6d %6d %5.0f\n", kReceivers[k].name, s.drives, s.miles, q(s.error, 0.5),
                q(s.error, 0.95), q(s.error, 0.99), q(s.ahead, 0.5), q(turnAbs, 0.95), s.back / h, s.jumps / h, s.creeps / h, s.wrongWay / h, s.astray / h, s.froze / h,
                s.falseRoutes, 100 * s.offRoute / std::max(1.0, s.seconds), s.silent, s.otherWords, s.hurried, pct(s.lead, 0.5));
  }
  std::printf("(back, jump, creep, wrong, stray: times in 100 miles; frozen: seconds in 100 miles; off, ahead, turn95: metres)\n");
  // The marks. An ordinary receiver, then any at all.
  if (only.empty()) {
    auto mark = [&](const char* who, const char* what, double got, double most) {
      if (got <= most) return;
      ++failed;
      std::printf("TARGET MISSED %s: %s %.1f (at most %.1f)\n", who, what, got, most);
    };
    const std::set<std::string> ordinary{"perfect", "good", "usual", "cheap", "every-2s", "restless", "coarse"};
    for (size_t k = 0; k < kCount; ++k) {
      Score& s = scores[k];
      const double h = std::max(0.01, s.miles / 100);
      const char* who = kReceivers[k].name;
      std::vector<float> e = s.error;
      std::sort(e.begin(), e.end());
      if (ordinary.count(who)) {
        mark(who, "metres from the car, 95%", e.empty() ? 0 : e[e.size() * 95 / 100], 15);
        mark(who, "runs backwards, in 100 miles", s.back / h, 5);
        mark(who, "jumps, in 100 miles", s.jumps / h, 1);
        mark(who, "points the wrong way, in 100 miles", s.wrongWay / h, 0.5);
        mark(who, "on another part of the route, in 100 miles", s.astray / h, 0.5);
        mark(who, "needless new routes, in 100 miles", s.falseRoutes / h, 0.25);
      }
      mark(who, "creeps while standing, in 100 miles", s.creeps / h, 1);
      mark(who, "needless new routes, in 100 miles", s.falseRoutes / h, 0.7);
      mark(who, "turns not said that the other drives heard, %", 100.0 * s.silent / std::max(1, s.turns), 1);
      mark(who, "turns told in other words, %", 100.0 * s.otherWords / std::max(1, s.turns), 1);
      mark(who, "turns told much later than usual, %", 100.0 * s.hurried / std::max(1, s.turns), 1);
    }
    std::printf(failed ? "FAIL (%d targets missed)\n" : "PASS (%d targets missed)\n", failed);
  }
  return failed ? 1 : 0;
}
