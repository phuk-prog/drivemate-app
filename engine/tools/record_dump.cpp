// record_dump CORE WAYS JOURNEYS.tsv ROADSIDE.tsv,... OUT.txt [--usual]
// record_dump CORE WAYS DRIVE.csv ROADSIDE.tsv,... OUT.txt --trace TO_LAT TO_LON
//
// Everything DriveMate says and shows on each journey, in plain lines: every card with all that is on it, and, as the car goes along, every
// line said with its sound and what it is about, and every change of what the screen shows. Two versions of the engine that behave the same
// write the same file to the letter; tools/check/same.sh compares them. Each journey is driven at people's pace with a phone's GPS error,
// some of them with the driver's choices changed, a wrong turn, or no signal for a while, so that those parts are held fast too.
//
// --trace: one real drive instead, as the phone wrote it down (Settings, recorded drives: t,lat,lon,acc,speed,bearing), to where it went.
// Keep such a file to yourself: it says where somebody lives.

#include <cmath>
#include <cstdarg>
#include <cstdio>

#include "dm/gps_filter.hpp"
#include "dm/navigator.hpp"
#include "sim.hpp"

namespace {
std::string text(const char* f, ...) {
  char b[400];
  va_list a;
  va_start(a, f);
  std::vsnprintf(b, sizeof b, f, a);
  va_end(a);
  return b;
}
std::string lanes(const dm::LaneHint& h) {
  std::string o;
  for (size_t j = 0; j < h.arrows.size(); ++j) {
    o += (j ? " " : "") + h.arrows[j];
    if (h.use[j]) o += h.best.empty() || h.best[j] ? "**" : "*";
    if (j < h.follow.size() && !h.follow[j].empty()) o += ">" + h.follow[j];
  }
  return o.empty() ? "" : " lanes[" + o + (h.usual ? "; usual" : "") + "]";
}
std::string stages(const std::vector<dm::LaneStage>& v) {
  std::string o;
  for (const auto& x : v) o += text(" from %.0f", x.fromM) + lanes(x.lanes);
  return o;
}

void cards(std::ostream& out, const dm::Guidance& g) {
  for (size_t k = 0; k < g.steps.size(); ++k) {
    const dm::Step& s = g.steps[k];
    out << text("  card %zu type %d at %.0f to %.0f turn %.0f exit %d \"", k, static_cast<int>(s.type), s.atM, s.leaveAtM, s.turnDeg, s.roundaboutExit) << s.text << "\" road \"" << s.road << "\" ref \"" << s.ref << "\" style "
        << static_cast<int>(s.refStyle) << " towards \"" << s.towards << "\" junction \"" << s.junction << "\"" << lanes(s.lanes) << stages(s.stages);
    if (s.ring.known || s.ring.leaveKnown) out << text(" ring %d in %d out %d of %d", s.ring.known, s.ring.inLane, s.ring.outLane, s.ring.most) << lanes(s.ring.leaveLanes);
    for (const double a : s.ringArmsDeg) out << text(" arm %.0f", a);
    if (s.ringExitDeg >= 0) out << text(" way out %.0f", s.ringExitDeg);
    for (const double a : s.roundaboutExitsAtM) out << text(" exit at %.0f", a);
    for (const double a : s.branches) out << text(" branch %.0f", a);
    for (const auto& o : s.openings) out << text(" opening %.0f%s", o.atM, o.sure ? "" : "?");
    if (s.countable) out << " countable";
    if (s.atLights) out << " lights";
    if (!s.landmark.empty()) out << " by \"" << s.landmark << "\"";
    if (s.destinationSideKnown) out << (s.destinationOnLeft ? " on the left" : " on the right");
    out << "\n";
  }
  for (const dm::LanePass& p : g.passes) out << text("  pass at %.0f from %.0f side %d ring %d say %d \"", p.atM, p.fromM, p.side, p.ring, p.say) << p.road << "\"" << lanes(p.lanes) << stages(p.stages) << "\n";
  for (const dm::LaneDeck& d : g.decks) out << text("  painted lanes %.0f to %.0f%s", d.fromM, d.toM, d.twoWay ? " two-way" : "") << lanes(d.lanes) << "\n";
  int mph = -1;
  std::string name;
  for (size_t i = 0; i < g.pieces.size(); ++i) {
    const dm::RoadPiece& p = g.pieces[i];
    if (p.speedLimitMph == mph && p.name + p.ref == name) continue;
    mph = p.speedLimitMph, name = p.name + p.ref;
    out << text("  road at %.0f limit %d motorway %d dual %d ", g.pointAtM[i], mph, p.motorway, p.dual) << p.name << " " << p.ref << "\n";
  }
  for (const double a : g.camerasAtM) out << text("  camera %.0f\n", a);
  for (const double a : g.averageFromM) out << text("  average from %.0f\n", a);
  for (const double a : g.signalsAtM) out << text("  lights %.0f\n", a);
  for (const double a : g.humpsAtM) out << text("  hump %.0f\n", a);
  for (const dm::Bend& b : g.bends) out << text("  bend %.0f to %.0f kind %d right %d\n", b.atM, b.endM, b.kind, b.right());
  for (const auto& p : g.spots) out << text("  spot %.0f kind %d value %.1f\n", p.atM, static_cast<int>(p.kind), p.value);
}

const char* kKinds[] = {"", " camera", " limit", " bend", " trouble", " closed", " wrong-way"};
}  // namespace

