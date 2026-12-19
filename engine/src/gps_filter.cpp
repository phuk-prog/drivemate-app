#include "dm/gps_filter.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace dm {
namespace {

constexpr double kDegToRad = std::numbers::pi / 180.0;
constexpr double kRadToDeg = 180.0 / std::numbers::pi;

using Mat4 = std::array<double, 16>;

Mat4 mul(const Mat4& a, const Mat4& b) {
  Mat4 r{};
  for (int i = 0; i < 4; ++i)
    for (int j = 0; j < 4; ++j) {
      double s = 0.0;
      for (int k = 0; k < 4; ++k) s += a[i * 4 + k] * b[k * 4 + j];
      r[i * 4 + j] = s;
    }
  return r;
}

Mat4 transpose(const Mat4& a) {
  Mat4 r{};
  for (int i = 0; i < 4; ++i)
    for (int j = 0; j < 4; ++j) r[i * 4 + j] = a[j * 4 + i];
  return r;
}

bool isNum(double v) { return !std::isnan(v); }

}  // namespace

std::array<double, 2> GpsFilter::toLocal(LatLon p) const {
  return {(p.lon - origin_.lon) * mPerDegLon_, (p.lat - origin_.lat) * mPerDegLat_};
}

LatLon GpsFilter::toLatLon(double x, double y) const {
  return {origin_.lat + y / mPerDegLat_, origin_.lon + x / mPerDegLon_};
}

void GpsFilter::start(const GpsFix& fix) {
  origin_ = fix.pos;
  mPerDegLat_ = kEarthRadiusM * kDegToRad;
  mPerDegLon_ = mPerDegLat_ * std::cos(origin_.lat * kDegToRad);
  const double sp = std::max(1.0, fix.accuracyM / 1.5);
  double vx = 0.0, vy = 0.0, sv = 10.0;
  if (isNum(fix.speedMps) && isNum(fix.bearingDeg)) {
    vx = fix.speedMps * std::sin(fix.bearingDeg * kDegToRad);
    vy = fix.speedMps * std::cos(fix.bearingDeg * kDegToRad);
    sv = 1.5;
    heading_ = fix.bearingDeg;
  }
  x_ = {0.0, 0.0, vx, vy};
  P_ = {};
  P_[0] = P_[5] = sp * sp;
  P_[10] = P_[15] = sv * sv;
  t_ = lastFixT_ = fix.t;
  lastRawAccuracy_ = fix.accuracyM;
  rejectsInRow_ = 0;
  started_ = true;
}

void GpsFilter::propagate(double t) {
  const double dt = t - t_;
  if (dt <= 0.0) return;
  Mat4 F = {1, 0, dt, 0,  //
            0, 1, 0, dt,  //
            0, 0, 1, 0,   //
            0, 0, 0, 1};
  x_ = {x_[0] + dt * x_[2], x_[1] + dt * x_[3], x_[2], x_[3]};
  P_ = mul(mul(F, P_), transpose(F));
  const double q = cfg_.accelSigma * cfg_.accelSigma;
  const double d4 = dt * dt * dt * dt / 4.0, d3 = dt * dt * dt / 2.0, d2 = dt * dt;
  P_[0] += q * d4;
  P_[5] += q * d4;
  P_[2] += q * d3;
  P_[8] += q * d3;
  P_[7] += q * d3;
  P_[13] += q * d3;
  P_[10] += q * d2;
  P_[15] += q * d2;
  t_ = t;
}

bool GpsFilter::updatePosition(double zx, double zy, double sigma) {
  const double r = sigma * sigma;
  const double s00 = P_[0] + r, s01 = P_[1], s10 = P_[4], s11 = P_[5] + r;
  const double det = s00 * s11 - s01 * s10;
  if (det <= 0.0) return false;
  const double i00 = s11 / det, i01 = -s01 / det, i10 = -s10 / det, i11 = s00 / det;
  const double yx = zx - x_[0], yy = zy - x_[1];
  const double d2 = yx * (i00 * yx + i01 * yy) + yy * (i10 * yx + i11 * yy);
  if (d2 > cfg_.gateSigma2) return false;
  // K = P[:,0:2] * S^-1
  double K[4][2];
  for (int i = 0; i < 4; ++i) {
    const double p0 = P_[i * 4 + 0], p1 = P_[i * 4 + 1];
    K[i][0] = p0 * i00 + p1 * i10;
    K[i][1] = p0 * i01 + p1 * i11;
  }
  for (int i = 0; i < 4; ++i) x_[i] += K[i][0] * yx + K[i][1] * yy;
  Mat4 P = P_;
  for (int i = 0; i < 4; ++i)
    for (int j = 0; j < 4; ++j) P[i * 4 + j] -= K[i][0] * P_[0 * 4 + j] + K[i][1] * P_[1 * 4 + j];
  P_ = P;
  return true;
}

