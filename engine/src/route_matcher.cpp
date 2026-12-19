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
    const double coastPredicted = last_.alongM + avgSpeed_ * dt;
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

  // Smoothed speed (time constant 8 s) for coasting: one fix's speed can be off.
  const double w = started_ ? std::min(1.0, dt / 8.0) : 1.0;
  avgSpeed_ += w * (est.speedMps - avgSpeed_);

  Candidate c;
  if (started_ && last_.onRoute) {
    const double back = 30.0 + 2.0 * est.accuracyM;
    const double fwd = 60.0 + 2.0 * est.accuracyM + est.speedMps * dt;
    c = best(est, last_.alongM - back, predicted + fwd, predicted);
  }
  // First fix, back from off route, or nothing near: search the whole route.
  if (c.cost > 1e299 || c.offsetM > 150.0) {
    c = best(est, 0.0, route_.lengthM(), started_ && last_.onRoute ? predicted : kNoValue);
  }

  m.alongM = c.alongM;
  m.offsetM = c.offsetM;
  m.headingDiffDeg = c.headingDiff;
  m.snapped = c.point;
  m.remainingM = route_.lengthM() - c.alongM;

  // Off-route decision. Three ways to leave: turning off (far enough and
  // heading the wrong way), drifting off (clearly too far, whatever the
  // heading), or steadily alongside (a slip road next to the route).
  const bool headingKnown = est.speedMps >= cfg_.headingMinSpeed;
  const bool turnedOff = headingKnown &&
                         c.offsetM > std::max(cfg_.turnOffMinM, cfg_.turnOffAccFactor * est.accuracyM) &&
                         c.headingDiff > cfg_.turnOffHeadingDeg;
  const bool driftedOff = c.offsetM > std::max(cfg_.driftOffMinM, cfg_.driftOffAccFactor * est.accuracyM);
  const bool steadyOff = c.offsetM > std::max(cfg_.steadyOffMinM, cfg_.steadyOffAccFactor * est.accuracyM);
  turnCount_ = turnedOff ? turnCount_ + 1 : 0;
  driftCount_ = driftedOff ? driftCount_ + 1 : 0;
  steadyCount_ = steadyOff ? steadyCount_ + 1 : 0;

  const bool wasOn = !started_ || last_.onRoute;
  if (wasOn) {
    m.onRoute = !(turnCount_ >= cfg_.turnOffFixes || driftCount_ >= cfg_.driftOffFixes ||
                  steadyCount_ >= cfg_.steadyOffFixes);
    m.leftRoute = !m.onRoute;
  } else {
    // Back on route only when close and heading the same way.
    m.onRoute = c.offsetM < std::max(15.0, est.accuracyM) && (!headingKnown || c.headingDiff < 30.0);
    if (m.onRoute) turnCount_ = driftCount_ = steadyCount_ = 0;
  }
  if (!m.onRoute) m.snapped = est.pos;  // off route: show where the car really is
  started_ = true;
  return last_ = m;
}

}  // namespace dm
