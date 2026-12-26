#include "dm/motion_sensors.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace dm {
namespace {

constexpr double kDeg = std::numbers::pi / 180.0;
constexpr double kBlockS = 0.2;
constexpr double kSlowS = 25.0;    // how slowly the learning's own idea of rest follows
constexpr double kForgetS = 400.0; // how long what was learnt of the mounting counts
constexpr double kTestS = 15.0;
constexpr double kSoonS = 2.0;
constexpr double kSure = 0.17;     // radians by which forward may be off when it is first believed
constexpr double kSameMps = 4.0, kSameS = 30.0;  // without GPS: how far, and for how long, a car's speed leaves what it was
constexpr double kDarkS = 2.5;
constexpr double kGyroOff = 0.015;  // rad/s, before anything is known of it

Vec3 add(const Vec3& a, const Vec3& b, double k = 1.0) { return {a[0] + k * b[0], a[1] + k * b[1], a[2] + k * b[2]}; }
Vec3 scale(const Vec3& a, double k) { return {a[0] * k, a[1] * k, a[2] * k}; }
double dot(const Vec3& a, const Vec3& b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
Vec3 cross(const Vec3& a, const Vec3& b) { return {a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]}; }
double size(const Vec3& a) { return std::sqrt(dot(a, a)); }
Vec3 unit(const Vec3& a) { return scale(a, 1.0 / std::max(1e-9, size(a))); }
bool real(const Vec3& a, double most) { return std::isfinite(a[0]) && std::isfinite(a[1]) && std::isfinite(a[2]) && std::fabs(a[0]) < most && std::fabs(a[1]) < most && std::fabs(a[2]) < most; }

}  // namespace

// ---- the state: carried on by the sensors, put right by what is known

void MotionSensors::step(State& s, const Vec3& f, const Vec3& w, double dt) const {
  const Vec3 rate = add(w, s.gyroOff, -1.0);
  // Gravity stays where it is; the phone turns.
  const Vec3 half = add(s.rest, cross(s.rest, rate), 0.5 * dt);
  const Vec3 before = s.rest;
  s.rest = add(s.rest, cross(half, rate), dt);
  if (!learnt_) return;
  const Vec3 a = add(f, scale(add(before, s.rest), 0.5), -1.0);
  s.v = std::max(0.0, s.v + dt * (dot(ahead_, a) + s.aside * dot(left_, a)));
}

void MotionSensors::spread(State& s, const Vec3& f, const Vec3& w, double dt, bool gyro) const {
  const Vec3 r = add(w, s.gyroOff, -1.0), a = add(f, s.rest, -1.0), &g = s.rest;
  std::array<double, kN * kN> F{};
  const auto at = [](size_t i, size_t j) { return i * kN + j; };
  for (size_t i = 0; i < kN; ++i) F[at(i, i)] = 1.0;
  // rest' = rest x rate
  F[at(0, 1)] = dt * r[2], F[at(0, 2)] = -dt * r[1];
  F[at(1, 0)] = -dt * r[2], F[at(1, 2)] = dt * r[0];
  F[at(2, 0)] = dt * r[1], F[at(2, 1)] = -dt * r[0];
  if (gyro) {
    F[at(0, 4)] = dt * g[2], F[at(0, 5)] = -dt * g[1];
    F[at(1, 3)] = -dt * g[2], F[at(1, 5)] = dt * g[0];
    F[at(2, 3)] = dt * g[1], F[at(2, 4)] = -dt * g[0];
  }
  double most = 0.0;
  if (learnt_) {
    const Vec3 fwd = add(ahead_, left_, s.aside);
    for (size_t k = 0; k < 3; ++k) F[at(6, k)] = -dt * fwd[k];
    F[at(6, 7)] = dt * dot(left_, a);
    most = std::fabs(dot(fwd, a));
  }
  std::array<double, kN * kN> T{}, P{};
  for (size_t i = 0; i < kN; ++i)
    for (size_t k = 0; k < kN; ++k)
      if (F[at(i, k)] != 0.0)
        for (size_t j = 0; j < kN; ++j) T[at(i, j)] += F[at(i, k)] * s.P[at(k, j)];
  for (size_t j = 0; j < kN; ++j)
    for (size_t k = 0; k < kN; ++k)
      if (F[at(j, k)] != 0.0)
        for (size_t i = 0; i < kN; ++i) P[at(i, j)] += T[at(i, k)] * F[at(j, k)];
  // Without a gyroscope any hill may have come up since.
  const double rest = gyro ? 0.012 : 0.15;
  for (size_t k = 0; k < 3; ++k) P[at(k, k)] += rest * rest * dt, P[at(k + 3, k + 3)] += 3e-5 * 3e-5 * dt;
  P[at(6, 6)] += (0.06 * 0.06 + 0.04 * 0.04 * most * most) * dt;
  P[at(7, 7)] += 0.001 * 0.001 * dt;
  s.P = P;
}

