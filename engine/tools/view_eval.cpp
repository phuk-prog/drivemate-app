// view_eval CORE WAYS JOURNEYS.tsv ROADSIDE.tsv,... [--drives N] [--max-km K] [--screen NAME] [--pitch P --junction-pitch J]
//           [--map REGION.pmtiles] [--plant WHAT] [--log OUT.txt] [--list OUT.tsv]
//
// What the driver can see of the map on whole drives, frame by frame, with the app's own camera and the cards where the
// app puts them: is the next turn on the screen and clear of the cards, is the car, how fast do zoom, tilt and heading
// change, and does the route line lie on the road (with --map). Nothing is drawn: it is the sums the renderer does.
//
// --plant puts a mistake in, to show the check would notice: car (the car behind the bottom bar), zoom (sudden zooms),
// spin (the heading shakes), line (the route 12 m to one side), turn (the card twice as deep).

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <deque>
#include <fstream>
#include <map>
#include <random>
#include <set>
#include <string>
#include <vector>

#include "dm/gps_filter.hpp"
#include "dm/map/camera.hpp"
#include "dm/map/follow.hpp"
#include "dm/map/mvt.hpp"
#include "dm/map/pmtiles.hpp"
#include "dm/navigator.hpp"
#include "sim.hpp"

namespace {

struct Box {
  double x0, y0, x1, y1;
  bool has(double x, double y) const { return x > x0 && x < x1 && y > y0 && y < y1; }
  bool hits(const Box& o) const { return x0 < o.x1 && o.x0 < x1 && y0 < o.y1 && o.y0 < y1; }
};

// A screen and where the cards are on it, in dp (measured on the real screens by CardBoxesTest).
struct Screen {
  std::string name;
  double w, h, density, centerY;
  Box turn, turnThen, lanes, lanesThen;  // the panel, by what it shows
  std::vector<Box> always;               // compass, map buttons, speed, trip bar
  Box warning;                           // a camera, a lower limit: while there is one
};

const std::vector<Screen>& screens() {
  static const std::vector<Screen> all = {
#include "view_eval_screens.inc"
  };
  return all;
}

struct Tally {
  double n = 0, bad = 0;
  void add(bool ok) { ++n, bad += !ok; }
  double good() const { return n > 0 ? 100.0 * (1 - bad / n) : 100.0; }
};

struct Score {
  int drives = 0, turns = 0, turnsHidden = 0, turnsLate = 0;
  double km = 0, seconds = 0;
  Tally turn, turnBand[5], ring, car;
  std::map<std::string, double> why;
  std::vector<double> zoomRate, tiltRate, turnRate, settleZoom, settleTilt, firstSeen, wobble;
  double zoomJumps = 0, pumps = 0, shakes = 0, ringShakes = 0, spins = 0;
  std::map<int, std::vector<double>> tiltAt, zoomAt;  // by speed, 10 mph at a time, away from turns
  std::vector<double> tiltTurn, zoomTurn, tiltFast, zoomFast, ahead;
  Tally line, ringLine;
  std::vector<double> lineOff;
  std::vector<std::string> log;
};

double pct(std::vector<double> v, double q) { return sim::pct(std::move(v), q); }

double wrap(double d) {
  d = std::fmod(d + 180.0, 360.0);
  return (d < 0 ? d + 360.0 : d) - 180.0;
}

// The roads as the map draws them, near a place: metres from it to the nearest.
class Roads {
 public:
  explicit Roads(const std::string& path) : file_(dm::map::PmTiles::open(path)) {}
  bool covers(dm::LatLon p) { return !tile(p).empty(); }
  double offM(dm::LatLon p) {
    const double n = std::exp2(14), mx = dm::map::Camera::mercX(p.lon) * n, my = dm::map::Camera::mercY(p.lat) * n;
    const double mPerTile = 40075016.686 * std::cos(p.lat * M_PI / 180) / n;
    double best = 1e9;
    for (int dx = -1; dx <= 1; ++dx)
      for (int dy = -1; dy <= 1; ++dy) {
        const int tx = static_cast<int>(mx) + dx, ty = static_cast<int>(my) + dy;
        // Only the tiles within 60 m.
        const double fx = std::max({tx - mx, mx - tx - 1, 0.0}), fy = std::max({ty - my, my - ty - 1, 0.0});
        if (std::hypot(fx, fy) * mPerTile > 60) continue;
        for (const auto& s : tile(tx, ty)) {
          const double ax = s[0] - mx, ay = s[1] - my, bx = s[2] - mx, by = s[3] - my;
          const double vx = bx - ax, vy = by - ay, l = vx * vx + vy * vy;
          const double f = l > 0 ? std::clamp(-(ax * vx + ay * vy) / l, 0.0, 1.0) : 0;
          best = std::min(best, std::hypot(ax + vx * f, ay + vy * f) * mPerTile);
        }
      }
    return best;
  }