int main(int argc, char** argv) {
  const bool usual = argc > 6 && std::string(argv[6]) == "--usual";  // each as most people drive, for learned.py
  if (argc < 6) return std::fprintf(stderr, "usage: see the top of record_dump.cpp\n"), 2;
  const auto core = dm::RoutingCore::open(argv[1]);
  const auto ways = dm::WayTagsFile::open(argv[2]);
  const dm::Roadside side = dm::Roadside::read(argv[4]);
  std::ofstream out(argv[5]);
  if (argc > 8 && std::string(argv[6]) == "--trace") {
    dm::Navigator nav(*core, *ways);
    nav.setRoadside(&side);
    dm::GpsFilter filter;
    std::ifstream in(argv[3]);
    double first = -1, last = -1;
    for (std::string line; std::getline(in, line);) {
      std::stringstream ss(line);
      double v[6];
      int k = 0;
      for (std::string c; k < 6 && std::getline(ss, c, ','); ++k) v[k] = c.empty() ? dm::kNoValue : std::strtod(c.c_str(), nullptr);
      if (k < 6 || !(v[1] > 49 && v[1] < 62)) continue;  // the heading, or a line that was cut off
      std::string err;
      if (first < 0) {
        if (!nav.start({v[1], v[2]}, {std::stod(argv[7]), std::stod(argv[8])}, v[5], &err)) return std::fprintf(stderr, "%s\n", err.c_str()), 1;
        first = last = v[0];
        cards(out, nav.guidance());
      }
      for (double t = last + 1; t < v[0] - 0.5; t += 1) nav.update(filter.predict(t));  // the seconds the phone gave nothing
      last = v[0];
      dm::GpsFix f;
      f.t = v[0], f.pos = {v[1], v[2]}, f.accuracyM = v[3], f.speedMps = v[4], f.bearingDeg = v[5];
      const dm::NavState s = nav.update(filter.update(f));
      if (s.rerouted) out << text("  %.0f new route: %s\n", v[0] - first, s.why), cards(out, nav.guidance());
      for (const std::string& x : s.say) {
        const dm::Navigator::Cue c = nav.cueOf(x);
        out << text("  %.0f says%s%s at %.5f,%.5f, %.0f m before: ", v[0] - first, kKinds[static_cast<int>(c.kind)], c.last ? " [turn sound]" : "", v[1], v[2], s.toStepM) << x << "\n";
      }
    }
    return 0;
  }
  int n = 0;
  long said = 0;
  for (const sim::Trip& trip : sim::readTrips(argv[3])) {
    // What is different about this one. The first of each ten is as most people drive.
    const int way = usual ? 0 : n % 10;
    const char* kinds[] = {"usual", "usual", "brief", "more time, plays late", "less time, sounds", "wrong turn", "no signal", "wrong turn", "poor gps", "roads known"};
    ++n;
    dm::NavigatorConfig cfg;
    dm::Navigator nav(*core, *ways, {}, cfg);
    nav.setRoadside(&side);
    if (way == 2) nav.setBrief(true);
    if (way == 3) nav.setMore(1.5), nav.setSpeech(1.2, true);
    if (way == 4) nav.setMore(0.7), nav.setTurnSound(0.35);
    out << "== " << trip.id << " (" << kinds[way] << ")\n";
    std::string err;
    if (!nav.start(trip.from, trip.to, std::nan(""), &err)) {
      out << "  no route: " << err << "\n";
      continue;
    }
    if (way == 9) {
      std::unordered_set<int64_t> k;
      for (int i = 1; i < 400; i += 2)
        if (nav.turnKey(i)) k.insert(nav.turnKey(i));
      nav.setKnownTurns(k);
    }
    const dm::Route route = nav.route();
    cards(out, nav.guidance());
    sim::Path path = sim::pathOf(route, *ways, trip.to, &side);
    std::mt19937 rng(static_cast<unsigned>(7 + n));
    std::normal_distribution<double> n01(0, 1);
    double leave = -1;
    if (way == 5 || way == 7) {
      sim::Path other;
      const sim::World w{*core, *ways, side, nullptr};
      if (sim::detour(w, route, path.at, 400, std::min(path.length() * 0.6, 15'000.0), rng, &other, &leave)) path = other, out << text("  leaves the route at %.0f\n", leave);
      else leave = -1;
    }
    const double far = std::min(path.length(), 60'000.0), gps = way == 8 ? 12 : 4, darkFrom = way == 6 ? far * 0.4 : 1e18, darkTo = darkFrom + 900;
    dm::GpsFilter filter;
    double along = 0, v = 0, ex = 0, ey = 0;
    std::string shown;
    bool arrived = false;
    for (int tick = 0, still = 0; tick < 60000 && still < 15 && !arrived && along < far + 1; ++tick) {
      const double t = tick * 0.1, toEnd = path.length() - along;
      const double target = std::min(path.mps(along + v / 2), std::sqrt(2 * 2.0 * std::max(0.0, toEnd)));
      v = toEnd < 1 ? 0 : std::max(0.3, v + std::clamp(target - v, -0.3, 0.18));
      along = std::min(path.length(), along + v * 0.1);
      if (tick % 10) continue;
      still += toEnd < 1;
      ex = 0.95 * ex + 0.31 * gps * n01(rng), ey = 0.95 * ey + 0.31 * gps * n01(rng);
      dm::GpsFix f;
      f.t = t;
      f.pos = dm::destination(dm::destination(path.point(along), 90, ex), 0, ey);
      f.accuracyM = 1.5 * gps;
      f.speedMps = std::max(0.0, v + 0.2 * n01(rng));
      f.bearingDeg = v > 0.5 ? std::fmod(path.bearing(along) + 3 * n01(rng) + 360, 360) : dm::kNoValue;
      const bool dark = along > darkFrom && along < darkTo;
      const dm::NavState s = nav.update(dark ? filter.predict(t) : filter.update(f));
      if (s.rerouted) out << text("  %.0f new route: %s\n", t, s.why), cards(out, nav.guidance());
      arrived = s.arrived;
      const auto near = [](double m) { return m < 0 ? -1 : static_cast<int>(m / 50); };
      const std::string now = text("step %d then %d pass %d stage %d lanes %d before %d%s exits %d limit %d lower %d camera %d bend %d off %d round %d wrong %d", s.stepIndex, s.thenIndex, s.passIndex, s.laneStage, s.toStepM <= s.laneRangeM, s.roadsBefore,
                                   s.roadsBeforeSure ? "" : "?", s.roundaboutExitsPassed, s.speedLimitMph, s.lowerLimitMph, near(s.nextCameraM) >= 0, s.bendKind, s.offRoute, s.turnRound, s.wrongWay);
      if (now != shown) out << text("  %.0f shows ", t) << now << "\n", shown = now;
      for (const std::string& x : s.say) {
        const dm::Navigator::Cue c = nav.cueOf(x);
        out << text("  %.0f says%s%s about %d until %.0f, %.0f m before: ", t, kKinds[static_cast<int>(c.kind)], c.last ? " [turn sound]" : "", c.step, c.untilM, s.toStepM) << x << "\n";
        ++said;
      }
    }
    out << text("  %s after %d new routes\n", arrived ? "arrived" : "not there yet", nav.reroutes());
  }
  std::printf("%d journeys, %ld lines said\n", n, said);
  return 0;
}