bool MotionSensors::measure(State& s, const std::array<double, kN>& h, double miss, double var, double gate2) {
  std::array<double, kN> ph{};
  for (size_t i = 0; i < kN; ++i)
    for (size_t j = 0; j < kN; ++j) ph[i] += s.P[i * kN + j] * h[j];
  double all = var;
  for (size_t i = 0; i < kN; ++i) all += h[i] * ph[i];
  if (!(all > 0.0) || miss * miss > gate2 * all) return false;
  const double k = miss / all;
  for (size_t i = 0; i < 3; ++i) s.rest[i] += k * ph[i], s.gyroOff[i] = std::clamp(s.gyroOff[i] + k * ph[i + 3], -0.15, 0.15);
  s.v = std::max(0.0, s.v + k * ph[6]);
  s.aside = std::clamp(s.aside + k * ph[7], -0.5, 0.5);
  for (size_t i = 0; i < kN; ++i)
    for (size_t j = 0; j < kN; ++j) s.P[i * kN + j] -= ph[i] * ph[j] / all;
  return true;
}

// Known without GPS: a car does not go sideways or up and down, except as the bend it is in makes it.
void MotionSensors::settle(State& s, const Vec3& f, const Vec3& w, bool gyro) const {
  const Vec3 a = add(f, s.rest, -1.0);
  if (!learnt_) {
    // It may be speeding up or turning, for seconds on end, and that is no offset: by how hard it is, as the GPS sees it.
    const double var = 4.0 + 200.0 * push_ * push_;
    for (size_t k = 0; k < 3; ++k) {
      std::array<double, kN> h{};
      h[k] = 1.0;
      measure(s, h, a[k], var);
    }
    return;
  }
  const double turning = gyro ? dot(add(w, s.gyroOff, -1.0), up_) : 0.0;
  std::array<double, kN> h{};
  for (size_t k = 0; k < 3; ++k) h[k] = left_[k];
  h[6] = turning;
  measure(s, h, dot(left_, a) - s.v * turning, gyro ? 1.0 : 25.0);
  h = {};
  for (size_t k = 0; k < 3; ++k) h[k] = up_[k];
  measure(s, h, dot(up_, a), 1.0);
}

void MotionSensors::stand(State& s, const Vec3& f, const Vec3& w, bool gyro, bool settled) const {
  std::array<double, kN> h{};
  h[6] = 1.0;
  measure(s, h, -s.v, 0.05 * 0.05);
  s.v = 0.0;
  if (!settled) return;
  for (size_t k = 0; k < 3; ++k) {
    h = {};
    h[k] = 1.0;
    measure(s, h, f[k] - s.rest[k], 0.05 * 0.05);
    if (!gyro) continue;
    h = {};
    h[k + 3] = 1.0;
    measure(s, h, w[k] - s.gyroOff[k], 0.01 * 0.01);
  }
}

void MotionSensors::keep(State& s, double dt) const {
  const double off = had_ - s.v, far = off / (2.0 * kSameMps);
  std::array<double, kN> h{};
  h[6] = 1.0;
  measure(s, h, off, kSameMps * kSameMps * 2.0 * kSameS / dt * (1.0 + far * far));
}

// ---- readings

void MotionSensors::begin(const Vec3& f) {
  since_ = 0.0;
  slow_ = f;
  slowA_ = slowC_ = 0.0;
  now_.rest = f;
  now_.v = 0.0;
  now_.aside = 0.0;
  const auto old = now_.P;
  now_.P = {};
  for (size_t k = 0; k < 3; ++k) {
    now_.P[k * kN + k] = 1.0;
    // What the gyroscope was off by does not change when the phone is moved.
    const double b = old[(k + 3) * kN + k + 3];
    now_.P[(k + 3) * kN + k + 3] = b > 0.0 ? b : 0.015 * 0.015;
  }
  now_.P[6 * kN + 6] = 400.0;
  now_.P[7 * kN + 7] = 0.12 * 0.12;
  testFrom_ = -1.0;
}

