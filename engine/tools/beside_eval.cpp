// beside_eval CORE WAYS JOURNEYS.tsv ROADSIDE.tsv [--size N] [--seed S] [--list N] [--max-km K]
//
// Two roads side by side: does the app know which one the car is on? On each journey, places where another road leaves the route at a
// small angle (a slip road, a service road, a fork). Each is driven twice with the same receiver: once staying on the route, once
// taking the other road by mistake. Counted as wrong, second by second:
//  - staying: the app says the car has left, or plans a new route;
//  - leaving: the car is more than 8 m from the route, on another road, and the app still shows it on the old route.
// The receivers: a good one, a poor one, and one pushed steadily to one side (tall buildings, a cutting).

#include <chrono>
#include <cstdio>
#include <map>

#include "dm/gps_filter.hpp"
#include "dm/navigator.hpp"
#include "sim.hpp"

namespace {
struct Receiver { const char* name; double sigma, rho, accuracy, heading, side; };
const Receiver kReceivers[] = {{"good", 3, 0.95, 5, 3, 0}, {"poor", 7, 0.96, 12, 7, 0}, {"pushed 10 m aside", 3, 0.95, 6, 4, 10}};

struct Tally {
  int drives = 0, wrongLeft = 0, unseen = 0;
  double seconds = 0, wrong = 0;
  std::vector<double> late;
  void add(const Tally& o) { drives += o.drives, wrongLeft += o.wrongLeft, unseen += o.unseen, seconds += o.seconds, wrong += o.wrong, late.insert(late.end(), o.late.begin(), o.late.end()); }
};
}  // namespace

