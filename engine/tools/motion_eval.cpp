// motion_eval CORE WAYS TUNNELS.tsv ROADSIDE.tsv,... [--set tune|score|all] [--seed S] [--times N] [--phone NAME] [--plant MISTAKE] [--list N]
//
// Does the phone's accelerometer and gyroscope help where there is no GPS? The real UK tunnels, driven with a pretend phone
// (phone_sim.hpp says what is in it and what it cannot prove). Each drive is followed twice at the same time, by an app
// without the sensors ("before") and by one with them ("after"): same car, same GPS.
// Half of the tunnels (by road) are for tuning, the other half only for the score.
// --plant puts a mistake into the sensors, to see that the test notices and the app does not fall for it.

#include <cstdio>
#include <fstream>
#include <map>
#include <set>
#include <sstream>

#include "dm/gps_filter.hpp"
#include "dm/navigator.hpp"
#include "phone_sim.hpp"
#include "sim.hpp"

namespace {

using sim::pct;

using sim::operator+, sim::operator-, sim::operator*;

enum Dark { kSteady, kTraffic, kSpeedsUp, kSlows, kQueue, kStopGo, kDarks };
const char* kDark[] = {"steady", "ordinary traffic", "speeds up", "slows down", "queue: stops once", "stop and go"};

double kMapDeg = 3;

struct Tunnel {
  std::string name;
  sim::Trip trip;
  dm::LatLon in, out;
  dm::Route route;
  sim::Path path;
  double from = -1, until = -1;
};

struct Side {
  std::vector<double> after30, atExit, most, speed, share;  // share: metres out at the exit for each km of tunnel
};
struct Score {
  int drives = 0, falseRoutes = 0, used = 0;
  Side before, after;
};

struct Drive {
  sim::Truth tr;
  std::vector<double> along;  // -1 before the route begins
  size_t start = 0, darkFrom = 0, darkTo = 0;
};

// The car, from some minutes before the route to the end of the tunnel.
Drive car(const Tunnel& tn, Dark dark, std::mt19937& rng) {
  std::normal_distribution<double> n01(0, 1);
  std::uniform_real_distribution<double> u(0, 1);
  Drive d;
  const double pace = std::exp(0.1 * n01(rng)), heading = M_PI / 2 - tn.path.bearing(0) * M_PI / 180;
  double v = 0, a = 0, psi = 0;
  const auto move = [&](double target, double brake, double pull) {
    const double want = std::clamp((target - v) / 0.8, -brake, pull);
    a += (want - a) * sim::kStep / 0.4;
    if (v <= 0 && a < 0) a = 0;
    v += a * sim::kStep;
    if (v < 0.02 && target <= 0) v = 0, a = 0;
    v = std::max(0.0, v);
  };
  const auto put = [&](double slope) { d.tr.v.push_back(v), d.tr.a.push_back(a), d.tr.psi.push_back(psi), d.tr.slope.push_back(slope); };
  // Hills: a new slope every 250 m or so, eased from one to the next.
  double h0 = 0, h1 = 0.02 * n01(rng), hAt = 0, hLen = 250;
  const auto hills = [&](double m) {
    while (m > hAt + hLen) hAt += hLen, h0 = h1, h1 = std::clamp(0.022 * n01(rng), -0.07, 0.07), hLen = 120 + 300 * u(rng);
    const double f = std::clamp((m - hAt) / hLen, 0.0, 1.0);
    return h0 + (h1 - h0) * f * f * (3 - 2 * f);
  };
  // The way here. One in five has only just set off.
  const double lead = u(rng) < 0.2 ? 0 : 60 + 420 * u(rng);
  double m = 0, cruise = 13, until = 0, turning = 0, turnFor = 0;
  for (double t = 0; t < lead; t += sim::kStep) {
    if (t >= until) {
      until = t + 10 + 50 * u(rng);
      cruise = u(rng) < 0.2 ? 0 : 7 + 22 * u(rng);
      if (cruise == 0) until = t + 8 + 25 * u(rng);
      else if (cruise < 14 && u(rng) < 0.6) turnFor = 4 + 4 * u(rng), turning = (u(rng) < 0.5 ? -1 : 1) * 1.57 / turnFor;
      else turnFor = 10, turning = 0.02 * n01(rng);
    }
    double target = lead - t < 12 ? tn.path.mps(0) * pace : cruise;
    if (turnFor > 0 && std::fabs(turning) > 0.1) target = std::min(target, 7.0);
    move(target, 2.0, 1.5);
    if (turnFor > 0 && v > 2 && (std::fabs(turning) < 0.1 || v < 9)) psi += turning * sim::kStep, turnFor -= sim::kStep;
    m += v * sim::kStep;
    put(hills(m)), d.along.push_back(-1);
  }
  // The end of that points the way the route begins.
  for (double& x : d.tr.psi) x += heading - psi;
  psi = heading;
  d.start = d.tr.v.size();
  // The slopes of the tunnel: under a river (down, level, up), through a hill (one slope), under a junction (down and up).
  const double from = tn.from, end = tn.until, len = end - from, kind = u(rng), g1 = 0.03 + 0.03 * u(rng), g2 = 0.03 + 0.03 * u(rng), hill = std::clamp(0.02 * n01(rng), -0.05, 0.05);
  const auto ease = [](double x, double lo, double hi) { const double f = std::clamp((x - lo) / (hi - lo), 0.0, 1.0); return f * f * (3 - 2 * f); };
  const auto slopeAt = [&](double x) {
    const double out = hills(m + x), in = ease(x, from - 160, from - 20) * (1 - ease(x, end + 10, end + 120));
    const double curve = std::min(120.0, 0.25 * len);
    const double inside = kind < 0.45   ? -g1 * (1 - ease(x, from + 0.35 * len - curve, from + 0.35 * len)) + g2 * ease(x, from + 0.65 * len, from + 0.65 * len + curve)
                          : kind < 0.8 ? hill
                                       : -g1 + (g1 + g2) * ease(x, from + 0.5 * len - curve / 2, from + 0.5 * len + curve / 2);
    return out * (1 - in) + inside * in;
  };
  double along = 0, steady = 0, darkFrom = -1, sway = 0, drift = 0, wrong = 0;
  const double when = (dark == kSpeedsUp ? 0 : 3) + 14 * u(rng), to = dark == kSpeedsUp ? 1.2 + 0.35 * u(rng) : 0.4 + 0.45 * u(rng);
  const double brake = 0.5 + 2.3 * u(rng), pull = 0.4 + 1.4 * u(rng), stand = 8 + 50 * u(rng);
  double phaseUntil = when, creep = 0;
  bool standing = false;
  for (double t = 0; t < 1500; t += sim::kStep) {
    const bool inside = along >= from && along < end;
    if (along >= end) break;
    double target = std::min(33.0, tn.path.mps(along + v / 2) * pace), br = 2.5, pu = 1.8;
    if (!inside && along > from - 250) steady = v;
    if (inside) {
      if (darkFrom < 0) darkFrom = t, steady = std::max(5.0, v), d.darkFrom = d.tr.v.size();
      const double s = t - darkFrom;
      drift += -drift * sim::kStep / 15 + 0.015 * std::sqrt(2 * sim::kStep / 15) * n01(rng);
      sway += -sway * sim::kStep / 10 + 0.15 * std::sqrt(2 * sim::kStep / 10) * n01(rng);
      target = steady * std::exp(drift);
      if (dark == kTraffic) target = steady * std::exp(std::clamp(sway, -0.35, 0.3));
      if (dark == kSpeedsUp && s > when) target = std::min(33.0, steady * to), pu = pull;
      if (dark == kSlows && s > when) target = steady * to, br = brake;
      if (dark == kQueue && s > when && s < when + steady / brake + stand) target = 0, br = brake;
      if (dark == kStopGo && s > when) {
        if (s > phaseUntil) standing = !standing, phaseUntil = s + (standing ? 6 + 14 * u(rng) : 6 + 16 * u(rng)), creep = standing ? 0 : 2 + 7 * u(rng);
        target = creep, br = brake;
      }
    }
    move(target, br, pu);
    along += v * sim::kStep;
    // The road's bend, eased as a car takes it.
    double x = 0, y = 0;
    for (double k = -15; k <= 15; k += 5) {
      const double b = M_PI / 2 - tn.path.bearing(std::clamp(along + k, 0.0, tn.path.length())) * M_PI / 180;
      x += std::cos(b), y += std::sin(b);
    }
    // The map draws a road under the ground by hand, and cars weave: some degrees, the same for 60 m or so.
    wrong += -wrong * v * sim::kStep / 60 + kMapDeg * M_PI / 180 * std::sqrt(2 * v * sim::kStep / 60) * n01(rng);
    const double step = std::remainder(std::atan2(y, x) + wrong - psi, 2 * M_PI);
    // (The map's corners are sharp; no car is pushed sideways by more than this.)
    const double most = 3.5 / std::max(1.0, v) * sim::kStep;
    psi += std::clamp(step * std::min(1.0, v * sim::kStep / 8), -most, most);
    put(slopeAt(along)), d.along.push_back(along);
  }
  d.darkTo = d.tr.v.size();
  return d;
}

void plant(std::vector<sim::Reading>& r, const std::string& what, double dark) {
  for (size_t i = 0; i < r.size(); ++i) {
    auto& x = r[i];
    if (what == "gyro-backwards") x.gyro = x.gyro * -1.0;
    if (what == "gyro-in-degrees") x.gyro = x.gyro * 57.3;
    if (what == "axes-swapped") std::swap(x.gyro[0], x.gyro[1]);
    if (what == "in-g") x.acc = x.acc * (1 / 9.81);
    if (what == "no-gravity") x.acc = x.acc - sim::V3{0, 0, 9.81};
    if (what == "late") x.t -= 3;
    if (what == "stuck") x.acc = r[0].acc, x.gyro = r[0].gyro;
    if (what == "nonsense" && i % 97 == 0) x.acc[1] = std::nan("");
    if (what == "wild" && i % 50 < 3) x.acc[0] += 60;
  }
  // Gone, or changed, just as the tunnel begins: what was learnt no longer holds.
  if (what == "stops-inside") std::erase_if(r, [&](const sim::Reading& x) { return x.t > dark + 5; });
  if (what == "offset-inside")
    for (auto& x : r) if (x.t > dark + 2) x.acc = x.acc + sim::V3{1, 1, 0};
}

void follow(const sim::World& w, const Tunnel& tn, const Drive& d, const std::vector<sim::Reading>& readings, bool cheap, std::mt19937& rng, Score& sc, int& list, const char* label) {
  std::normal_distribution<double> n01(0, 1);
  std::uniform_real_distribution<double> u(0, 1);
  // Some receivers go on for a few seconds, guessing; and the speed they give is a little old.
  const double tail = u(rng) < 0.35 ? 1 + 3 * u(rng) : 0, lag = 0.6 * u(rng), sigma = cheap ? 8 : 4;
  dm::Navigator nav[2] = {dm::Navigator(w.core, w.ways), dm::Navigator(w.core, w.ways)};
  dm::GpsFilter filter[2];
  for (auto& n : nav) n.startWith(tn.route, tn.trip.to);
  // The places before the route begins, worked back from there.
  std::vector<std::array<double, 2>> back(d.start + 1);
  for (size_t i = d.start; i-- > 0;) back[i] = {back[i + 1][0] - d.tr.v[i] * std::cos(d.tr.psi[i]) * sim::kStep, back[i + 1][1] - d.tr.v[i] * std::sin(d.tr.psi[i]) * sim::kStep};
  double ex = 0, ey = 0, moved[2] = {0, 0}, most[2] = {0, 0};
  size_t fed = 0;
  dm::GpsFix lastFix;
  bool used = false;
  double s = 0;
  const size_t second = 50, first = d.start % second;
  for (size_t i = first; i < d.darkTo; i += second) {
    const double t = static_cast<double>(i) * sim::kStep, v = d.tr.v[i];
#ifndef DM_NO_MOTION
    for (; fed < readings.size() && readings[fed].t <= t; ++fed) {
      const auto& r = readings[fed];
      if (r.gyro != sim::V3{0, 0, 0}) filter[1].gyroscope(r.t, r.gyro);
      filter[1].accelerometer(r.t, r.acc);
    }
#endif
    ex = 0.95 * ex + std::sqrt(1 - 0.95 * 0.95) * n01(rng) * sigma;
    ey = 0.95 * ey + std::sqrt(1 - 0.95 * 0.95) * n01(rng) * sigma;
    const bool dark = i >= d.darkFrom;
    s = (static_cast<double>(i) - static_cast<double>(d.darkFrom)) * sim::kStep;
    dm::GpsFix f;
    f.t = t;
    const double heading = std::fmod(450 - d.tr.psi[i] * 180 / M_PI + 3600, 360);
    if (!dark) {
      dm::LatLon p = i < d.start ? dm::destination(dm::destination(tn.path.point(0), 90, back[i][0]), 0, back[i][1]) : tn.path.point(d.along[i]);
      f.pos = dm::destination(dm::destination(dm::destination(p, heading - 90, 2.5), 90, ex), 0, ey);
      f.accuracyM = cheap ? 12 : 6;
      f.speedMps = std::max(0.0, d.tr.v[i - std::min(i, static_cast<size_t>(lag / sim::kStep))] + (cheap ? 0.4 : 0.25) * n01(rng));
      if (v > 0.5) f.bearingDeg = std::fmod(heading + (cheap ? 8 : 3) * n01(rng) + 360, 360);
      lastFix = f;
    } else if (s < tail) {
      f = lastFix;
      f.t = t;
      f.pos = dm::destination(lastFix.pos, std::isnan(lastFix.bearingDeg) ? 0 : lastFix.bearingDeg, lastFix.speedMps * (t - lastFix.t));
      f.accuracyM = lastFix.accuracyM + 8 * (t - lastFix.t);
    }
    const bool fix = !dark || s < tail;
    for (int k = 0; k < 2; ++k) {
      const dm::GpsEstimate e = fix ? filter[k].update(f) : filter[k].predict(t);
      if (i < d.start || !e.valid) continue;
      const dm::NavState n = nav[k].update(e);
      if (n.rerouted) {
        if (k == 1) ++sc.falseRoutes;
        return;
      }
      if (!dark) continue;
      Side& sd = k ? sc.after : sc.before;
      moved[k] = std::fabs(n.match.alongM - d.along[i]);
      most[k] = std::max(most[k], moved[k]);
      if (std::fabs(s - 30) < 0.5) sd.after30.push_back(moved[k]);
      sd.speed.push_back(std::fabs(e.speedMps - v) * 2.236936);
#ifndef DM_NO_MOTION
      if (k && std::isfinite(e.sensedMps)) used = true;
#endif
    }
  }
  ++sc.drives, sc.used += used;
  sc.before.atExit.push_back(moved[0]), sc.after.atExit.push_back(moved[1]);
  const double km = (tn.until - tn.from) / 1000;
  sc.before.share.push_back(moved[0] / km), sc.after.share.push_back(moved[1] / km);
  sc.before.most.push_back(most[0]), sc.after.most.push_back(most[1]);
  if (list > 0 && moved[1] > std::max(100.0, 1.2 * moved[0])) --list, std::printf("   %s, %s: %.0f m at the exit, without %.0f m, after %.0f s%s\n", tn.trip.id.c_str(), label, moved[1], moved[0], s, used ? "" : " (not used)");
}

}  // namespace