// The phone is not where it was: nothing learnt of its place holds.
void MotionSensors::moved() {
  learnt_ = false;
  sumW_ = sumH_ = {};
  sumH2_ = sumA2_ = sumA_ = sumC_ = sumS_ = 0.0;
  fixT_ = -1.0;
  turnMiss_ = 0.0;
  turnedAway_ = 0;
  smoothA_ = smoothC_ = 0.0;
  smoothH_ = {};
  shakeStanding_ = shakeMoving_ = shake_ = -1.0;
  standing_ = false;
  stillFor_ = 0.0;
  tilted_ = 0;
  pastCount_ = 0;
  started_ = false;  // from the next reading
}

void MotionSensors::gyroscope(double t, const Vec3& w) {
  if (!std::isfinite(t) || !real(w, 60.0)) return;
  gyroSum_ = add(gyroSum_, w);
  ++gyroCount_;
  gyroLast_ = w;
  gyroT_ = t;
}

void MotionSensors::accelerometer(double t, const Vec3& f) {
  if (!std::isfinite(t) || !real(f, 160.0)) return;
  if (!started_ || t < t_ - 1.0 || t > t_ + 3.0) {
    if (started_) moved(), ++held_, way_ = {};
    t_ = t;
    begin(f);
    fSum_ = wSum_ = {};
    fSquares_ = blockS_ = 0.0;
    blockCount_ = blockGyro_ = 0;
    started_ = true;
    return;
  }
  const double dt = t - t_;
  if (dt <= 0.0) return;
  t_ = t;
  since_ += dt;
  Vec3 w{};
  const bool gyro = gyroCount_ > 0 || std::fabs(t - gyroT_) < 0.15;
  if (gyro) w = gyroCount_ > 0 ? scale(gyroSum_, 1.0 / gyroCount_) : gyroLast_;
  gyroSum_ = {};
  gyroCount_ = 0;
  // Without one there is no offset to take off either.
  const Vec3 turn = gyro ? w : now_.gyroOff;
  step(now_, f, turn, dt);
  if (testFrom_ >= 0.0) step(test_, f, gyro ? w : test_.gyroOff, dt);
  slow_ = add(slow_, cross(slow_, add(turn, now_.gyroOff, -1.0)), dt);
  slow_ = add(slow_, add(f, slow_, -1.0), dt / (since_ < kSlowS ? std::max(1.0, since_) : kSlowS));
  felt_ = add(felt_, add(f, slow_, -1.0), dt);
  fSum_ = add(fSum_, f);
  wSum_ = add(wSum_, w);
  fSquares_ += dot(f, f);
  blockS_ += dt;
  ++blockCount_;
  blockGyro_ += gyro;
  if (blockS_ >= kBlockS && blockCount_ >= 3) block();
}