int main(int argc, char** argv) {
  if (argc < 5) return std::fprintf(stderr, "usage: see the top of beside_eval.cpp\n"), 2;
  const auto core = dm::RoutingCore::open(argv[1]);
  const auto ways = dm::WayTagsFile::open(argv[2]);
  const dm::Roadside side = dm::Roadside::read(argv[4]);
  size_t size = 60;
  unsigned seed = 1;
  int list = 0;
  double maxKm = 60;
  for (int i = 5; i + 1 < argc; i += 2) {
    const std::string o = argv[i];
    if (o == "--size") size = std::stoul(argv[i + 1]);
    if (o == "--seed") seed = static_cast<unsigned>(std::stoul(argv[i + 1]));
    if (o == "--list") list = std::stoi(argv[i + 1]);
    if (o == "--max-km") maxKm = std::stod(argv[i + 1]);
  }
  const sim::World w{*core, *ways, side, nullptr};
  auto trips = sim::readTrips(argv[3]);
  std::vector<sim::Trip> some;
  for (size_t k = 0; k < std::min(size, trips.size()); ++k) some.push_back(trips[k * trips.size() / std::min(size, trips.size())]);
  Tally stay[3], leave[3];
  double updateMs = 0, worstMs = 0;
  long updates = 0;
  for (size_t n = 0; n < some.size(); ++n) {
    if (dm::distanceM(some[n].from, some[n].to) > maxKm * 1000) continue;
    dm::Navigator plan(*core, *ways);
    plan.setRoadside(&side);
    std::string why;
    if (!plan.start(some[n].from, some[n].to, std::nan(""), &why)) continue;
    const dm::Route route = plan.route();
    const sim::Path path = sim::pathOf(route, *ways, some[n].to, &side);
    std::mt19937 rng(seed * 1000 + static_cast<unsigned>(n));
    for (int place = 0; place < 2; ++place) {
      sim::Path other;
      double leaveM = 0;
      if (!sim::detour(w, route, path.at, 600, path.length() - 400, rng, &other, &leaveM, 3, 30)) break;
      for (int rk = 0; rk < 3; ++rk) {
        const Receiver& rc = kReceivers[rk];
        const unsigned noise = rng();
        for (int off = 0; off < 2; ++off) {
          std::mt19937 r2(noise);
          std::normal_distribution<double> n01(0, 1);
          dm::Navigator nav(*core, *ways);
          nav.setRoadside(&side);
          nav.startWith(route, some[n].to);
          dm::GpsFilter filter;
          // Pushed towards the other road when staying, back to the route when leaving: the hard way round.
          const double aside = dm::bearingDeg(path.point(leaveM), other.point(std::min(60.0, other.length()))) - path.bearing(leaveM + 5);
          const double push = (std::remainder(aside, 360) > 0 ? 1 : -1) * (off ? -1 : 1) * rc.side;
          double along = std::max(0.0, leaveM - 500), v = path.mps(along), ex = rc.sigma * n01(r2), ey = rc.sigma * n01(r2), apartFrom = -1, noticed = -1;
          Tally t;
          t.drives = 1;
          const sim::Path* on = &path;
          for (double s = 0; s < 400; s += 1) {
            if (off && on == &path && along >= leaveM) on = &other, along -= leaveM;
            if (along >= on->length() - 5 || (on == &path && along > leaveM + 1200) || (on == &other && along > 1200)) break;
            const dm::LatLon at = on->point(along);
            ex = rc.rho * ex + std::sqrt(1 - rc.rho * rc.rho) * rc.sigma * n01(r2), ey = rc.rho * ey + std::sqrt(1 - rc.rho * rc.rho) * rc.sigma * n01(r2);
            const double way = on->bearing(along);
            dm::GpsFix f;
            f.t = s;
            f.pos = dm::destination(dm::destination(dm::destination(at, way + 90, push - 2.5), 90, ex), 0, ey);
            f.accuracyM = rc.accuracy;
            f.speedMps = std::max(0.0, v + 0.25 * n01(r2));
            f.bearingDeg = std::fmod(way + rc.heading * n01(r2) + 360, 360);
            const auto e = filter.update(f);
            const auto c0 = std::chrono::steady_clock::now();
            const auto st = nav.update(e);
            const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - c0).count();
            if (!st.rerouted) updateMs += ms, ++updates, worstMs = std::max(worstMs, ms);
            t.seconds += 1;
            if (!off && s > 8) {
              if (st.offRoute || st.rerouted) { if (!t.wrongLeft) t.wrongLeft = 1; if (noticed < 0) noticed = s; }
              if (noticed >= 0 && s < noticed + 20) t.wrong += 1;  // until the driver is right again
              if (noticed >= 0 && s >= noticed + 20) break;
            }
            if (off && on == &other) {
              double m = 0, d = 0;
              const bool any = sim::placeOn(path, at, way, &m, &d, leaveM - 50, leaveM + 2000);
              const bool apart = !any || d > 8;
              if (apart && apartFrom < 0) apartFrom = s;
              if (st.offRoute || st.rerouted) { noticed = s; break; }
              if (apart) t.wrong += 1;
              else if (apartFrom >= 0 && any && d < 3) { apartFrom = -2; break; }  // it runs back into the route: no harm done
            }
            const double to = on->mps(along + v);
            v += std::clamp(to - v, -2.5, 1.5);
            v = std::max(v, 1.0);
            along += v;
          }
          if (off && apartFrom == -1) continue;  // never apart
          if (off && apartFrom >= 0 && noticed >= 0) t.late.push_back(std::max(0.0, noticed - apartFrom));
          if (off && apartFrom >= 0 && noticed < 0) t.unseen = 1;
          if (list > 0 && ((!off && t.wrongLeft) || (off && (t.unseen || t.wrong > 12)))) {
            --list;
            const auto p = path.point(leaveM);
            std::printf("  %s %s %s at %.5f,%.5f: wrong for %.0f s\n", some[n].id.c_str(), rc.name, off ? "left, not seen" : "stayed, thought gone", p.lat, p.lon, t.wrong);
          }
          (off ? leave : stay)[rk].add(t);
        }
      }
    }
  }
  std::printf("%-20s | staying: drives, wrongly gone, %% of time | leaving: drives, seconds late half/95%%/most, never seen, %% of time\n", "receiver");
  Tally all;
  for (int k = 0; k < 3; ++k) {
    const auto& a = stay[k];
    const auto& b = leave[k];
    std::printf("%-20s | %4d %4d  %5.2f%% | %4d  %3.0f / %3.0f / %3.0f  %3d  %5.2f%%\n", kReceivers[k].name, a.drives, a.wrongLeft, 100 * a.wrong / std::max(1.0, a.seconds), b.drives, sim::pct(b.late, 0.5), sim::pct(b.late, 0.95),
                sim::pct(b.late, 1), b.unseen, 100 * b.wrong / std::max(1.0, b.seconds));
    all.add(a), all.add(b);
  }
  std::printf("all: %d drives, on the wrong road %.2f%% of the time; %.3f ms an update, at most %.1f\n", all.drives, 100 * all.wrong / std::max(1.0, all.seconds), updateMs / static_cast<double>(std::max(1l, updates)), worstMs);
  // A good receiver never makes it leave the route by itself; and a real departure is seen soon, by any of them.
  int missed = 0;
  const auto want = [&](const char* what, double is, double most) {
    if (is > most) ++missed, std::printf("TARGET MISSED: %s %.2f (at most %.2f)\n", what, is, most);
  };
  want("good receiver, thought gone, drives", stay[0].wrongLeft, 0);
  want("poor receiver, thought gone, % of drives", 100.0 * stay[1].wrongLeft / std::max(1, stay[1].drives), 1);
  want("pushed aside, thought gone, % of drives", 100.0 * stay[2].wrongLeft / std::max(1, stay[2].drives), 3);
  want("good receiver, seconds late (half)", sim::pct(leave[0].late, 0.5), 4);
  want("good receiver, seconds late (95%)", sim::pct(leave[0].late, 0.95), 25);
  want("never seen, % of drives", 100.0 * (leave[0].unseen + leave[1].unseen + leave[2].unseen) / std::max(1, leave[0].drives + leave[1].drives + leave[2].drives), 1);
  std::printf(missed ? "FAIL (%d targets missed)\n" : "PASS (%d targets missed)\n", missed);
  return missed ? 1 : 0;
}