 private:
  using Seg = std::array<double, 4>;
  const std::vector<Seg>& tile(dm::LatLon p) {
    const double n = std::exp2(14);
    return tile(static_cast<int>(dm::map::Camera::mercX(p.lon) * n), static_cast<int>(dm::map::Camera::mercY(p.lat) * n));
  }
  const std::vector<Seg>& tile(int x, int y) {
    const auto [it, isNew] = tiles_.try_emplace({x, y});
    if (!isNew) return it->second;
    std::string bytes;
    if (!file_->tile({14, x, y}, &bytes)) return it->second;
    const dm::map::Tile t = dm::map::decodeTile(std::move(bytes));
    if (const auto* streets = t.layer("streets"))
      for (const auto& f : streets->features)
        for (const auto& l : f.lines)
          for (size_t i = 0; i + 1 < l.size(); ++i)
            it->second.push_back({x + double(l[i].x) / streets->extent, y + double(l[i].y) / streets->extent,
                                  x + double(l[i + 1].x) / streets->extent, y + double(l[i + 1].y) / streets->extent});
    return it->second;
  }
  std::unique_ptr<dm::map::PmTiles> file_;
  std::map<std::pair<int, int>, std::vector<Seg>> tiles_;
};

// The turn the app tells the map about (DriveMateApp.kt).
struct Told {
  double at = -1, end = -1;
  bool closeUp = false;
};
Told told(const dm::Step& s, const dm::NavState& n) {
  using M = dm::Maneuver;
  if (s.type == M::Depart || s.type == M::Arrive || (s.type == M::Continue && s.lanes.arrows.empty())) return {};
  const bool slip = s.type == M::ExitLeft || s.type == M::ExitRight;
  Told t;
  t.at = s.atM;
  if (!slip && s.leaveAtM > s.atM) t.end = s.leaveAtM;
  t.closeUp = slip || ((s.type == M::KeepLeft || s.type == M::KeepRight) && n.road.refStyle != dm::RefStyle::Other);
  return t;
}

void drive(const dm::RoutingCore& core, const dm::WayTagsFile& tags, const dm::Roadside& side, const sim::Trip& trip, const Screen& scr,
           dm::map::FollowConfig cfg, double maxKm, const std::string& plant, Roads* roads, unsigned seed, Score& sc) {
  dm::Navigator nav(core, tags);
  nav.setRoadside(&side);
  std::string error;
  if (!nav.start(trip.from, trip.to, std::nan(""), &error)) return;
  const dm::Route r = nav.route();
  const dm::Guidance g = nav.guidance();
  sim::Path p = sim::pathOf(r, tags, trip.to, &side);
  // A car needs room to pick up speed too.
  p.speed.front() = std::min(p.speed.front(), 3.0);
  for (size_t i = 1; i < p.speed.size(); ++i) p.speed[i] = std::min(p.speed[i], std::sqrt(p.speed[i - 1] * p.speed[i - 1] + 2 * 1.5 * sim::Path::kCell));
  const double end = std::min(p.length() - 60, maxKm * 1000);
  ++sc.drives;
  sc.km += end / 1000;
  char where[128];
  const auto note = [&](double along, const std::string& what) {
    const dm::LatLon q = p.point(along);
    std::snprintf(where, sizeof where, "%s\t%.0f\t%.6f,%.6f\t", trip.id.c_str(), along, q.lat, q.lon);
    sc.log.push_back(where + what);
  };

  if (roads) {
    // The line, every 5 m, against the roads as drawn.
    size_t k = 0;
    for (double m = 0; m < end; m += 5) {
      dm::LatLon q = p.point(m);
      if (plant == "line") q = dm::destination(q, p.bearing(m) + 90, 12);
      if (!roads->covers(q)) continue;
      while (k < g.steps.size() && std::max(g.steps[k].leaveAtM, g.steps[k].atM) < m) ++k;
      const bool ring = k < g.steps.size() && g.steps[k].leaveAtM > g.steps[k].atM && m >= g.steps[k].atM &&
                        (g.steps[k].type == dm::Maneuver::Roundabout || g.steps[k].type == dm::Maneuver::MiniRoundabout);
      const double off = roads->offM(q);
      sc.lineOff.push_back(off);
      sc.line.add(off < 3);
      if (ring) sc.ringLine.add(off < 3);
      if (off >= 3) note(m, "LINE " + std::to_string(off).substr(0, 5) + " m from any road" + (ring ? " on a roundabout" : ""));
    }
  }

  dm::map::FollowCamera follow(cfg);
  follow.setRoute(r.points);
  dm::GpsFilter filter;
  std::mt19937 rng(seed);
  std::normal_distribution<double> gauss(0, 1);
  double e = 0, n = 0, along = 0;
  constexpr double kDt = 0.05;  // 20 frames a second
  dm::NavState s;
  int warned = 0;
  dm::map::FollowPose last;
  std::deque<std::array<double, 2>> recent;  // how much the view turned each frame, and where
  std::vector<std::array<double, 2>> back;   // zoom and tilt since a turn was done
  double lastShakeT = -9;
  double turnedSum = 0;
  int lastWay = 0;
  double swing = 0, swingFrom = 0, swingT = -99;
  std::map<int, std::pair<int, int>> seen;  // step: frames within 300 yards, and those it was hidden in
  std::map<int, double> firstSeen;
  for (long f = 0; along < end; ++f) {
    const double t = f * kDt;
    const double v = p.mps(along);
    along += v * kDt;
    if (f % 20 == 0) {
      e = 0.95 * e + 1.2 * gauss(rng);
      n = 0.95 * n + 1.2 * gauss(rng);
      dm::GpsFix fix;
      fix.t = t;
      fix.pos = dm::destination(dm::destination(p.point(along), 90, 0.01 + e), 0, n);
      fix.accuracyM = 6;
      fix.speedMps = std::max(0.0, v + 0.3 * gauss(rng));
      fix.bearingDeg = v > 1 ? std::fmod(p.bearing(along) + 3 * gauss(rng) + 360, 360) : std::nan("");
      const dm::GpsEstimate est = filter.update(fix);
      s = nav.update(est);
      if (nav.reroutes() > 0) {
        note(along, "REROUTED: the rest of this drive is not counted");
        return;
      }
      if (s.arrived) return;
      dm::map::FollowInput in;
      in.t = t;
      in.speedMps = est.speedMps;
      in.headingDeg = est.headingDeg;
      in.pos = est.pos;
      in.limitMph = s.speedLimitMph;
      if (s.match.onRoute && s.stepIndex >= 0) {
        in.onRoute = true;
        in.pos = s.match.snapped;
        in.alongM = s.match.alongM;
        const Told x = told(g.steps[static_cast<size_t>(s.stepIndex)], s);
        in.nextTurnAtM = x.at;
        in.nextTurnEndM = x.end;
        in.closeUp = x.closeUp;
      }
      if (plant == "spin") in.headingDeg += (f / 20) % 2 ? 25 : -25, in.onRoute = false;
      follow.update(in);
      warned = (s.camerasAhead > 0 && s.nextCameraM <= 804.672) || s.lowerLimitMph > 0 || s.sectionActive || (s.humpsAhead > 0 && s.nextHumpM <= 183);
    }
    dm::map::FollowPose pose = follow.frame(t);
    if (!pose.valid || t < 5) {
      last = pose;
      continue;
    }
    if (plant == "zoom" && f % 200 < 100) pose.zoom -= 1;
    sc.seconds += kDt;
    const double mph = v * 2.236936;

    // --- Zoom, tilt and heading: how fast, how steady.
    const double dz = (pose.zoom - last.zoom) / kDt, dp = (pose.pitchDeg - last.pitchDeg) / kDt, dh = wrap(pose.bearingDeg - last.bearingDeg) / kDt;
    sc.zoomRate.push_back(std::fabs(dz));
    sc.tiltRate.push_back(std::fabs(dp));
    sc.turnRate.push_back(std::fabs(dh));
    if (std::fabs(pose.zoom - last.zoom) > 0.25) ++sc.zoomJumps, note(along, "ZOOM jumps by " + std::to_string(pose.zoom - last.zoom));
    // In then out again (or the other way) by half a level within 6 s.
    const int way = dz > 0.02 ? 1 : dz < -0.02 ? -1 : 0;
    if (way && way != lastWay) {
      const double size = std::fabs(last.zoom - swingFrom);
      if (size > 0.5) {
        if (swing > 0.5 && t - swingT < 6) ++sc.pumps, note(along, "ZOOM in and out: " + std::to_string(size).substr(0, 4) + " levels " + std::to_string(t - swingT).substr(0, 3) + " s after " + std::to_string(swing).substr(0, 4));
        swing = size;
        swingT = t;
      }
      swingFrom = last.zoom;
      lastWay = way;
    }
    // A shake: the view swings to and fro though the road does not. Over 3 s, how much it turned beyond where it ended
    // up, against the same for the road itself (its direction over 20 m, so a kink in the drawing is not a bend).
    recent.push_back({wrap(pose.bearingDeg - last.bearingDeg), pose.alongM});
    if (recent.size() > 60) recent.pop_front();
    if (recent.size() == 60 && f % 10 == 0 && t - lastShakeT > 5) {
      double all = 0, net = 0, roadAll = 0, roadNet = 0, before = 0;
      for (const auto& [d, m] : recent) all += std::fabs(d), net += d;
      bool isFirst = true;
      for (double m = recent.front()[1] - 10; m <= recent.back()[1] + 10; m += 5) {
        const double way = dm::bearingDeg(p.point(std::max(0.0, m - 10)), p.point(std::min(p.length(), m + 10)));
        if (!isFirst) roadAll += std::fabs(wrap(way - before)), roadNet += wrap(way - before);
        before = way;
        isFirst = false;
      }
      const double wobble = (all - std::fabs(net)) - (roadAll - std::fabs(roadNet));
      sc.wobble.push_back(wobble);
      const auto onRing = [&](const dm::Step& x) { return (x.type == dm::Maneuver::Roundabout || x.type == dm::Maneuver::MiniRoundabout) && along > x.atM - 5 && along < std::max(x.leaveAtM, x.atM) + 30; };
      const bool ring = std::any_of(g.steps.begin(), g.steps.end(), onRing);
      if (wobble > 15) ++(ring ? sc.ringShakes : sc.shakes), lastShakeT = t, note(along, std::string(ring ? "SWINGS on a roundabout: " : "SHAKES: ") + std::to_string(static_cast<int>(wobble)) + " degrees to and fro in 3 s that the road does not have, at " + std::to_string(static_cast<int>(mph)) + " mph");
    }
    turnedSum = std::fabs(dh) < 1 ? 0 : turnedSum + dh * kDt;
    if (std::fabs(turnedSum) > 400) ++sc.spins, turnedSum = 0, note(along, "SPINS round");
    // A turn is done and the next is far: zoom and tilt go back. How long until within a tenth of a level, and a degree, of
    // where they stop?
    if (last.toTurnM > -900 && last.toTurnM < 5 && (pose.toTurnM < 0 || pose.toTurnM > last.toTurnM + 60) && back.empty() && pose.toTurnM != last.toTurnM) back.push_back({pose.zoom, pose.pitchDeg});
    else if (!back.empty()) {
      back.push_back({pose.zoom, pose.pitchDeg});
      if (std::fabs(dz) < 0.03 && std::fabs(dp) < 0.3 && back.size() > 10) {
        size_t z = back.size(), q = back.size();
        while (z > 0 && std::fabs(back[z - 1][0] - pose.zoom) < 0.1) --z;
        while (q > 0 && std::fabs(back[q - 1][1] - pose.pitchDeg) < 1.0) --q;
        // Only a real change says anything.
        if (std::fabs(back[0][0] - pose.zoom) > 0.5) sc.settleZoom.push_back(static_cast<double>(z) * kDt);
        if (std::fabs(back[0][1] - pose.pitchDeg) > 5) sc.settleTilt.push_back(static_cast<double>(q) * kDt);
        back.clear();
      } else if (back.size() > 400) back.clear();
    }
    last = pose;

    // --- The picture.
    dm::map::Camera cam;
    cam.width = static_cast<int>(scr.w * scr.density);
    cam.height = static_cast<int>(scr.h * scr.density);
    cam.centerY = plant == "car" ? 0.95 : scr.centerY;
    cam.lat = pose.pos.lat;
    cam.lon = pose.pos.lon;
    cam.zoom = pose.zoom;
    cam.bearingDeg = pose.bearingDeg;
    cam.pitchDeg = pose.pitchDeg;
    cam.update();
    const dm::Step* st = s.stepIndex >= 0 ? &g.steps[static_cast<size_t>(s.stepIndex)] : nullptr;
    if (!st || !s.match.onRoute) continue;
    const bool lanes = s.passIndex >= 0 || (!st->lanes.arrows.empty() && s.toStepM > 0 && s.toStepM <= s.laneRangeM);
    const bool then = s.passIndex >= 0 || (s.thenIndex >= 0 && g.steps[static_cast<size_t>(s.thenIndex)].type != dm::Maneuver::Arrive);
    std::vector<Box> cards = scr.always;
    Box panel = lanes ? (then ? scr.lanesThen : scr.lanes) : (then ? scr.turnThen : scr.turn);
    if (plant == "turn") panel.y1 += panel.y1 - panel.y0;
    cards.push_back(panel);
    if (warned) cards.push_back(scr.warning);
    const auto hidden = [&](double m) -> std::string {
      const auto at = follow.routeSlice(m - 0.5, m + 0.5);
      if (at.empty()) return "nowhere";
      double sx, sy;
      if (!cam.project(dm::map::Camera::mercX(at.back().lon) * cam.worldSize, dm::map::Camera::mercY(at.back().lat) * cam.worldSize, &sx, &sy)) return "behind the driver";
      sx /= scr.density, sy /= scr.density;
      if (sy < 0) return "past the top";
      if (sy > scr.h) return "past the bottom";
      if (sx < 0 || sx > scr.w) return "past the side";
      if (panel.has(sx, sy)) return "under the turn card";
      for (const Box& b : cards)
        if (b.has(sx, sy)) return "under another card";
      return "";
    };
    // The car: its arrow is 21 dp to each side of the middle.
    const double cx = scr.w / 2, cy = cam.centerY * scr.h;
    bool under = cy + 15 > scr.h;
    for (const Box& b : cards) under |= b.hits({cx - 15, cy - 15, cx + 15, cy + 15});
    sc.car.add(!under);

    const double reach = std::max(cfg.turnZoomM, v * 18);
    const int band = static_cast<int>(mph / 10);
    const Told x = told(*st, s);
    if (x.at < 0 || x.at - along > reach + 50) {
      sc.tiltAt[band].push_back(pose.pitchDeg);
      sc.zoomAt[band].push_back(pose.zoom);
      // How much road is in sight ahead of the car, and for how many seconds at this speed.
      double wx, wy;
      const double top = (panel.x0 < cx && panel.x1 > cx ? panel.y1 : 0) * scr.density;
      if (v > 4 && cam.unproject(cam.width / 2.0, top + 1, &wx, &wy)) {
        const double m = std::hypot(wx - cam.cx, wy - cam.cy) * 40075016.686 * std::cos(cam.lat * M_PI / 180) / cam.worldSize;
        sc.ahead.push_back(m / v);
      }
    }
    if (st->type == dm::Maneuver::Depart || st->type == dm::Maneuver::Arrive || (st->type == dm::Maneuver::Continue && st->lanes.arrows.empty())) continue;
    const double to = st->atM - pose.alongM;
    if (to > 0 && to < 25) {
      (v > 13.4 ? sc.tiltFast : sc.tiltTurn).push_back(pose.pitchDeg);
      (v > 13.4 ? sc.zoomFast : sc.zoomTurn).push_back(pose.zoom);
    }
    // The turn, from 300 yards.
    const std::string why = hidden(st->atM);
    if (why.empty() && to > 0) firstSeen.try_emplace(s.stepIndex, to);
    if (to > 0 && to <= 274.32) {
      sc.turn.add(why.empty());
      sc.turnBand[std::min(4, static_cast<int>(to / 54.864))].add(why.empty());  // 60 yards at a time
      auto& [all, not_] = seen[s.stepIndex];
      ++all;
      if (!why.empty()) ++not_, sc.why[why] += 1;
    }
    // Round a roundabout: is the way out in sight from the way in on?
    const double out = st->leaveAtM - pose.alongM;
    if (st->type == dm::Maneuver::Roundabout && st->leaveAtM > st->atM && to < 50 && out > 0) sc.ring.add(hidden(st->leaveAtM).empty());
  }
  for (const auto& [k, x] : seen) {
    ++sc.turns;
    const dm::Step& st = g.steps[static_cast<size_t>(k)];
    if (x.second > x.first / 100) {
      ++sc.turnsHidden;
      char b[96];
      std::snprintf(b, sizeof b, "HIDDEN %.1f s of the last %.1f s: ", x.second * kDt, x.first * kDt);
      note(st.atM, b + st.text);
    }
    const auto it = firstSeen.find(k);
    sc.firstSeen.push_back(it == firstSeen.end() ? 0 : it->second * 1.09361);
  }
}

}  // namespace

