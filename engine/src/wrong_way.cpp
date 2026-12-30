#include "dm/wrong_way.hpp"

#include <algorithm>
#include <cmath>

#include "dm/roadside.hpp"

namespace dm {

WrongWay::Look WrongWay::look(const RoutingCore& core, LatLon p, double headingDeg) {
  Look l;
  const double pad = 0.0005, wide = pad / std::max(0.2, std::cos(p.lat * 3.14159265358979 / 180.0));
  for (const int32_t piece : core.piecesIn(p.lat - pad, p.lon - wide, p.lat + pad, p.lon + wide)) {
    RoutingCore::SegmentInfo s;
    if (!core.segment(piece, &s)) continue;
    for (size_t i = 1; i < s.points.size(); ++i) {
      const double d = distanceToPieceM(p, s.points[i - 1], s.points[i], nullptr);
      if (d > 45.0) continue;
      const double off = bearingDiffDeg(headingDeg, bearingDeg(s.points[i - 1], s.points[i]));
      const bool forth = off <= 30.0, back = off >= 150.0;
      if (!forth && !back) {
        l.crossing |= d < 12.0;
        continue;
      }
      if (forth ? s.along : s.back) {
        l.right = std::min(l.right, d);
        if (s.along != s.back) l.oneWay = std::min(l.oneWay, d);
      }
      else if (forth ? s.back : s.along) l.wrong = std::min(l.wrong, d);
    }
  }
  return l;
}

void WrongWay::forget() { sinceT_ = -1.0, wrongSum_ = rightSum_ = 0.0, looks_ = 0, alone_ = true; }

bool WrongWay::update(const RoutingCore& core, const GpsEstimate& est) {
  if (est.t - lookedT_ < 0.9) return on_;
  if (est.t - lookedT_ > 10.0) on_ = false, entered_ = false, otherLooks_ = 0, headings_.clear(), forget();  // too long ago to go on from
  // Slow, or not sure where: nothing new is known. (Someone who parks or reverses is not on the wrong side of a motorway.)
  // Only the receiver's own direction: one worked out from places that are off is off itself.
  const double heading = est.courseDeg;
  if (est.valid && !est.coasting && est.speedMps >= 2.0 && !std::isnan(heading)) {
    // A turn at a junction, not a bend: from here on it can be on the other side.
    while (!headings_.empty() && est.t - headings_.front().first > 15.0) headings_.pop_front();
    if (std::any_of(headings_.begin(), headings_.end(), [&](const auto& h) { return bearingDiffDeg(h.second, heading) > 60.0; })) {
      proper_ = false, properLooks_ = 0, entered_ = true;
      headings_.clear();
    }
    headings_.emplace_back(est.t, heading);
  }
  if (!est.valid || est.coasting || est.accuracyM > 10.0 || est.speedMps < 5.0 || std::isnan(heading)) return on_ && est.t - lookedT_ < 8.0;
  lookedT_ = est.t;
  const Look l = look(core, est.pos, heading);
  if (l.crossing) return on_;

  if (l.oneWay <= 9.0 && l.oneWay <= l.right + 1.0 && l.wrong - l.right >= 3.0) {
    if (++properLooks_ >= 4) proper_ = true;
  } else if (l.wrong - l.right < 0.0) {
    properLooks_ = 0;
  }
  // On a road for both directions for a while: what was true before says nothing about the next one.
  noneLooks_ = l.right <= 9.0 && l.oneWay > 25.0 ? noneLooks_ + 1 : 0;
  if (noneLooks_ >= 8) proper_ = false;
  if (l.wrong - l.right > 3.0 && ++otherLooks_ >= 4) entered_ = true;

  if (l.wrong > 9.0 || l.right - l.wrong < 3.0) {
    if (++clear_ >= 2) on_ = false, forget();
    return on_;
  }
  clear_ = 0;
  if (sinceT_ < 0.0) sinceT_ = est.t, since_ = est.pos;
  ++looks_;
  wrongSum_ += l.wrong;
  rightSum_ += std::min(l.right, 45.0);
  alone_ = alone_ && l.wrong <= 7.0 && l.right > std::max(24.0, l.wrong + 18.0);
  if (proper_) return on_;
  const double lasted = est.t - sinceT_, gone = distanceM(since_, est.pos), wrong = wrongSum_ / looks_, right = rightSum_ / looks_;
  if (alone_ && (entered_ || right >= 40.0) && lasted >= 4.0 && gone >= 50.0) on_ = true;
  if (!entered_) return on_;
  // Two carriageways: right on the wrong one, and the proper one further off than a poor GPS wanders. Many are only 12 to 14 m apart: there
  // nobody can tell from places alone, and nothing is said. (Most who go wrong come up a slip road, and that is told above.)
  if (lasted >= 9.0 && gone >= 150.0 && looks_ >= 7 && wrong <= 5.0 && right - wrong >= 14.0) on_ = true;
  return on_;
}

bool WrongWay::toSay(double t) {
  if (!on_ || t - saidT_ < 12.0) return false;
  saidT_ = t;
  return true;
}

}  // namespace dm