void MotionSensors::block() {
  const double n = blockCount_, dt = blockS_;
  const Vec3 f = scale(fSum_, 1.0 / n), w = scale(wSum_, 1.0 / n);
  const bool gyro = 2 * blockGyro_ > blockCount_;
  const double rough = std::max(0.0, fSquares_ / n - dot(f, f)) * n / (n - 1.0);
  fSum_ = wSum_ = {};
  fSquares_ = blockS_ = 0.0;
  blockCount_ = blockGyro_ = 0;

  spread(now_, f, w, dt, gyro);
  shake_ = shake_ < 0.0 ? rough : shake_ + (rough - shake_) * std::min(1.0, dt / 0.6);

  // In a hand, or on its way to somewhere else: no car turns like that, or lies so.
  if (gyro) {
    const Vec3 r = add(w, now_.gyroOff, -1.0);
    turned_ += dot(r, unit(slow_)) * dt;
    rawTurn_ += dot(w, unit(slow_)) * dt;
    if (size(r) > 1.2) return ++held_, way_ = {}, moved();
  }
  if (learnt_) {
    const double lean = std::acos(std::clamp(dot(unit(now_.rest), up_), -1.0, 1.0)), feels = std::acos(std::clamp(dot(unit(f), up_), -1.0, 1.0));
    tilted_ = lean > 12.0 * kDeg || feels > 40.0 * kDeg ? tilted_ + 1 : std::max(0, tilted_ - 1);
    if (tilted_ >= 5) {
      // Lying otherwise: moved. Only the sums gone wrong: the gyroscope still knows how far the car has turned.
      if (feels > 40.0 * kDeg) ++held_, way_ = {};
      return moved();
    }
    learntFor_ += dt;
  }

  // Standing: it shakes no more than it did at the last lights, or hardly at all.
  double still = -1.0;
  if (shakeMoving_ > 0.0) {
    still = 0.04 * shakeMoving_;
    if (shakeStanding_ >= 0.0) still = shakeStanding_ < 0.25 * shakeMoving_ ? std::max(1.8 * shakeStanding_, 0.01 * shakeMoving_) : -1.0;
  }
  const bool quiet = shake_ <= still && rough <= 2.0 * still;
  stillFor_ = quiet ? stillFor_ + dt : 0.0;
  if (learnt_) {
    const double sigma = std::sqrt(std::max(0.0, now_.P[6 * kN + 6]));
    // Near enough to standing by the sums as well; or quiet for so long that the sums must be wrong.
    const bool could = now_.v < std::max(1.5, 3.0 * sigma * doubt()) || stillFor_ > 5.0;
    standing_ = quiet && stillFor_ >= 0.6 && (standing_ || could);
    if (standing_) stand(now_, f, w, gyro, stillFor_ > 2.0);
    else settle(now_, f, w, gyro);
    // Long without GPS the sums drift; most cars keep to about the speed they had.
    if (!standing_ && fixT_ >= 0.0 && t_ - fixT_ > kDarkS) keep(now_, dt);
  } else {
    standing_ = false;
    // At a red light the GPS says so, and everything else the sensors give is their own error.
    if (gpsStill_ >= 1.5 && t_ - fixT_ < 1.5) {
      stand(now_, f, w, gyro, true);
      slow_ = add(slow_, add(f, slow_, -1.0), 0.2);
    } else {
      settle(now_, f, w, gyro);
    }
  }
  if (testFrom_ >= 0.0) {
    spread(test_, f, w, dt, gyro);
    if (standing_) stand(test_, f, w, gyro, stillFor_ > 2.0);
    else settle(test_, f, w, gyro);
  }
  past_[pastCount_++ % past_.size()] = {t_, now_.v, felt_, turned_, rawTurn_};
}

double MotionSensors::speedAt(double t) const {
  const size_t n = std::min(pastCount_, past_.size());
  for (size_t k = 0; k < n; ++k) {
    const Past& p = past_[(pastCount_ - 1 - k) % past_.size()];
    if (p.t > t + 0.5 * kBlockS) continue;
    return p.v;
  }
  return now_.v;
}

// ---- with GPS

void MotionSensors::fix(double t, double speed, double bearing, double accuracy) {
  if (!started_ || !std::isfinite(t) || !std::isfinite(speed) || std::fabs(t - t_) > 2.0) return;
  const bool poor = accuracy > std::max(15.0, 1.7 * fixAcc_);
  if (!poor) fixAcc_ += (accuracy - fixAcc_) * 0.1;

  if (!poor) {
    gpsStill_ = speed < 0.3 ? gpsStill_ + (fixT_ >= 0.0 ? std::clamp(t - fixT_, 0.0, 2.0) : 0.0) : 0.0;
    if (shake_ >= 0.0) {
      if (gpsStill_ >= 3.0) shakeStanding_ = shakeStanding_ < 0.0 ? shake_ : shakeStanding_ + 0.2 * (shake_ - shakeStanding_);
      // The quieter end of how it shakes when moving (one time in ten it is less).
      if (speed > 4.0) shakeMoving_ = shakeMoving_ < 0.0 ? shake_ : shakeMoving_ * std::exp(shake_ < shakeMoving_ ? -0.09 : 0.01);
    }
    learn(t, speed, bearing);
    way(t, speed, bearing);
  }
  if (!learnt_) return;

  std::array<double, kN> h{};
  h[6] = 1.0;
  const double a = std::fabs(dot(ahead_, add(felt_, past_[(pastCount_ + past_.size() - std::min<size_t>(pastCount_, 5)) % past_.size()].felt, -1.0)));
  const double sigma = poor ? 3.0 : 0.35 + 0.3 * std::min(a, 3.0);
  const double miss = speed - speedAt(t);
  measure(now_, h, miss, sigma * sigma);
  had_ = now_.v;

  // Its own test: from here on without GPS, for a while.
  if (testFrom_ >= 0.0 && t - testFrom_ >= kTestS && !poor) {
    const double off = speed - (test_.v + speedAt(t) - now_.v), var = test_.P[6 * kN + 6] + 0.5 * 0.5;
    miss2_ += (std::min(off * off / var, 60.0) - miss2_) * (tests_ < 4 ? 1.0 / (2 + tests_) : 0.2);
    ++tests_;
    testFrom_ = -1.0;
    testNext_ = t + 3.0;
  }
  if (testFrom_ < 0.0 && t >= testNext_ && learntFor_ > 10.0 && !poor) test_ = now_, testFrom_ = t;
}

