// gps_check CORE WAYS JOURNEYS.tsv ROADSIDE.tsv,... [--tunnels TUNNELS.tsv] [--drives N] [--max-km K] [--list N]
//
// The rest of what a driver sees of the GPS, beside track_eval (the arrow) and journey_eval (trouble on the way): is it on
// the right road, is the speed right, does the arrow spin at the lights, and where is the car after a tunnel. (That the
// arrow stands still there is for track_eval, which follows it as it is drawn.)
// --drives makes it as short or as long as it needs to be.

#include <cstdio>
#include <fstream>
#include <random>
#include <sstream>

#include "dm/gps_filter.hpp"
#include "dm/navigator.hpp"
#include "sim.hpp"

namespace {

using sim::pct;

struct Phone {
  const char* name;
  double sigma, accuracy, late, headingNoise;
};
const Phone kPhones[] = {{"usual", 4, 6, 0.6, 3}, {"cheap", 8, 12, 1.0, 8}};
// What the car does in a tunnel, where there is no signal.
enum Dark { kNone, kSteady, kTraffic, kSlows, kStops };
const char* kDark[] = {"no tunnel", "steady speed", "ordinary traffic", "slows to 70%", "a queue: stops for 20 s"};

struct Tunnel {
  dm::LatLon in, out;
};

struct Score {
  int drives = 0, falseRoutes = 0;
  double seconds = 0, wrongRoad = 0;
  std::vector<double> speed, spun, after30, atExit, share;
};

void drive(const sim::World& w, const sim::Trip& trip, const Phone& ph, Dark dark, const Tunnel* tunnel, Score& sc, int& list) {
  std::mt19937 rng(static_cast<unsigned>(std::hash<std::string>{}(trip.id) * 17 + static_cast<unsigned>(ph.sigma)));
  std::normal_distribution<double> n01(0, 1);
  dm::Navigator nav(w.core, w.ways);
  std::string why;
  if (!nav.start(trip.from, trip.to, std::nan(""), &why)) return;
  const dm::Route route = nav.route();
  const sim::Path path = sim::pathOf(route, w.ways, trip.to, &w.side);
  double from = -1, until = -1;
  if (tunnel) {
    for (double m = 0; m < path.length(); m += 5) {
      if (from < 0 && dm::distanceM(path.point(m), tunnel->in) < 15) from = m;
      if (from >= 0 && until < 0 && dm::distanceM(path.point(m), tunnel->out) < 15) until = m;
    }
    if (from < 300 || until < from + 250) return;  // the route does not go through it
  }
  if (!tunnel && path.length() < 3000) return;
  ++sc.drives;
  dm::GpsFilter filter;
  const double pace = std::exp(0.1 * n01(rng));
  double along = 0, v = 0, ex = 0, ey = 0, darkFrom = -1, sway = 0, stand = 0, nextStop = 600;
  double steady = 0, stoodAt = -1, stoodHeading = 0, moved = 0, turned = 0;
  bool ahead = false;
  std::vector<std::pair<double, double>> past;  // along and speed, each second: a fix is `late` old
  for (double t = 0; t < 7200 && along < path.length() - 1; t += 0.2) {
    double target = path.mps(along + v / 2) * pace;
    const bool inDark = tunnel && along >= from && along < until;
    if (inDark && darkFrom < 0) darkFrom = t, steady = v;
    if (tunnel && along > from - 250 && along < until) {
      // Drivers settle on a speed before the entrance; in there it is the tunnel's own traffic that decides.
      if (!inDark) steady = v;
      const double s = t - darkFrom;
      sway = 0.98 * sway + 0.03 * n01(rng);
      if (inDark) target = dark == kSlows && s > 8 ? 0.7 * steady : dark == kStops && s > 10 && s < 30 ? 0 : dark == kTraffic ? steady * std::exp(std::clamp(sway, -0.3, 0.3)) : steady;
    } else if (!tunnel && along > nextStop && v > 3) {
      stand = 25, nextStop = along + 1500;
    }
    if (stand > 0) target = 0, stand -= 0.2;
    v = std::max(0.0, v + std::clamp(target - v, -2.5 * 0.2, 1.8 * 0.2));
    along += v * 0.2;
    if (std::fmod(t + 1e-6, 1.0) > 0.1) continue;
    past.emplace_back(along, v);
    ex = 0.95 * ex + std::sqrt(1 - 0.95 * 0.95) * n01(rng) * ph.sigma;
    ey = 0.95 * ey + std::sqrt(1 - 0.95 * 0.95) * n01(rng) * ph.sigma;
    dm::GpsEstimate e;
    if (inDark) {
      e = filter.predict(t);
    } else {
      dm::GpsFix f;
      f.t = t;
      const double heading = path.bearing(along);
      f.pos = dm::destination(dm::destination(dm::destination(path.point(along), heading - 90, 2.5), 90, ex), 0, ey);
      f.accuracyM = ph.accuracy;
      f.speedMps = std::max(0.0, v + 0.25 * n01(rng));
      if (v > 0.5) f.bearingDeg = std::fmod(heading + ph.headingNoise * n01(rng) + 360, 360);
      e = filter.update(f);
    }
    if (!e.valid) continue;
    const dm::NavState s = nav.update(e);
    if (s.rerouted && !s.arrived) {
      ++sc.falseRoutes;
      if (list-- > 0) std::printf("  new route for nothing: %s, %s, %s, at %.5f,%.5f\n", trip.id.c_str(), ph.name, kDark[dark], path.point(along).lat, path.point(along).lon);
      return;
    }
    if (s.arrived) return;
    if (darkFrom >= 0 && !inDark) {
      // The last word before the signal came back.
      sc.atExit.push_back(moved), sc.share.push_back(100 * moved / (until - from));
      if (list > 0 && moved > 200) --list, std::printf("  %s, %s: %.0f m %s after %.0f s\n", trip.id.c_str(), kDark[dark], moved, ahead ? "ahead" : "behind", t - darkFrom);
      return;
    }
    if (inDark) {
      moved = std::fabs(s.match.alongM - along), ahead = s.match.alongM > along;
      if (std::fabs(t - darkFrom - 30) < 0.5) sc.after30.push_back(moved);
      continue;
    }
    if (tunnel) continue;
    if (t < 15) continue;
    sc.seconds += 1;
    // (15 m is as near as an ordinary phone gets, and some streets are drawn in pieces of a few metres.)
    // On the right road: the road the arrow stands on is the one the car is on, or was or will be within 25 m.
    const auto wayAt = [&](double m) { return route.ways[std::min(path.piece(std::clamp(m, 0.0, path.length())), route.ways.size() - 1)]; };
    const int64_t shown = wayAt(s.match.alongM);
    if (shown != wayAt(along) && shown != wayAt(along - 25) && shown != wayAt(along + 25)) sc.wrongRoad += 1;
    sc.speed.push_back(std::fabs(e.speedMps - v) * 2.236936);
    if (v < 0.05) {
      if (stoodAt < 0) stoodAt = t, stoodHeading = e.headingDeg, turned = 0;
      if (t - stoodAt > 3) {
        turned = std::max(turned, std::fabs(std::remainder(e.headingDeg - stoodHeading, 360.0)));
      }
    } else if (stoodAt >= 0) {
      sc.spun.push_back(turned), stoodAt = -1;
    }
  }
}

}  // namespace