void GpsFilter::updateVelocity(double zx, double zy, const std::array<double, 4>& r) {
  const double s00 = P_[10] + r[0], s01 = P_[11] + r[1], s10 = P_[14] + r[2], s11 = P_[15] + r[3];
  const double det = s00 * s11 - s01 * s10;
  if (det <= 0.0) return;
  const double i00 = s11 / det, i01 = -s01 / det, i10 = -s10 / det, i11 = s00 / det;
  const double yx = zx - x_[2], yy = zy - x_[3];
  double K[4][2];
  for (int i = 0; i < 4; ++i) {
    const double p0 = P_[i * 4 + 2], p1 = P_[i * 4 + 3];
    K[i][0] = p0 * i00 + p1 * i10;
    K[i][1] = p0 * i01 + p1 * i11;
  }
  for (int i = 0; i < 4; ++i) x_[i] += K[i][0] * yx + K[i][1] * yy;
  Mat4 P = P_;
  for (int i = 0; i < 4; ++i)
    for (int j = 0; j < 4; ++j) P[i * 4 + j] -= K[i][0] * P_[2 * 4 + j] + K[i][1] * P_[3 * 4 + j];
  P_ = P;
}

void GpsFilter::recentreIfFar() {
  if (std::hypot(x_[0], x_[1]) < cfg_.recentreM) return;
  const LatLon here = toLatLon(x_[0], x_[1]);
  origin_ = here;
  mPerDegLon_ = mPerDegLat_ * std::cos(origin_.lat * kDegToRad);
  x_[0] = x_[1] = 0.0;
}

GpsEstimate GpsFilter::makeEstimate(double t, bool coasting) {
  GpsEstimate e;
  e.t = t;
  e.pos = toLatLon(x_[0], x_[1]);
  e.speedMps = std::hypot(x_[2], x_[3]);
  if (e.speedMps > 1.5) {
    double h = std::atan2(x_[2], x_[3]) * kRadToDeg;
    heading_ = h < 0 ? h + 360.0 : h;
  }
  e.headingDeg = heading_;
  e.accuracyM = std::max(1.5 * std::sqrt(std::max(0.0, (P_[0] + P_[5]) / 2.0)),
                         coasting ? 0.0 : cfg_.accuracyFloorShare * lastRawAccuracy_);
  e.coasting = coasting;
  e.valid = true;
  est_ = e;
  return e;
}

GpsEstimate GpsFilter::update(const GpsFix& fix) {
  if (!started_) {
    start(fix);
    return makeEstimate(fix.t, false);
  }
  propagate(fix.t);
  lastRawAccuracy_ = fix.accuracyM;
  const auto z = toLocal(fix.pos);
  const double sigma = std::max(1.0, fix.accuracyM / 1.5);
  const bool accepted = updatePosition(z[0], z[1], sigma);
  if (!accepted) {
    ++rejectedTotal_;
    if (++rejectsInRow_ >= cfg_.maxRejectsBeforeReset) {
      // Several fixes in a row disagree with us: we are the ones who are wrong.
      start(fix);
      return makeEstimate(fix.t, false);
    }
  } else {
    rejectsInRow_ = 0;
    lastFixT_ = fix.t;
  }

  // Doppler speed and bearing are usually good even when the position jumps.
  if (isNum(fix.speedMps)) {
    if (fix.speedMps >= 1.0 && isNum(fix.bearingDeg)) {
      const double b = fix.bearingDeg * kDegToRad;
      const double sb = std::sin(b), cb = std::cos(b);
      const double along = 0.5 * 0.5;
      const double crossSigma = 0.3 + fix.speedMps * 5.0 * kDegToRad;
      const double cross = crossSigma * crossSigma;
      // Rotate diag(along, cross) from (along-track, cross-track) to (east, north).
      const std::array<double, 4> r = {along * sb * sb + cross * cb * cb, (along - cross) * sb * cb,
                                       (along - cross) * sb * cb, along * cb * cb + cross * sb * sb};
      updateVelocity(fix.speedMps * sb, fix.speedMps * cb, r);
    } else if (fix.speedMps < 0.5) {
      updateVelocity(0.0, 0.0, {0.09, 0.0, 0.0, 0.09});
    }
  }
  recentreIfFar();
  return makeEstimate(fix.t, !accepted && fix.t - lastFixT_ > cfg_.coastAfterS);
}

GpsEstimate GpsFilter::predict(double t) {
  if (!started_) return est_;
  propagate(t);
  recentreIfFar();
  return makeEstimate(t, t - lastFixT_ > cfg_.coastAfterS);
}

}  // namespace dm