// Which way is forward: the way the phone is pushed when the GPS says that the car speeds up, and to the left of that when
// it turns left.
void MotionSensors::learn(double t, double speed, double bearing) {
  const Past* p = nullptr;
  const size_t n = std::min(pastCount_, past_.size());
  for (size_t k = 0; k < n && !p; ++k) {
    const Past& q = past_[(pastCount_ - 1 - k) % past_.size()];
    if (q.t <= t + 0.5 * kBlockS) p = &q;
  }
  if (!p) return;
  const double dt = t - fixT_;
  const Past was = fixPast_;
  const double speedWas = fixSpeed_, bearingWas = fixBearing_;
  const bool have = fixT_ >= 0.0 && dt > 0.3 && dt < 3.0;
  fixPast_ = *p;
  fixT_ = t;
  fixSpeed_ = speed;
  fixBearing_ = bearing;
  if (!have) return;
  const double a = (speed - speedWas) / dt;
  double c = 0.0;
  const bool gyro = gyroT_ > t - 1.0;
  // The bend by the gyroscope: a GPS direction jumps about by degrees, and at speed that looks like a sharp bend.
  if (gyro) c = 0.5 * (speed + speedWas) * (p->turned - was.turned) / std::max(0.1, p->t - was.t);
  if (speed > 3.0 && speedWas > 3.0 && std::isfinite(bearing) && std::isfinite(bearingWas)) {
    const double left = -std::remainder(bearing - bearingWas, 360.0) * kDeg;
    if (!gyro && speed < 10.0) c = 0.5 * (speed + speedWas) * left / dt;
    // The gyroscope must have felt the same bend: else the phone turned, not the car.
    turnMiss_ = turnMiss_ * std::exp(-dt / 8.0) + (p->turned - was.turned - left);
    if (gyro && speed > 5.0) {
      turnedAway_ = std::fabs(turnMiss_) > 0.7 ? turnedAway_ + 1 : 0;
      if (turnedAway_ >= 3) return ++held_, way_ = {}, moved();
    }
  }
  const double keep = std::exp(-dt / kForgetS), slow = 1.0 - std::exp(-dt / kSlowS);
  slowA_ += slow * (a - slowA_);
  slowC_ += slow * (c - slowC_);
  const Vec3 up = unit(slow_);
  Vec3 h = scale(add(p->felt, was.felt, -1.0), 1.0 / std::max(0.1, p->t - was.t));
  h = add(h, up, -dot(h, up));
  // A GPS speed is off by a little each time, and its changes by more: all three smoothed alike, over a couple of seconds.
  const double soon = 1.0 - std::exp(-dt / kSoonS);
  smoothA_ += soon * (a - slowA_ - smoothA_);
  smoothC_ += soon * (std::clamp(c - slowC_, -5.0, 5.0) - smoothC_);
  smoothH_ = add(smoothH_, add(h, smoothH_, -1.0), soon);
  h = smoothH_;
  const double da = smoothA_, dc = smoothC_;
  push_ = std::hypot(a, c) > 1.0 ? std::hypot(a, c) : std::hypot(da + slowA_, dc + slowC_);
  if (since_ < 5.0) return;
  sumH2_ = keep * sumH2_ + dot(h, h) * dt;
  sumA2_ = keep * sumA2_ + (da * da + dc * dc) * dt;
  sumW_ = add(scale(sumW_, keep), add(scale(h, da), cross(h, up), dc), dt);
  sumH_ = add(scale(sumH_, keep), h, dt);
  sumA_ = keep * sumA_ + da * dt;
  sumC_ = keep * sumC_ + dc * dt;
  sumS_ = keep * sumS_ + dt;
  if (sumS_ < 10.0) return;
  // About their averages: a steady push is an offset, and says nothing of the way.
  const double hh = sumH2_ - dot(sumH_, sumH_) / sumS_, aa = sumA2_ - (sumA_ * sumA_ + sumC_ * sumC_) / sumS_;
  const Vec3 wh = add(sumW_, add(scale(sumH_, sumA_), cross(sumH_, up), sumC_), -1.0 / sumS_);
  if (hh < 0.5) return;
  // How well it fits: a push of 1 for a change of 1, and how sure the direction is.
  const double fit = size(wh) / hh, left = std::max(0.01, (aa - dot(wh, wh) / hh) / sumS_);
  const double sure = std::sqrt(2.0 * kSoonS * left / hh) / std::max(0.1, fit), g = size(slow_);
  const Vec3 way = unit(add(wh, up, -dot(wh, up)));
  const bool good = fit > 0.45 && fit < 1.4 && g > 8.6 && g < 11.0;
  if (!learnt_) {
    if (!good || sure > kSure) return;
    learnt_ = true;
    learntFor_ = 0.0;
    up_ = up;
    ahead_ = way;
    left_ = cross(up_, ahead_);
    now_.v = speed;
    now_.aside = 0.0;
    for (size_t k = 0; k < kN; ++k) now_.P[6 * kN + k] = now_.P[k * kN + 6] = now_.P[7 * kN + k] = now_.P[k * kN + 7] = 0.0;
    now_.P[6 * kN + 6] = 1.0;
    now_.P[7 * kN + 7] = sure * sure + 0.03 * 0.03;
    testNext_ = t + 5.0;
    return;
  }
  // Still so? Not if it no longer fits, or points elsewhere.
  if (!good || (sure < kSure && dot(way, unit(add(ahead_, left_, now_.aside))) < std::cos(25.0 * kDeg))) learnt_ = false;
}

