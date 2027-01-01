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
  t_ = lastFixT_ = lastReceivedT_ = agreeSinceT_ = fix.t;
  lastRawAccuracy_ = fix.accuracyM;
  rejectsInRow_ = 0;
  acceptedInRow_ = 1;
  frozenSince_ = -1.0;
  lastRaw_ = fix.pos;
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

// [sigma]: how much it weighs. [gateSigma]: how far off it may be to be believed at all.
bool GpsFilter::updatePosition(double zx, double zy, double sigma, double gateSigma) {
  const double yx = zx - x_[0], yy = zy - x_[1];
  {
    const double r = gateSigma * gateSigma;
    const double s00 = P_[0] + r, s01 = P_[1], s10 = P_[4], s11 = P_[5] + r;
    const double det = s00 * s11 - s01 * s10;
    if (det <= 0.0) return false;
    const double i00 = s11 / det, i01 = -s01 / det, i10 = -s10 / det, i11 = s00 / det;
    if (yx * (i00 * yx + i01 * yy) + yy * (i10 * yx + i11 * yy) > cfg_.gateSigma2) return false;
  }
  const double r = sigma * sigma;
  const double s00 = P_[0] + r, s01 = P_[1], s10 = P_[4], s11 = P_[5] + r;
  const double det = s00 * s11 - s01 * s10;
  if (det <= 0.0) return false;
  const double i00 = s11 / det, i01 = -s01 / det, i10 = -s10 / det, i11 = s00 / det;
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
  e.courseDeg = coasting ? kNoValue : course_;
  if (coasting && turnedAtFix_) {
    const auto now = motion_.turned(t);
    if (now && now->held != turnedAtFix_->held) turnedAtFix_.reset();
    else if (now) e.turnedDeg = (turnedAtFix_->rad - now->rad + turnedAtFix_->errorPerS * (t - lastFixT_)) * kRadToDeg, e.turnedDoubt = turnedAtFix_->doubtPerS * kRadToDeg;
  }
  e.receivedAgeS = std::max(0.0, t - lastReceivedT_);
  e.acceptedAgeS = std::max(0.0, t - lastFixT_);
  if (coasting) {
    e.track = e.acceptedAgeS > cfg_.heldAfterS ? TrackState::Held : TrackState::Estimated;
  } else if (acceptedInRow_ >= cfg_.sureAfterFixes && lastFixT_ - agreeSinceT_ >= cfg_.sureAfterS) {
    e.track = TrackState::Tracked;
    wasTracked_ = true;
  } else {
    e.track = wasTracked_ ? TrackState::Recovering : TrackState::Acquiring;
  }
  est_ = e;
  return e;
}

// A fix that says nothing: carry on as if there had been none.
GpsEstimate GpsFilter::ignore(double t) {
  if (!started_) return est_;
  propagate(t);
  return makeEstimate(t_, t_ - lastFixT_ > cfg_.coastAfterS * usualGapS_);
}

