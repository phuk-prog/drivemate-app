#pragma once
// A pretend phone in a pretend car: what its accelerometer and gyroscope would say on a drive, errors and all.
//
// The car moves in three dimensions (hills, bends, leaning back as it speeds up, bouncing on its springs) and the phone is
// fixed to it at any angle. Its sensors are then given the errors of real ones. Where the figures come from:
//  [M] measured on five phones, Sensors 2023, pmc.ncbi.nlm.nih.gov/articles/PMC10490716: accelerometer offset 0.02-0.21 m/s2,
//      scale 0.1-0.7%, noise 0.001-0.008 m/s2 per root Hz; gyroscope offset 0.0006-0.0066 rad/s, scale 0.05-2.6% (one 12%),
//      noise 0.0002-0.0015 rad/s per root Hz
//  [K] six phones of an older, cheap kind, Sensors 2016, PMC4813876: offsets to 0.4 m/s2 and 0.02 rad/s, drifting by up to
//      0.04 m/s2 and 0.0015 rad/s an hour with warmth, most of it in the first half hour
//  [B] Bosch BMI270 data sheet: offsets 0.2 m/s2 and 0.009 rad/s, changing by 0.0025 m/s2 and 0.00035 rad/s a degree
//  [A] what Android demands of any phone (Compatibility Definition, 7.3): 50 Hz or more, noise at most 0.05 m/s2, time steps
//      that should vary by less than 3%
//  [S] SmartLoc, arxiv.org/abs/1310.8187: the variance of a phone's acceleration in a car is about 0.4-0.6 driving, 0.01 standing
//  [V] ride measured with phones, PMC13709066: springs at 0.9-1.8 Hz, wheels at 11-13 Hz, more at 25-40 Hz; 0.15-0.8 m/s2
//  [T] EU 2004/54: no more than 5% in a new road tunnel; older ones reach 6%
// The body's lean (2-4 degrees per g along, 3-6 across), the holder's shake and a hand's movement are the author's own guesses.
// It is a model, not a phone: it can show that the method fails, not that it works on the road.

#include <algorithm>
#include <array>
#include <cmath>
#include <random>
#include <vector>

#include "dm/geo.hpp"

namespace sim {

using V3 = std::array<double, 3>;
using M3 = std::array<double, 9>;  // rows

inline V3 operator+(V3 a, V3 b) { return {a[0] + b[0], a[1] + b[1], a[2] + b[2]}; }
inline V3 operator-(V3 a, V3 b) { return {a[0] - b[0], a[1] - b[1], a[2] - b[2]}; }
inline V3 operator*(V3 a, double k) { return {a[0] * k, a[1] * k, a[2] * k}; }
inline V3 times(const M3& m, V3 v) { return {m[0] * v[0] + m[1] * v[1] + m[2] * v[2], m[3] * v[0] + m[4] * v[1] + m[5] * v[2], m[6] * v[0] + m[7] * v[1] + m[8] * v[2]}; }
inline V3 timesT(const M3& m, V3 v) { return {m[0] * v[0] + m[3] * v[1] + m[6] * v[2], m[1] * v[0] + m[4] * v[1] + m[7] * v[2], m[2] * v[0] + m[5] * v[1] + m[8] * v[2]}; }
inline M3 mul(const M3& a, const M3& b) {
  M3 r{};
  for (int i = 0; i < 3; ++i)
    for (int j = 0; j < 3; ++j)
      for (int k = 0; k < 3; ++k) r[static_cast<size_t>(i * 3 + j)] += a[static_cast<size_t>(i * 3 + k)] * b[static_cast<size_t>(k * 3 + j)];
  return r;
}
// The turn by a small or large angle about an axis (radians times the unit axis).
inline M3 turn(V3 w) {
  const double a = std::sqrt(w[0] * w[0] + w[1] * w[1] + w[2] * w[2]);
  if (a < 1e-12) return {1, 0, 0, 0, 1, 0, 0, 0, 1};
  const double x = w[0] / a, y = w[1] / a, z = w[2] / a, c = std::cos(a), s = std::sin(a), t = 1 - c;
  return {t * x * x + c, t * x * y - s * z, t * x * z + s * y, t * x * y + s * z, t * y * y + c, t * y * z - s * x, t * x * z - s * y, t * y * z + s * x, t * z * z + c};
}

constexpr double kStep = 0.02;  // the car, 50 times a second
constexpr double kG = 9.81;

// The car, step by step: speed, change of speed, direction (radians, anticlockwise from east), slope ahead and to the side.
struct Truth {
  std::vector<double> v, a, psi, slope;
};

struct Car {
  double leanBack, leanOut;             // radians per m/s2
  double shake;                         // m/s2 at 50 km/h, up and down
  double idle;                          // m/s2 standing, engine running; 0: electric, or it stops at the lights
  double gust = 0;                      // standing: others going by
  static Car any(std::mt19937& rng) {
    std::uniform_real_distribution<double> u(0, 1);
    Car c;
    c.leanBack = (2 + 2 * u(rng)) * M_PI / 180 / kG;
    c.leanOut = (3 + 3 * u(rng)) * M_PI / 180 / kG;
    c.shake = 0.55 * std::exp(0.35 * std::normal_distribution<double>(0, 1)(rng));
    c.idle = u(rng) < 0.35 ? 0 : 0.03 + 0.12 * u(rng);
    c.gust = 0.02 * u(rng);
    return c;
  }
};

enum class Hold { Fixed, PickedUpBefore, PickedUpInside, Slides };

struct PhoneMake {
  const char* name;
  double accOffset, accScale, accNoise, gyroOffset, gyroScale, gyroNoise;  // offsets and scales: 1 sigma; noise in one reading
  double warmth;     // how far the offsets drift, against [K]
  double jitter;     // of the time between readings, as a share
  double stalls;     // a minute: 0.1-0.4 s with nothing
  double holder;     // rad/s: how much the holder shakes at speed
  bool gyro, sensors;
};
inline const PhoneMake kMakes[] = {
    {"usual", 0.08, 0.005, 0.012, 0.003, 0.01, 0.004, 1, 0.03, 0.1, 0.02, true, true},
    {"cheap", 0.25, 0.02, 0.05, 0.012, 0.03, 0.01, 3, 0.12, 2, 0.05, true, true},
    {"no gyroscope", 0.25, 0.02, 0.05, 0, 0, 0, 3, 0.12, 2, 0.05, false, true},
    {"no sensors", 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, false, false},
};

struct Reading {
  double t;
  V3 acc, gyro;
};

// White noise through a spring: a bounce at one frequency, of size 1.
class Bounce {
 public:
  Bounce(double hz, double damping) : w_(2 * M_PI * hz), d_(damping) {}
  double next(double white) {
    // Size 1 for unit white noise of this step.
    const double drive = white / std::sqrt(kStep) * std::sqrt(4 * d_ * w_ * w_ * w_);
    for (int i = 0; i < 4; ++i) {
      const double h = kStep / 4;
      vel_ += h * (drive - 2 * d_ * w_ * vel_ - w_ * w_ * pos_);
      pos_ += h * vel_;
    }
    return pos_;
  }