// The gyroscope's own error about the upright, from where it is not: with it the turning felt and the GPS direction drift apart at a
// steady rate. Plain least squares, forgetting nothing until the phone is moved.
void MotionSensors::way(double t, double speed, double bearing) {
  if (speed < 5.0 || !std::isfinite(bearing) || std::fabs(t - gyroT_) > 1.0) return;
  const size_t n = std::min(pastCount_, past_.size());
  const Past* p = nullptr;
  for (size_t k = 0; k < n && !p; ++k)
    if (past_[(pastCount_ - 1 - k) % past_.size()].t <= t + 0.5 * kBlockS) p = &past_[(pastCount_ - 1 - k) % past_.size()];
  if (!p) return;
  Way& w = way_;
  const double felt = p->rawTurn, deg = bearing * kDeg;
  if (w.t < 0.0) {
    w.t = t, w.level = felt + deg, w.felt = felt;
    w.a = 0.01, w.b = 0.0, w.c = kGyroOff * kGyroOff;
    return;
  }
  const double dt = std::max(0.0, t - w.t);
  w.t = t;
  w.level += w.rate * dt;
  w.a += 2.0 * dt * w.b + dt * dt * w.c + 1e-6 * dt;
  w.b += dt * w.c;
  w.c += 2e-5 * 2e-5 * dt;
  // In a bend the GPS is late by up to a second.
  const double turning = std::fabs(felt - w.felt) / std::max(0.2, dt), miss = std::remainder(felt + deg - w.level, 2.0 * std::numbers::pi);
  w.felt = felt;
  const double sigma = 0.08 + turning, all = w.a + sigma * sigma;
  if (miss * miss > 16.0 * all) return;
  const double k = w.a / all, l = w.b / all;
  w.level += k * miss, w.rate += l * miss;
  w.c -= l * w.b, w.b -= k * w.b, w.a -= k * w.a;
}

std::optional<MotionSensors::Turned> MotionSensors::turned(double t) const {
  if (!started_ || std::fabs(t - t_) > 1.0 || std::fabs(t - gyroT_) > 1.0) return std::nullopt;
  return Turned{rawTurn_, way_.rate, way_.t < 0.0 ? kGyroOff : std::sqrt(way_.c), held_};
}

double MotionSensors::doubt() const { return std::max(tests_ == 0 ? 1.3 : 1.0, std::sqrt(miss2_)); }

std::optional<MotionSensors::Speed> MotionSensors::speed(double t) const {
  if (!started_ || !learnt_ || std::fabs(t - t_) > 1.0) return std::nullopt;
  const double worse = doubt();
  if (worse > 3.5) return std::nullopt;
  if (standing_) return Speed{0.0, 0.1, true};
  return Speed{now_.v, worse * std::sqrt(std::max(0.0, now_.P[6 * kN + 6])), false};
}

}  // namespace dm
