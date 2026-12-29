#include "dm/wrong_way.hpp"

#include <algorithm>
#include <cmath>

#include "dm/roadside.hpp"

namespace dm {

bool WrongWay::against(const RoutingCore& core, LatLon p, double headingDeg) {
  const double pad = 0.0005, wide = pad / std::max(0.2, std::cos(p.lat * 3.14159265358979 / 180.0));
  double wrong = 1e9, right = 1e9;
  for (const int32_t piece : core.piecesIn(p.lat - pad, p.lon - wide, p.lat + pad, p.lon + wide)) {
    RoutingCore::SegmentInfo s;
    if (!core.segment(piece, &s)) continue;
    for (size_t i = 1; i < s.points.size(); ++i) {
      const double d = distanceToPieceM(p, s.points[i - 1], s.points[i], nullptr);
      if (d > 45.0) continue;
      const double off = bearingDiffDeg(headingDeg, bearingDeg(s.points[i - 1], s.points[i]));
      const bool forth = off <= 30.0, back = off >= 150.0;
      // A road that crosses, or one at an angle that may be driven: the car may be turning into it.
      if (!forth && !back) {
        if (d < 12.0) right = std::min(right, d + 8.0);
        continue;
      }
      if (forth ? s.along : s.back) right = std::min(right, d);
      else if (forth ? s.back : s.along) wrong = std::min(wrong, d);
    }
  }
  return wrong <= 7.0 && right > std::max(20.0, wrong + 14.0);
}

bool WrongWay::update(const RoutingCore& core, const GpsEstimate& est) {
  if (est.t - lookedT_ < 0.9) return on_;
  if (est.t - lookedT_ > 10.0) on_ = false, sinceT_ = -1.0;  // too long ago to go on from
  // Slow, or not sure where: nothing new is known. (Someone who parks or reverses is not on the wrong side of a motorway.)
  if (!est.valid || est.coasting || est.accuracyM > 10.0 || est.speedMps < 5.0) return on_ && est.t - lookedT_ < 8.0;
  lookedT_ = est.t;
  if (!against(core, est.pos, std::isnan(est.courseDeg) ? est.headingDeg : est.courseDeg)) {
    sinceT_ = -1.0;
    if (++clear_ >= 2) on_ = false;
    return on_;
  }
  clear_ = 0;
  if (sinceT_ < 0.0) sinceT_ = est.t, since_ = est.pos;
  if (est.t - sinceT_ >= 4.0 && distanceM(since_, est.pos) >= 50.0) on_ = true;
  return on_;
}

bool WrongWay::toSay(double t) {
  if (!on_ || t - saidT_ < 12.0) return false;
  saidT_ = t;
  return true;
}

}  // namespace dm