GpsEstimate GpsFilter::update(const GpsFix& raw) {
  GpsFix fix = raw;
  // No sense in it: no number, off the globe, or the 0,0 some receivers give before they know.
  if (!std::isfinite(fix.t)) return est_;
  if (!std::isfinite(fix.pos.lat) || !std::isfinite(fix.pos.lon) || std::fabs(fix.pos.lat) > 90.0 ||
      std::fabs(fix.pos.lon) > 180.0 || (std::fabs(fix.pos.lat) < 0.01 && std::fabs(fix.pos.lon) < 0.01))
    return ignore(fix.t);
  if (!std::isfinite(fix.accuracyM) || fix.accuracyM <= 0.0) fix.accuracyM = 20.0;
  if (!std::isfinite(fix.speedMps) || fix.speedMps < 0.0 || fix.speedMps > 90.0) fix.speedMps = kNoValue;
  if (!std::isfinite(fix.bearingDeg)) fix.bearingDeg = kNoValue;
  if (!started_) {
    start(fix);
    return makeEstimate(fix.t, false);
  }
  lastReceivedT_ = std::max(lastReceivedT_, fix.t);
  // Older than one already used, or the same one again.
  if (fix.t <= lastFixT_) return ignore(t_);
  // The very same place to the last digit while driving: the receiver is stuck, not the car
  // (unless it says itself that the car has all but stopped).
  if (fix.pos.lat == lastRaw_.lat && fix.pos.lon == lastRaw_.lon && !(fix.speedMps < 2.0) && (frozenSince_ >= 0.0 || est_.speedMps > 4.0)) {
    if (frozenSince_ < 0.0) frozenSince_ = fix.t;
    if (fix.t - frozenSince_ < cfg_.frozenS) return ignore(fix.t);
  } else {
    frozenSince_ = -1.0;
  }
  lastRaw_ = fix.pos;
  propagate(fix.t);
  // Much better than the last: the errors of the poor ones went the same way, so do not lean on their average.
  if (fix.accuracyM < 0.7 * lastRawAccuracy_) {
    const double least = lastRawAccuracy_ / 1.5;
    P_[0] = std::max(P_[0], least * least);
    P_[5] = std::max(P_[5], least * least);
  }
  lastRawAccuracy_ = fix.accuracyM;
  auto z = toLocal(fix.pos);
  // It came after we had already moved on: where that puts the car now.
  if (fix.t < t_) {
    z[0] += x_[2] * (t_ - fix.t);
    z[1] += x_[3] * (t_ - fix.t);
  }
  const double sigma = std::max(1.0, fix.accuracyM / 1.5);
  // Reflections make a fix weigh less, but never make a jump easier to believe: that goes by the phone's own accuracy.
  const bool accepted = updatePosition(z[0], z[1], std::max(1.0, fix.accuracyM / 1.5 * signals_.scale(fix.t)), sigma);
  if (!accepted) {
    ++rejectedTotal_;
    if (rejectsInRow_ == 0) rejectingSince_ = fix.t;
    // (Only when it had settled: the first fix after a tunnel may itself be the false one.)
    const bool leap = acceptedInRow_ >= 4 && std::hypot(z[0] - x_[0], z[1] - x_[1]) > cfg_.farJumpM && fix.t - lastFixT_ < 2.0 * cfg_.farJumpS;
    if (++rejectsInRow_ >= cfg_.maxRejectsBeforeReset && (!leap || fix.t - rejectingSince_ >= cfg_.farJumpS)) {
      // Several fixes in a row disagree with us: we are the ones who are wrong.
      start(fix);
      return makeEstimate(fix.t, false);
    }
  } else {
    rejectsInRow_ = 0;
    // Some phones give a fix every 2 or 5 seconds: that is not a tunnel.
    const double gap = std::clamp(fix.t - lastFixT_, 1.0, 6.0);
    usualGapS_ += (gap - usualGapS_) * (gap < usualGapS_ ? 0.5 : 0.2);
    acceptedInRow_ = fix.t - lastFixT_ > 5.0 && fix.t - lastFixT_ > cfg_.coastAfterS * usualGapS_ ? 1 : acceptedInRow_ + 1;
    if (acceptedInRow_ == 1) agreeSinceT_ = fix.t;
    lastFixT_ = fix.t;
    motion_.fix(fix.t, fix.speedMps, fix.bearingDeg, fix.accuracyM);
    turnedAtFix_ = motion_.turned(fix.t);
  }

  // Keep usable Doppler on rejected positions, but do not let a jointly
  // corrupt position and velocity sample reverse or accelerate a settled
  // track implausibly within the last two seconds of a believed fix.
  // This conservative short-gap guard is deliberately inactive on accepted
  // positions, acquisition, and long-gap recovery.
  const double sinceBelievedS = fix.t - lastFixT_;
  if (!accepted && wasTracked_ && sinceBelievedS > 0.0 && sinceBelievedS <= 2.0 &&
      isNum(fix.speedMps)) {
    const double previousSpeed = std::hypot(x_[2], x_[3]);
    double velocityChange = std::fabs(fix.speedMps - previousSpeed);
    if (fix.speedMps >= 1.0 && isNum(fix.bearingDeg)) {
      const double b = fix.bearingDeg * kDegToRad;
      velocityChange = std::hypot(fix.speedMps * std::sin(b) - x_[2],
                                  fix.speedMps * std::cos(b) - x_[3]);
    }
    // Provisional robustness envelope: allow up to 15 m/s per second,
    // with a one-second floor for brief GNSS sample intervals.
    if (velocityChange > 15.0 * std::max(1.0, sinceBelievedS)) {
      fix.speedMps = kNoValue;
      fix.bearingDeg = kNoValue;
    }
  }

  // Doppler speed and bearing are usually good even when the position jumps.
  course_ = isNum(fix.speedMps) && fix.speedMps >= 2.0 ? fix.bearingDeg : kNoValue;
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
    } else {
      // Crawling, or no direction given: the speed is known and the direction is most likely still the
      // same. Without this a queue lets the position's wander spin the car round.
      const double h = heading_ * kDegToRad, s = 0.3 + 0.5 * fix.speedMps;
      updateVelocity(fix.speedMps * std::sin(h), fix.speedMps * std::cos(h), {s * s, 0.0, 0.0, s * s});
    }
  }
  recentreIfFar();
  return makeEstimate(t_, !accepted && t_ - lastFixT_ > cfg_.coastAfterS * usualGapS_);
}

GpsEstimate GpsFilter::predict(double t) {
  if (!started_) return est_;
  if (!std::isfinite(t)) return est_;
  // Minutes without a fix: it could be anywhere by now, so it is left where it last made sense to put it.
  if (t - lastFixT_ > cfg_.stopPredictingS) x_[2] = x_[3] = 0.0;
  propagate(t);
  recentreIfFar();
  const bool coasting = t_ - lastFixT_ > cfg_.coastAfterS * usualGapS_;
  if (!coasting) darkFromMps_ = kNoValue;
  auto felt = coasting ? motion_.speed(t_) : std::nullopt;
  if (!felt || felt->sigma > 3.5) {  // too unsure to be better than "as before"
    makeEstimate(t_, coasting);
    if (felt) est_.sensedMps = felt->mps, est_.sensedSigma = felt->sigma;
    return est_;
  }
  // No GPS, but the car's speed is felt: the less sure that is, the nearer to the speed it had.
  const double had = std::hypot(x_[2], x_[3]);
  if (std::isnan(darkFromMps_)) darkFromMps_ = had;
  const double v = felt->mps + (darkFromMps_ - felt->mps) * felt->sigma * felt->sigma / (felt->sigma * felt->sigma + 16.0);
  const double h = heading_ * kDegToRad;
  x_[2] = v * std::sin(h), x_[3] = v * std::cos(h);
  makeEstimate(t_, true);
  est_.sensedMps = felt->mps;
  est_.sensedSigma = felt->sigma;
  return est_;
}

}  // namespace dm