int main(int argc, char** argv) {
  if (argc < 5) return std::fprintf(stderr, "usage: see the top of motion_eval.cpp\n"), 2;
  const auto core = dm::RoutingCore::open(argv[1]);
  const auto ways = dm::WayTagsFile::open(argv[2]);
  const dm::Roadside side = dm::Roadside::read(argv[4]);
  std::string set = "score", only, mistake;
  unsigned seed = 1;
  int times = 3, list = 0, row = -1;
  std::string tunnel;
  for (int i = 5; i + 1 < argc; i += 2) {
    const std::string o = argv[i], x = argv[i + 1];
    if (o == "--set") set = x;
    if (o == "--seed") seed = static_cast<unsigned>(std::stoul(x));
    if (o == "--times") times = std::stoi(x);
    if (o == "--phone") only = x;
    if (o == "--plant") mistake = x;
    if (o == "--list") list = std::stoi(x);
    if (o == "--only") tunnel = x;
    if (o == "--map-off") kMapDeg = std::stod(x);
    if (o == "--row") row = std::stoi(x);
  }
  const sim::World w{*core, *ways, side, nullptr};
  std::vector<Tunnel> tunnels;
  std::set<std::string> names;
  {
    std::ifstream in(argv[3]);
    for (std::string l; std::getline(in, l);) {
      std::stringstream ss(l);
      std::string f[10];
      for (auto& x : f) std::getline(ss, x, '\t');
      if (l[0] == '#' || f[9].empty()) continue;
      const auto at = [&](int k) { return dm::LatLon{std::stod(f[static_cast<size_t>(k)]), std::stod(f[static_cast<size_t>(k) + 1])}; };
      Tunnel t{f[0].substr(f[0].find('-') + 1), {f[0], at(2), at(4)}, at(6), at(8), {}, {}};
      if (t.name.rfind("TunnelRoad", 0) == 0) t.name = "TunnelRoad";
      if (t.name.find("Mersey") != std::string::npos) t.name = "MerseyTunnel";
      dm::Navigator nav(*core, *ways);
      std::string why;
      if (!nav.start(t.trip.from, t.trip.to, std::nan(""), &why)) continue;
      t.route = nav.route();
      t.path = sim::pathOf(t.route, *ways, t.trip.to, &side);
      for (double m = 0; m < t.path.length(); m += 5) {
        if (t.from < 0 && dm::distanceM(t.path.point(m), t.in) < 15) t.from = m;
        if (t.from >= 0 && t.until < 0 && dm::distanceM(t.path.point(m), t.out) < 15) t.until = m;
      }
      if (t.from < 300 || t.until < t.from + 250) continue;
      names.insert(t.name);
      tunnels.push_back(std::move(t));
    }
  }
  std::erase_if(tunnels, [&](const Tunnel& t) {
    const bool tune = std::distance(names.begin(), names.find(t.name)) % 2 == 0;
    return set != "all" && tune != (set == "tune");
  });
  std::printf("%zu tunnels (%s), %d times each, seed %u%s%s\n", tunnels.size(), set.c_str(), times, seed, mistake.empty() ? "" : ", planted: ", mistake.c_str());
  int missed = 0;
  const auto run = [&](const char* title, const sim::PhoneMake& ph, sim::Hold hold, bool cheapGps) {
    if (!only.empty() && std::string(title).find(only) == std::string::npos) return;
    std::printf("\n%s\n%-18s %6s %5s | 30 s in: half, 95%%      | at the exit: half, 95%%   | the most: 95%%  | speed, mph 95%%\n", title, "", "drives", "used");
    for (int k = 0; k < kDarks; ++k) {
      if (row >= 0 && k != row) continue;
      Score sc;
      for (size_t n = 0; n < tunnels.size(); ++n) {
        if (!tunnel.empty() && tunnels[n].trip.id != tunnel) continue;
        for (int r = 0; r < times; ++r) {
          std::seed_seq sq{seed, static_cast<unsigned>(n), static_cast<unsigned>(r), static_cast<unsigned>(k), static_cast<unsigned>(hold), static_cast<unsigned>(&ph - sim::kMakes)};
          std::mt19937 rng(sq);
          const Drive d = car(tunnels[n], static_cast<Dark>(k), rng);
          if (d.darkFrom == 0 || d.darkTo <= d.darkFrom) continue;
          const sim::Car c = sim::Car::any(rng);
          const double tunnelRoad = 0.5 + 0.8 * std::uniform_real_distribution<double>(0, 1)(rng);
          auto readings = sim::sense(d.tr, c, ph, hold, d.darkFrom, d.darkTo, rng, tunnelRoad);
          plant(readings, mistake, static_cast<double>(d.darkFrom) * sim::kStep);
          follow(w, tunnels[n], d, readings, cheapGps, rng, sc, list, kDark[k]);
        }
      }
      const auto two = [](const std::vector<double>& b, const std::vector<double>& a, double q) {
        char s[32];
        std::snprintf(s, sizeof s, "%3.0f > %3.0f", pct(b, q), pct(a, q));
        return std::string(s);
      };
      std::printf("%-18s %6d %4d%% | %s   %s | %s   %s | %s | %s%s\n", kDark[k], sc.drives, 100 * sc.used / std::max(1, sc.drives), two(sc.before.after30, sc.after.after30, 0.5).c_str(), two(sc.before.after30, sc.after.after30, 0.95).c_str(),
                  two(sc.before.atExit, sc.after.atExit, 0.5).c_str(), two(sc.before.atExit, sc.after.atExit, 0.95).c_str(), two(sc.before.most, sc.after.most, 0.95).c_str(), two(sc.before.speed, sc.after.speed, 0.95).c_str(),
                  sc.falseRoutes ? "  NEW ROUTES FOR NOTHING" : "");
      const auto near = [](const std::vector<double>& v) { return v.empty() ? 0.0 : 100.0 * static_cast<double>(std::count_if(v.begin(), v.end(), [](double x) { return x <= 40; })) / static_cast<double>(v.size()); };
      std::printf("  for each km: half %s m, 95%% %s m; within 40 m %.0f > %.0f%%\n", two(sc.before.share, sc.after.share, 0.5).c_str(), two(sc.before.share, sc.after.share, 0.95).c_str(), near(sc.before.share), near(sc.after.share));
      if (sc.falseRoutes) ++missed;
      // The target, and never worse than without.
      if (mistake.empty() && hold == sim::Hold::Fixed && std::string(ph.name) == "usual" && k == kSteady && pct(sc.after.after30, 0.95) > 40) ++missed, std::printf("  TARGET MISSED: 40 m after 30 s\n");
      if (pct(sc.after.atExit, 0.95) > 1.1 * pct(sc.before.atExit, 0.95) + 5) ++missed, std::printf("  WORSE than without the sensors\n");
    }
  };
  run("usual phone, fixed", sim::kMakes[0], sim::Hold::Fixed, false);
  run("cheap phone, fixed", sim::kMakes[1], sim::Hold::Fixed, true);
  run("cheap phone with no gyroscope, fixed", sim::kMakes[2], sim::Hold::Fixed, true);
  run("usual phone, picked up up to a minute before", sim::kMakes[0], sim::Hold::PickedUpBefore, false);
  run("usual phone, picked up in the tunnel", sim::kMakes[0], sim::Hold::PickedUpInside, false);
  run("usual phone, loose: slides round", sim::kMakes[0], sim::Hold::Slides, false);
  run("phone without sensors", sim::kMakes[3], sim::Hold::Fixed, false);
  std::printf(missed ? "\nFAIL (%d missed)\n" : "\nPASS (%d missed)\n", missed);
  return missed ? 1 : 0;
}
