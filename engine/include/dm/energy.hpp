#pragma once
// What it takes to drive a piece of road: rolling, the air, running the engine meanwhile, climbing, and stopping and starting again. For
// choosing between ways, and for spreading a driver's own range over hills and fast roads. It is a model of a usual vehicle of the kind and
// not of the driver's own, so it is only ever used to compare, never told in litres.

#include <algorithm>
#include <cmath>

#include "dm/road_rules.hpp"

namespace dm {

struct EnergyModel {
  double massKg = 1500, rolling = 0.011, dragM2 = 0.68;  // drag: coefficient times front
  double idleW = 2500;   // what it costs to keep running, as power at the wheels
  double regen = 0.0;    // how much of what braking takes comes back

  static EnergyModel of(const Vehicle& v, bool electric) {
    if (electric) return {1900, 0.011, 0.62, 700, 0.6};
    switch (v.kind) {
      case Vehicle::Motorbike: return {280, 0.02, 0.5, 900, 0};
      case Vehicle::Van: return {2500, 0.011, 1.6, 3500, 0};
      case Vehicle::Caravan: return {2700, 0.012, 2.6, 3500, 0};
      case Vehicle::Lorry: return {std::clamp(v.weightT, 3.5, 44.0) * 700, 0.007, 6.0, 9000, 0};
      default: return {};
    }
  }

  static constexpr double kG = 9.81, kAir = 1.2;

  // On the flat, for a metre at a steady `v` m/s.
  double perMetre(double v) const {
    v = std::max(v, 2.0);
    return rolling * massKg * kG + 0.5 * kAir * dragM2 * v * v + idleW / v;
  }
  // The least there can be, at the speed that suits it best: for the search's idea of what is still to come.
  double leastPerMetre() const { return perMetre(std::cbrt(idleW / (kAir * dragM2))); }
  // `up`: how much higher it ends. Rolling down gives back what it saves; what is over is braked away.
  double joules(double metres, double v, double up) const {
    const double e = perMetre(v) * metres + massKg * kG * up;
    return e >= 0 ? e : e * regen;
  }
  // Slowing from `in` for a corner or a junction, and up to `out` again.
  double corner(double in, double out, double turnDeg) const {
    if (turnDeg < 50.0) return 0.0;
    const double through = turnDeg > 80.0 ? 5.0 : 8.0, v = std::min(in, out);
    return v <= through ? 0.0 : 0.5 * massKg * (v * v - through * through) * (1 - regen);
  }
};

}  // namespace dm