 private:
  double w_, d_, pos_ = 0, vel_ = 0;
};

// What the phone gives over the whole drive. `dark`: where the tunnel is (steps), for a phone picked up near or in it.
inline std::vector<Reading> sense(const Truth& tr, const Car& car, const PhoneMake& ph, Hold hold, size_t darkFrom, size_t darkTo, std::mt19937& rng, double tunnelRoad) {
  std::vector<Reading> out;
  if (!ph.sensors) return out;
  std::normal_distribution<double> n01(0, 1);
  std::uniform_real_distribution<double> u(0, 1);
  const auto v3 = [&](double s) { return V3{s * n01(rng), s * n01(rng), s * n01(rng)}; };
  // Any way up, any way round; mostly in a holder: upright or on its side, leaning back, turned to the driver.
  M3 mount = u(rng) < 0.3 ? mul(turn(v3(1.5)), turn(v3(1.5)))
                          : mul(turn({0, 0, (u(rng) < 0.5 ? 0 : M_PI / 2) + 0.05 * n01(rng)}), mul(turn({M_PI / 2 * (0.2 + 0.8 * u(rng)), 0, 0}), turn({0, 0, M_PI / 2 + 0.3 * n01(rng)})));
  V3 accOff = v3(ph.accOffset), gyroOff = v3(ph.gyroOffset);
  const V3 accScale = v3(ph.accScale), gyroScale = v3(ph.gyroScale), rough = v3(0.015);
  // Warming up: towards somewhere else, over ten minutes or so; and a slow wander.
  const V3 accWarm = v3(0.03 * ph.warmth), gyroWarm = v3(0.0008 * ph.warmth);
  Bounce heave(0.9 + 0.9 * u(rng), 0.25), pitch(1.0 + 0.8 * u(rng), 0.25), roll(1.0 + 0.8 * u(rng), 0.25), wheels(10 + 3 * u(rng), 0.1);
  // The holder rocks and comes back: an angle, so that its rate adds up to nothing.
  Bounce rock[3] = {{6 + 9 * u(rng), 0.08}, {6 + 9 * u(rng), 0.08}, {6 + 9 * u(rng), 0.08}};
  V3 rocked{};
  // Picked up: from when, for how long, and how it is put back.
  size_t handFrom = ~size_t{0}, handTo = 0;
  const auto at = [](double s) { return static_cast<size_t>(s / kStep); };
  if (hold == Hold::PickedUpBefore) handFrom = darkFrom - std::min(darkFrom, at(5 + 55 * u(rng)));
  if (hold == Hold::PickedUpInside) handFrom = darkFrom + static_cast<size_t>(0.6 * u(rng) * static_cast<double>(darkTo - darkFrom));
  if (handFrom != ~size_t{0}) handTo = handFrom + at(4 + 12 * u(rng));
  const V3 lift = v3(0.8), back = v3(0.5);
  const double slide = (5 + 35 * u(rng)) * M_PI / 180 * (u(rng) < 0.5 ? -1 : 1);
  int slides = 0;
  double sliding = 0, leanB = 0, leanO = 0, slant = 0, clock = kStep * 0.5, stall = 0;
  M3 last{};
  bool first = true;
  V3 hand{0, 0, 0}, velBefore{};
  double grade = 0;
  for (size_t i = 0; i + 1 < tr.v.size(); ++i) {
    const double t = static_cast<double>(i) * kStep, v = tr.v[i];
    // ---- how the car stands on the road
    const double turning = (tr.psi[i + 1] - tr.psi[i]) / kStep, side = v * turning;
    grade = tr.slope[i];
    leanB += (car.leanBack * tr.a[i] - leanB) * kStep / 0.25;
    leanO += (car.leanOut * side - leanO) * kStep / 0.25;
    slant += (0.02 * std::clamp(side / 2, -1.0, 1.0) - slant) * kStep / 1.0;  // roads bank into a bend
    const bool dark = i >= darkFrom && i < darkTo;
    const double going = std::pow(v / 13.9, 0.6) * (v > 0.2 ? 1 : 0), shake = car.shake * going * (dark ? tunnelRoad : 1);
    const double nose = grade + leanB + 0.0035 * shake * pitch.next(n01(rng)), left = leanO - slant + 0.005 * shake * roll.next(n01(rng));
    // Car to world: forward is x, left is y, up is z. Nose up turns about -y.
    const M3 R = mul(turn({0, 0, tr.psi[i]}), mul(turn({0, -nose, 0}), turn({left, 0, 0})));
    const V3 vel{v * std::cos(grade) * std::cos(tr.psi[i]), v * std::cos(grade) * std::sin(tr.psi[i]), v * std::sin(grade)};
    if (first) last = R, velBefore = vel, first = false;
    const V3 aw = (vel - velBefore) * (1 / kStep);
    velBefore = vel;
    const M3 step = mul({last[0], last[3], last[6], last[1], last[4], last[7], last[2], last[5], last[8]}, R);
    last = R;
    V3 w = V3{step[7] - step[5], step[2] - step[6], step[3] - step[1]} * (0.5 / kStep);
    V3 f = timesT(R, aw + V3{0, 0, kG});
    // ---- shaking: the road, the engine, the holder
    const double hum = v > 0.2 ? car.idle : std::max(car.idle, car.gust), up = 0.6 * heave.next(n01(rng)) + 0.45 * wheels.next(n01(rng)) + 0.65 * n01(rng);
    f = f + V3{0.35 * shake * n01(rng), 0.4 * shake * n01(rng), shake * up} + v3(hum / 1.7);
    const V3 rocks = V3{rock[0].next(n01(rng)), rock[1].next(n01(rng)), rock[2].next(n01(rng))} * ((ph.holder * shake / 0.55 + 0.01 * hum) / 63);
    w = w + (rocks - rocked) * (1 / kStep);
    rocked = rocks;
    const double hard = shake * shake;
    // ---- onto the phone
    if (hold == Hold::Slides && slides < 3 && sliding <= 0 && std::hypot(tr.a[i], side) > 1.7 && u(rng) < 0.01) sliding = 0.4, ++slides;
    if (sliding > 0) {
      const V3 r{0, 0, slide / 0.4};
      mount = mul(mount, turn(r * -kStep));  // it turns on the seat or the dash: the car turns the other way round it
      w = w + r;
      sliding -= kStep;
    }
    V3 pf = times(mount, f), pw = times(mount, w);
    if (i >= handFrom && i < handTo) {
      const double s = static_cast<double>(i - handFrom) * kStep, end = static_cast<double>(handTo - i) * kStep;
      hand = hand * (1 - kStep / 0.5) + v3(0.8 * std::sqrt(2 * kStep / 0.5));
      V3 r = hand;
      if (s < 0.8) r = r + lift * (1 / 0.8);
      if (end < 0.8) r = r + back * (1 / 0.8);
      mount = mul(turn(r * -kStep), mount);
      pw = pw + r;
      pf = pf + v3(1.0);
    }
    // ---- its errors
    const double warm = 1 - std::exp(-t / 500);
    accOff = accOff + v3(0.0004 * ph.warmth * std::sqrt(kStep));
    gyroOff = gyroOff + v3(0.00001 * ph.warmth * std::sqrt(kStep));
    Reading r;
    for (size_t k = 0; k < 3; ++k) {
      r.acc[k] = std::clamp(pf[k] * (1 + accScale[k]) + accOff[k] + accWarm[k] * warm + rough[k] * hard + ph.accNoise * n01(rng), -78.0, 78.0);
      r.gyro[k] = pw[k] * (1 + gyroScale[k]) + gyroOff[k] + gyroWarm[k] * warm + ph.gyroNoise * n01(rng);
    }
    clock = std::max(clock + kStep * 0.2, t + kStep * (0.5 + ph.jitter * n01(rng)));
    r.t = clock;
    if (stall <= 0 && u(rng) < ph.stalls * kStep / 60) stall = 0.1 + 0.3 * u(rng);
    if (stall > 0) stall -= kStep;
    else out.push_back(r);
  }
  return out;
}

}  // namespace sim