int main(int argc, char** argv) {
  if (argc < 5) return std::fprintf(stderr, "usage: view_eval CORE WAYS JOURNEYS.tsv ROADSIDE.tsv,... [options]\n"), 2;
  std::string name = "phone", plant, logPath, mapPath;
  int drives = 20;
  double maxKm = 40;
  dm::map::FollowConfig cfg;
  for (int i = 5; i + 1 < argc; i += 2) {
    const std::string a = argv[i], v = argv[i + 1];
    if (a == "--drives") drives = std::stoi(v);
    else if (a == "--max-km") maxKm = std::stod(v);
    else if (a == "--screen") name = v;
    else if (a == "--pitch") cfg.pitchDeg = std::stod(v);
    else if (a == "--junction-pitch") cfg.junctionPitchDeg = std::stod(v);
    else if (a == "--plant") plant = v;
    else if (a == "--log") logPath = v;
    else if (a == "--map") mapPath = v;
    else return std::fprintf(stderr, "Unknown option %s\n", a.c_str()), 2;
  }
  const auto scr = std::find_if(screens().begin(), screens().end(), [&](const Screen& s) { return s.name == name; });
  if (scr == screens().end()) return std::fprintf(stderr, "No screen %s\n", name.c_str()), 2;
  const auto core = dm::RoutingCore::open(argv[1]);
  const auto ways = dm::WayTagsFile::open(argv[2]);
  const dm::Roadside side = dm::Roadside::read(argv[4]);
  std::unique_ptr<Roads> roads = mapPath.empty() ? nullptr : std::make_unique<Roads>(mapPath);
  std::vector<sim::Trip> trips = sim::readTrips(argv[3]);
  // As many as asked for, spread over the list (long, city and rural).
  Score sc;
  const size_t want = std::min<size_t>(static_cast<size_t>(drives), trips.size());
  for (size_t k = 0; k < want; ++k) drive(*core, *ways, side, trips[k * trips.size() / want], *scr, cfg, maxKm, plant, roads.get(), static_cast<unsigned>(k + 1), sc);
  if (!logPath.empty()) {
    std::ofstream out(logPath);
    for (const auto& l : sc.log) out << l << "\n";
  }
  std::printf("%s, tilt %.0f and %.0f%s: %d drives, %.0f km, %.1f hours, %d turns\n", name.c_str(), cfg.pitchDeg, cfg.junctionPitchDeg,
              plant.empty() ? "" : (" PLANTED " + plant).c_str(), sc.drives, sc.km, sc.seconds / 3600, sc.turns);
  std::printf("turn in sight, last 300 yards: %.2f%% of the time; turns in sight throughout %.1f%% (%d of %d not)\n", sc.turn.good(),
              100.0 * (1 - double(sc.turnsHidden) / std::max(1, sc.turns)), sc.turnsHidden, sc.turns);
  std::printf("  by distance (60 yards at a time, nearest first):");
  for (const Tally& t : sc.turnBand) std::printf(" %.1f%%", t.good());
  std::printf("\n  hidden:");
  for (const auto& [w, k] : sc.why) std::printf(" %s %.0f s;", w.c_str(), k * 0.05);
  std::printf("\n  first in sight at: half the turns %.0f yards, all but 5%% %.0f, all but 1%% %.0f\n", pct(sc.firstSeen, 0.5), pct(sc.firstSeen, 0.05), pct(sc.firstSeen, 0.01));
  std::printf("roundabout exit in sight from 55 yards before the way in: %.2f%%\n", sc.ring.good());
  std::printf("car clear of the cards: %.2f%%\n", sc.car.good());
  std::printf("zoom: fastest %.2f levels a second, 99%% under %.2f; jumps %.0f; in and out %.1f an hour; settles in %.1f s (half), %.1f s (95%%), %.1f s (most)\n",
              pct(sc.zoomRate, 1), pct(sc.zoomRate, 0.99), sc.zoomJumps, sc.pumps / (sc.seconds / 3600), pct(sc.settleZoom, 0.5), pct(sc.settleZoom, 0.95), pct(sc.settleZoom, 1));
  std::printf("tilt: fastest %.1f degrees a second; settles in %.1f s (half), %.1f s (95%%)\n", pct(sc.tiltRate, 1), pct(sc.settleTilt, 0.5), pct(sc.settleTilt, 0.95));
  std::printf("heading: fastest %.0f degrees a second, 99%% under %.0f; swings to and fro by over 15 degrees that the road does not have: %.1f in 10 km, and %.1f at roundabouts; spins %.0f\n",
              pct(sc.turnRate, 1), pct(sc.turnRate, 0.99), sc.shakes / sc.km * 10, sc.ringShakes / sc.km * 10, sc.spins);
  std::printf("road in sight ahead away from turns: %.0f s (half), %.0f s (least 5%%)\n", pct(sc.ahead, 0.5), pct(sc.ahead, 0.05));
  std::printf("tilt and zoom away from turns, by speed:");
  for (const auto& [b, v] : sc.tiltAt) std::printf(" %d mph %.0f-%.0f/%.1f-%.1f;", b * 10, pct(v, 0.01), pct(v, 0.99), pct(sc.zoomAt[b], 0.01), pct(sc.zoomAt[b], 0.99));
  std::printf("\n  at the turn under 30 mph: tilt %.0f (%.0f-%.0f) zoom %.1f (%.1f-%.1f); over 30: tilt %.0f (%.0f-%.0f) zoom %.1f (%.1f-%.1f)\n",
              pct(sc.tiltTurn, 0.5), pct(sc.tiltTurn, 0.05), pct(sc.tiltTurn, 0.95), pct(sc.zoomTurn, 0.5), pct(sc.zoomTurn, 0.05), pct(sc.zoomTurn, 0.95),
              pct(sc.tiltFast, 0.5), pct(sc.tiltFast, 0.05), pct(sc.tiltFast, 0.95), pct(sc.zoomFast, 0.5), pct(sc.zoomFast, 0.05), pct(sc.zoomFast, 0.95));
  if (roads) std::printf("route line within 3 m of a road as drawn: %.2f%% of %.0f places, on roundabouts %.2f%% of %.0f; furthest %.1f m, 99%% under %.1f m\n", sc.line.good(), sc.line.n,
                         sc.ringLine.good(), sc.ringLine.n, pct(sc.lineOff, 1), pct(sc.lineOff, 0.99));
  return 0;
}