int main(int argc, char** argv) {
  if (argc < 5) return std::fprintf(stderr, "usage: see the top of gps_check.cpp\n"), 2;
  const auto core = dm::RoutingCore::open(argv[1]);
  const auto ways = dm::WayTagsFile::open(argv[2]);
  const dm::Roadside side = dm::Roadside::read(argv[4]);
  size_t drives = 1000000;
  double maxKm = 1e9;
  int list = 5;
  std::string tunnelFile;
  for (int i = 5; i + 1 < argc; i += 2) {
    if (std::string(argv[i]) == "--drives") drives = std::stoul(argv[i + 1]);
    if (std::string(argv[i]) == "--max-km") maxKm = std::stod(argv[i + 1]);
    if (std::string(argv[i]) == "--tunnels") tunnelFile = argv[i + 1];
    if (std::string(argv[i]) == "--list") list = std::stoi(argv[i + 1]);
  }
  const sim::World w{*core, *ways, side, nullptr};
  std::vector<sim::Trip> trips;
  for (const sim::Trip& t : sim::readTrips(argv[3]))
    if (dm::distanceM(t.from, t.to) <= maxKm * 1000 && trips.size() < drives) trips.push_back(t);
  std::vector<std::pair<sim::Trip, Tunnel>> tunnels;
  if (!tunnelFile.empty()) {
    std::ifstream in(tunnelFile);
    for (std::string l; std::getline(in, l);) {
      std::stringstream ss(l);
      std::string f[10];
      for (auto& x : f) std::getline(ss, x, '\t');
      if (l[0] == '#' || f[9].empty()) continue;
      const auto at = [&](int k) { return dm::LatLon{std::stod(f[k]), std::stod(f[k + 1])}; };
      tunnels.push_back({{f[0], at(2), at(4)}, {at(6), at(8)}});
    }
  }
  int missed = 0;
  const auto mark = [&](const char* what, double got, double most) {
    if (got > most) ++missed;
    std::printf("  %-52s %7.2f  (at most %.4g)%s\n", what, got, most, got > most ? "  MISSED" : "");
  };
  for (const Phone& ph : kPhones) {
    Score sc;
    for (const auto& t : trips) drive(w, t, ph, kNone, nullptr, sc, list);
    std::printf("%s phone, %d drives, %.1f hours\n", ph.name, sc.drives, sc.seconds / 3600);
    mark("on the wrong road, % of the time", 100 * sc.wrongRoad / std::max(1.0, sc.seconds), 0.5);
    mark("speed off by, mph (95%)", pct(sc.speed, 0.95), 2);
    mark("standing: the arrow turns, degrees (95%)", pct(sc.spun, 0.95), 10);
    mark("new routes for nothing", sc.falseRoutes, 0);
  }
  for (Dark d : {kSteady, kTraffic, kSlows, kStops}) {
    if (tunnels.empty()) break;
    Score sc;
    for (const auto& [t, tunnel] : tunnels) drive(w, t, kPhones[0], d, &tunnel, sc, list);
    std::printf("tunnels, %s: %d drives; at the exit off by %.0f m (half), %.0f m (95%%), %.0f%% of the tunnel (95%%)\n", kDark[d], sc.drives, pct(sc.atExit, 0.5), pct(sc.atExit, 0.95), pct(sc.share, 0.95));
    if (d == kSteady) mark("after 30 s in the dark, metres (95%); aim: 40", pct(sc.after30, 0.95), 80);
    mark("new routes for nothing", sc.falseRoutes, 0);
  }
  std::printf(missed ? "FAIL (%d targets missed)\n" : "PASS (%d targets missed)\n", missed);
  return missed ? 1 : 0;
}
