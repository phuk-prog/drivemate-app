#include "dm/route_matcher.hpp"

#include <algorithm>
#include <cmath>

namespace dm {

RouteLine::RouteLine(std::vector<LatLon> points) {
  // Drop repeated points so every segment has a length and a bearing.
  for (const LatLon& p : points) {
    if (!pts_.empty() && distanceM(pts_.back(), p) < 0.5) continue;
    pts_.push_back(p);
  }
  along_.assign(pts_.size(), 0.0);
  for (size_t i = 1; i < pts_.size(); ++i) along_[i] = along_[i - 1] + distanceM(pts_[i - 1], pts_[i]);
  for (size_t i = 0; i + 1 < pts_.size(); ++i) bearing_.push_back(bearingDeg(pts_[i], pts_[i + 1]));
}

size_t RouteLine::segmentAt(double alongM) const {
  if (segmentCount() == 0) return 0;
  const auto it = std::lower_bound(along_.begin() + 1, along_.end(), alongM);
  const size_t end = static_cast<size_t>(it - along_.begin());
  return std::min(end == 0 ? 0 : end - 1, segmentCount() - 1);
}

LatLon RouteLine::pointAt(double alongM) const {
  if (pts_.empty()) return {};
  if (segmentCount() == 0) return pts_[0];
  alongM = std::clamp(alongM, 0.0, lengthM());
  const size_t i = segmentAt(alongM);
  const double len = along_[i + 1] - along_[i];
  const double f = len > 0.0 ? (alongM - along_[i]) / len : 0.0;
  return {pts_[i].lat + (pts_[i + 1].lat - pts_[i].lat) * f, pts_[i].lon + (pts_[i + 1].lon - pts_[i].lon) * f};
}

double RouteLine::bearingAt(double alongM) const {
  return segmentCount() == 0 ? 0.0 : bearing_[segmentAt(alongM)];
}

RouteMatcher::RouteMatcher(const RouteLine& route, RouteMatcherConfig cfg) : route_(route), cfg_(cfg) {}

RouteMatcher::Candidate RouteMatcher::best(const GpsEstimate& est, double fromM, double toM,
                                           double predictedM) const {
  Candidate b;
  if (route_.segmentCount() == 0) return b;
  const size_t first = route_.segmentAt(std::max(0.0, fromM));
  const size_t lastSeg = route_.segmentAt(std::min(route_.lengthM(), toM));
  const double posSigma = std::max(5.0, est.accuracyM / 1.5);
  const bool useHeading = est.speedMps >= cfg_.headingMinSpeed;
  const auto& pts = route_.points();
  const auto& along = route_.along();
  for (size_t i = first; i <= lastSeg; ++i) {
    const SegmentProjection p = projectOntoSegment(est.pos, pts[i], pts[i + 1]);
    const double a = along[i] + p.fraction * (along[i + 1] - along[i]);
    const double hd = useHeading ? bearingDiffDeg(est.headingDeg, route_.segmentBearing(i)) : 0.0;
    double cost = (p.distanceM / posSigma) * (p.distanceM / posSigma);
    cost += (hd / 25.0) * (hd / 25.0);
    if (hd > 100.0) cost += 50.0;  // driving against this piece of route (it doubles back)
    if (!std::isnan(predictedM)) {
      const double jump = (a - predictedM) / (30.0 + est.accuracyM);
      cost += 0.5 * jump * jump;
    }
    if (cost < b.cost) b = {i, a, p.distanceM, hd, cost, p.point};
  }
  return b;
}

RouteMatch RouteMatcher::update(const GpsEstimate& est) {
  RouteMatch m;
  m.t = est.t;
  if (!est.valid || route_.segmentCount() == 0) return last_ = m;

  const double dt = started_ ? std::max(0.0, est.t - last_.t) : 0.0;
  const double predicted = started_ ? last_.alongM + est.speedMps * dt : 0.0;

  if (est.coasting && started_) {
    if (!last_.coasting) {
      blindSince_ = last_.t;
      blindFromM_ = last_.alongM;
      // Often a car joins just before a tunnel and is still speeding up, or has just slowed for its limit: the average
      // of the last while is then not its speed. Of that and the speed of the last moments, the one nearer to what is
      // usual on the road ahead. (At a red light the average is, on a clear road the latest.)
      if (!timeM_.empty()) {
        const double to = std::min(route_.lengthM(), last_.alongM + 300.0);
        const double next = (to - last_.alongM) / std::max(0.1, timeAt(to) - timeAt(last_.alongM));
        if (std::fabs(nowSpeed_ - next) < std::fabs(avgSpeed_ - next)) avgSpeed_ = nowSpeed_;
      }
      // How this car was going against the usual speed for the road, over the last stretch and the next.
      const double a = std::max(0.0, last_.alongM - 100.0), b = std::min(route_.lengthM(), last_.alongM + 100.0);
      const double usual = timeM_.empty() ? 0.0 : (b - a) / std::max(0.1, timeAt(b) - timeAt(a));
      blindRate_ = usual > 1.0 ? std::clamp(avgSpeed_ / usual, 0.3, 2.0) : 0.0;
    }
    regained_ = 0;
    double coastPredicted = last_.alongM + avgSpeed_ * dt;
    if (blindRate_ > 0.0 && !timeM_.empty()) {
      // Never far from the speed it had: the road's usual one is only an average.
      coastPredicted = std::clamp(placeAt(timeAt(last_.alongM) + dt * blindRate_), last_.alongM + 0.6 * avgSpeed_ * dt,
                                  last_.alongM + 1.4 * avgSpeed_ * dt);
    }
    const bool felt = std::isfinite(est.sensedMps) && est.sensedSigma <= 3.5;
    if (felt && dt > 0.0) {
      // The phone felt what the car did. As far as it is sure of that; else as the road goes.
      const double usual = (coastPredicted - last_.alongM) / dt, spread = cfg_.usualSpreadMps;
      const double before = last_.coasting && std::isfinite(sensed_) ? sensed_ : est.sensedMps;
      // A difference no bigger than its own doubt says nothing: most cars do just go on.
      const double other = est.sensedMps - usual, doubt = cfg_.sensedDoubt * est.sensedSigma;
      const double trust = spread * spread / (spread * spread + est.sensedSigma * est.sensedSigma) * other * other / (other * other + doubt * doubt + 1e-6);
      coastPredicted = last_.alongM + dt * (usual + trust * (0.5 * (before + est.sensedMps) - usual));
    }
    if ((std::isfinite(est.turnedDeg) || (last_.coasting && blind_.running())) && blindRate_ > 0.0 && !timeM_.empty()) {
      const auto bearing = [&](double m) { return bearingDeg(route_.pointAt(m - 12.0), route_.pointAt(m + 12.0)); };
      // Not when the gyroscope's own error is still unknown, as after the phone was picked up: over a minute that looks like a bend.
      constexpr double kSettledDegPerS = 0.3;
      if (!last_.coasting && est.turnedDoubt < kSettledDegPerS) blind_.start(last_.alongM, std::max(4.0, 0.7 * blindAccuracyM_), bearing);
      else if (!last_.coasting) blind_.stop();
      if (blind_.running()) {
        blind_.step(dt, {est.turnedDeg, est.turnedDoubt, est.sensedMps, est.sensedSigma}, [&](double m) {
          return std::clamp((placeAt(timeAt(m) + blindRate_) - m), 0.6 * avgSpeed_, 1.4 * avgSpeed_);
        }, bearing);
        coastPredicted = blind_.alongM();
      }
    } else {
      blind_.stop();
    }
    sensed_ = felt ? est.sensedMps : kNoValue;
    coastPredicted = std::max(last_.alongM, std::min(coastPredicted, holdM_));
    // No usable fix (tunnel): follow the route at the last known speed.
    m = last_;
    m.t = est.t;
    m.alongM = std::min(route_.lengthM(), coastPredicted);
    m.snapped = route_.pointAt(m.alongM);
    m.remainingM = route_.lengthM() - m.alongM;
    m.coasting = true;
    m.leftRoute = false;
    return last_ = m;
  }

  blindAccuracyM_ = est.accuracyM;
  // Smoothed speed (time constant 8 s) for coasting: one fix's speed can be off.
  const double w = started_ ? std::min(1.0, dt / 8.0) : 1.0;
  avgSpeed_ += w * (est.speedMps - avgSpeed_);
  nowSpeed_ += (started_ ? std::min(1.0, dt / 2.0) : 1.0) * (est.speedMps - nowSpeed_);

  Candidate c;
  if (last_.coasting) regained_ = 1;
  if (started_ && last_.onRoute && regained_ > 0) {
    // GPS is back: the car may be well short of where it was carried to, or past it. Anywhere it
    // could have reached since; and for a few fixes more, until it has settled.
    c = best(est, blindFromM_ - 50.0, std::max(last_.alongM, blindFromM_ + 40.0 * (est.t - blindSince_)) + 100.0, kNoValue);
    if (++regained_ > 5) regained_ = 0;
  } else if (started_ && last_.onRoute) {
    const double back = 30.0 + 2.0 * est.accuracyM;
    const double fwd = 60.0 + 2.0 * est.accuracyM + est.speedMps * dt;
    c = best(est, last_.alongM - back, predicted + fwd, predicted);
  }
  // A route starts where the car is: look there first, not where it passes close by again later.
  // It begins at the road nearest to the car. From a car park or a drive some later piece of it can be nearer to where the GPS puts the car: that
  // is taken only when the car is really on it, or the first turns would be missed.
  if (!started_) {
    c = best(est, 0.0, 40.0 + 2.0 * est.accuracyM, kNoValue);
    const double near = std::max(12.0, 1.5 * est.accuracyM);
    if (c.cost > 1e299 || c.offsetM > near)
      if (const Candidate later = best(est, 0.0, 300.0 + est.accuracyM, kNoValue); c.cost > 1e299 || c.offsetM > 150.0 || later.offsetM <= std::min(near, 25.0)) c = later;
  }
  // Back from off route, or nothing near: search the whole route.
  if (c.cost > 1e299 || c.offsetM > 150.0) {
    c = best(est, 0.0, route_.lengthM(), started_ && last_.onRoute ? predicted : kNoValue);
  }

  // Off the piece of route it was matched to, but plainly on another close by: a roundabout or a loop,
  // where the match had run ahead. That is not leaving the route.
  // Nor is a car driving back along the route that is squarely on an earlier leg of it, on the same road the other way.
  const bool otherLeg = backCount_ >= 1 && c.headingDiff > 120.0;
  if (started_ && last_.onRoute && (c.offsetM > cfg_.turnOffMinM * 0.7 || otherLeg) && est.speedMps >= 1.5) {
    Candidate n;
    n.offsetM = 1e9;
    const size_t end = route_.segmentAt(std::min(route_.lengthM(), last_.alongM + (otherLeg ? 40.0 : 300.0)));
    for (size_t i = route_.segmentAt(std::max(0.0, last_.alongM - 200.0)); i <= end; ++i) {
      if (bearingDiffDeg(est.headingDeg, route_.segmentBearing(i)) >= 75.0) continue;
      const SegmentProjection p = projectOntoSegment(est.pos, route_.points()[i], route_.points()[i + 1]);
      if (p.distanceM >= n.offsetM) continue;
      n = {i, route_.along()[i] + p.fraction * (route_.along()[i + 1] - route_.along()[i]), p.distanceM,
           bearingDiffDeg(est.headingDeg, route_.segmentBearing(i)), 0.0, p.point};
    }
    // In a slow turn the heading is behind the car: right on the line is enough then.
    if (n.offsetM < (n.headingDiff < 35.0 ? std::max(12.0, est.accuracyM) : 10.0))
      c = n;
  }

  m.alongM = c.alongM;
  m.offsetM = c.offsetM;
  m.headingDiffDeg = c.headingDiff;
  m.snapped = c.point;
  m.remainingM = route_.lengthM() - c.alongM;

  // Off-route decision. Three ways to leave: turning off (far enough and
  // heading the wrong way), drifting off (clearly too far, whatever the
  // heading), or steadily alongside (a slip road next to the route).
  // A receiver that gives no direction leaves it to be worked out from its places: at a crawl those only wander.
  const bool worked = std::isnan(est.courseDeg);
  const bool headingKnown = est.speedMps >= (worked ? std::max(5.0, cfg_.headingMinSpeed) : cfg_.headingMinSpeed);
  // A poor receiver puts the car past a corner it has not reached, or short of one it has turned: look longer.
  const bool poor = est.accuracyM > cfg_.poorAccuracyM || worked;
  const bool turnedOff = headingKnown &&
                         c.offsetM > std::max(cfg_.turnOffMinM, cfg_.turnOffAccFactor * est.accuracyM) &&
                         c.headingDiff > cfg_.turnOffHeadingDeg;
  // On the line but driving back along it: turned round, or turned the wrong way out of somewhere.
  const bool back = headingKnown && c.headingDiff > 120.0;
  // Too slow to tell for a moment (a gap in the traffic) proves nothing either way.
  if (headingKnown) {
    if (!back || backCount_ == 0) backFromM_ = c.alongM;
    backCount_ = back ? backCount_ + 1 : 0;
  }
  const bool goingBack = backCount_ >= cfg_.backFixes * (poor ? 2 : 1) && backFromM_ - c.alongM > 15.0;
  const bool driftedOff = c.offsetM > (worked ? 1.5 : 1.0) * std::max(cfg_.driftOffMinM, cfg_.driftOffAccFactor * est.accuracyM);
  const bool steadyOff = c.offsetM > (worked ? 1.5 : 1.0) * std::max(cfg_.steadyOffMinM, cfg_.steadyOffAccFactor * est.accuracyM);
  turnCount_ = turnedOff ? turnCount_ + 1 : 0;
  driftCount_ = driftedOff ? driftCount_ + 1 : 0;
  steadyCount_ = steadyOff ? steadyCount_ + 1 : 0;

  const bool wasOn = !started_ || last_.onRoute;
  if (wasOn) {
    m.onRoute = !(goingBack || turnCount_ >= cfg_.turnOffFixes * (poor ? 3 : 1) || driftCount_ >= cfg_.driftOffFixes ||
                  steadyCount_ >= cfg_.steadyOffFixes);
    m.leftRoute = !m.onRoute;
    m.why = goingBack ? "back along it" : turnCount_ >= cfg_.turnOffFixes * (poor ? 3 : 1) ? "turned off" : driftCount_ >= cfg_.driftOffFixes ? "far off" : "beside it";
    m.goingBack = m.leftRoute && goingBack;
    m.sameWay = m.leftRoute && turnCount_ == 0 && backCount_ == 0 &&
                bearingDiffDeg(est.headingDeg, route_.segmentBearing(c.seg)) < 25.0;
  } else {
    // Back on route only when close and heading the same way.
    m.onRoute = c.offsetM < std::max(15.0, est.accuracyM) && (!headingKnown || c.headingDiff < 30.0);
    if (m.onRoute) turnCount_ = driftCount_ = steadyCount_ = 0;
  }
  if (est.coasting) {
    m.coasting = true;
    m.leftRoute = false;
    blindSince_ = !started_ && blindFrom_ >= 0.0 ? blindFrom_ : est.t;
    blindFromM_ = m.alongM;
  }
  cand_ = c;
  if (!m.onRoute) m.snapped = est.pos;  // off route: show where the car really is
  started_ = true;
  return last_ = m;
}

RouteMatch RouteMatcher::stay() {
  turnCount_ = driftCount_ = steadyCount_ = backCount_ = 0;
  last_.onRoute = true;
  last_.leftRoute = last_.sameWay = false;
  last_.snapped = cand_.point;
  return last_;
}

void RouteMatcher::setTiming(const std::vector<double>& atM, const std::vector<double>& elapsedS) {
  timeM_.clear();
  timeS_.clear();
  if (atM.size() != elapsedS.size() || atM.size() < 2) return;
  timeM_ = atM;
  timeS_ = elapsedS;
}

namespace {
double between(const std::vector<double>& x, const std::vector<double>& y, double v) {
  const size_t i = static_cast<size_t>(std::clamp<std::ptrdiff_t>(std::upper_bound(x.begin(), x.end(), v) - x.begin(), 1,
                                                                  static_cast<std::ptrdiff_t>(x.size()) - 1));
  const double d = x[i] - x[i - 1];
  return y[i - 1] + (d > 0.0 ? std::clamp((v - x[i - 1]) / d, 0.0, 1.0) : 1.0) * (y[i] - y[i - 1]);
}
}  // namespace

double RouteMatcher::timeAt(double alongM) const { return between(timeM_, timeS_, alongM); }
double RouteMatcher::placeAt(double elapsedS) const { return between(timeS_, timeM_, elapsedS); }

}  // namespace dm
