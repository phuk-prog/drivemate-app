#include "dm/trip_time.hpp"

#include <algorithm>
#include <cmath>
#include <iterator>

namespace dm {
namespace {

constexpr double kMile = 1609.344;

// Speed on the clear road, mph: what drivers do, not the limit. Cars average 31
// in free flow where the limit is 30, 51 on single carriageways with the 60
// limit and 69 on motorways (DfT speed compliance statistics 2021), but those
// are counted away from junctions, bends and parked cars.
double freeMph(const RoadPiece& p) {
  const int limit = p.speedLimitMph > 0 ? p.speedLimitMph : p.motorway ? 70 : 30;
  if (p.motorway) return limit * 0.985;
  if (limit <= 20) return 20.0;  // measured 21 to 25 where there are no bumps; bumps are counted apart
  if (limit <= 30) return p.kind == RoadKind::Minor ? 22.0 : 26.0;
  if (limit <= 40) return 35.0;
  if (p.dual) return limit * 0.93;
  if (limit <= 50) return p.kind == RoadKind::Minor ? 36.0 : 43.0;
  return p.kind == RoadKind::Minor ? 36.0 : 47.0;
}

// Usual delay from other traffic, seconds a mile, averaged over the day. What
// lights and junctions cost is counted where they are, not here.
double trafficDelayPerMile(const RoadPiece& p) {
  if (p.motorway) return 9.0;
  const int limit = p.speedLimitMph > 0 ? p.speedLimitMph : 30;
  if (p.kind == RoadKind::Minor) return 6.0;
  if (limit <= 40) return p.kind == RoadKind::ARoad ? 30.0 : 20.0;
  return p.dual ? 9.0 : 14.0;
}

// Average cost of each, seconds, averaged over the day: many are green or clear.
constexpr double kLightsS = 15.0, kRoundaboutS = 7.0, kMiniRoundaboutS = 4.0, kLeftS = 5.0, kRightS = 9.0,
                 kCrossingS = 1.5;
// These cost the same at any hour: slowing for them and picking up again.
constexpr double kHumpS = 1.5, kTurnSlowS = 3.0;

}  // namespace

double typicalBusyness(int weekday, double hour) {
  // (hour, factor), straight lines between. Weekday periods average to the published ones.
  static constexpr double kWeekday[][2] = {{0, 0.35}, {5, 0.35}, {6.5, 0.70}, {7.5, 1.15}, {8.5, 1.30}, {9.5, 1.10},
                                           {11, 1.03}, {14.5, 1.08}, {15.5, 1.20}, {16.5, 1.38}, {17.3, 1.50},
                                           {18.2, 1.35}, {19, 1.00}, {20.5, 0.58}, {22, 0.40}, {24, 0.35}};
  static constexpr double kWeekend[][2] = {{0, 0.35}, {7, 0.35}, {9, 0.60}, {11, 0.95}, {16, 0.95},
                                           {18, 0.80}, {20, 0.55}, {22, 0.40}, {24, 0.35}};
  hour = std::clamp(hour, 0.0, 24.0);
  auto at = [&](const auto& table) {
    for (size_t i = 1; i < std::size(table); ++i)
      if (hour <= table[i][0]) {
        const double f = (hour - table[i - 1][0]) / (table[i][0] - table[i - 1][0]);
        return table[i - 1][1] + f * (table[i][1] - table[i - 1][1]);
      }
    return table[std::size(table) - 1][1];
  };
  return weekday >= 5 ? at(kWeekend) : at(kWeekday);
}

double learnedPace(const std::vector<double>& ratios) {
  std::vector<double> v;
  for (double x : ratios)
    if (x > 0.6 && x < 1.9) v.push_back(x);  // beyond that the driver stopped off, or it is a mistake
  // On six real drives an early guess from the others made times worse, not better: wait for a pattern.
  if (v.size() < 8) return 1.0;
  std::sort(v.begin(), v.end());
  const size_t n = v.size();
  const double middle = n % 2 ? v[n / 2] : (v[n / 2 - 1] + v[n / 2]) / 2;
  return std::clamp(1.0 + (middle - 1.0) * static_cast<double>(n) / static_cast<double>(n + 8), 0.85, 1.35);
}

std::vector<double> driveTiming(const Route& r, const Guidance& g, const TripConditions& c) {
  const auto busyAt = [&](double s) {
    if (c.minute < 0.0) return c.busyness;
    const double m = std::fmod(c.minute + s / 60.0, 7 * 1440.0);
    return typicalBusyness(static_cast<int>(m / 1440.0), std::fmod(m, 1440.0) / 60.0);
  };
  auto elapsed = r.elapsedS;
  if (elapsed.size() != g.pointAtM.size() || g.pieces.size() + 1 != elapsed.size()) return elapsed;
  std::vector<double> pause(elapsed.size(), 0.0), wait(elapsed.size(), 0.0);  // the same at any hour; longer when it is busy
  auto pointNear = [&](double atM) {
    const auto it = std::lower_bound(g.pointAtM.begin(), g.pointAtM.end(), atM - 0.01);
    return static_cast<size_t>(std::min<std::ptrdiff_t>(it - g.pointAtM.begin(), static_cast<std::ptrdiff_t>(pause.size()) - 1));
  };
  for (const Step& s : g.steps) {
    double held = 0.0, slow = 0.0;
    switch (s.type) {
      case Maneuver::Roundabout: held = kRoundaboutS; slow = kTurnSlowS; break;
      case Maneuver::MiniRoundabout: held = kMiniRoundaboutS; slow = kTurnSlowS; break;
      case Maneuver::Left: case Maneuver::SharpLeft: held = kLeftS; slow = kTurnSlowS; break;
      case Maneuver::Right: case Maneuver::SharpRight: case Maneuver::UTurn: held = kRightS; slow = kTurnSlowS; break;
      default: break;
    }
    // At lights the wait is the lights'.
    for (double at : g.signalsAtM)
      if (at > s.atM - 40.0 && at < std::max(s.atM, s.leaveAtM) + 20.0) held = 0.0;
    wait[static_cast<size_t>(s.point)] += held;
    pause[static_cast<size_t>(s.point)] += slow;
  }
  // A junction has a light for each stop line; within 60 m they are one wait.
  double last = -1e9;
  for (double at : g.signalsAtM) {
    if (at - last < 60.0) continue;
    last = at;
    wait[pointNear(at)] += kLightsS;
  }
  for (double at : g.crossingsAtM) wait[pointNear(at)] += kCrossingS;
  for (double at : g.humpsAtM) pause[pointNear(at)] += kHumpS;
  for (size_t i = 1; i < elapsed.size(); ++i) {
    const RoadPiece& p = g.pieces[i - 1];
    const double miles = (g.pointAtM[i] - g.pointAtM[i - 1]) / kMile;
    const double busyness = busyAt(elapsed[i - 1]);
    const double router = r.elapsedS[i] - r.elapsedS[i - 1];
    // The router knows slow tracks and ferries; anything it has slower stays.
    const double moving = std::max(router, miles * (3600.0 / freeMph(p) + trafficDelayPerMile(p) * busyness));
    elapsed[i] = elapsed[i - 1] + (moving + pause[i] + wait[i] * busyness) * c.pace;
  }
  return elapsed;
}

}  // namespace dm
