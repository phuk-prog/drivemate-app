#include "dm/map/follow.hpp"

#include <algorithm>
#include <cmath>
#include <iterator>

namespace dm::map {
namespace {

double ease(double dt, double tc) { return tc <= 0 ? 1.0 : 1.0 - std::exp(-dt / tc); }

double wrap180(double d) {
  d = std::fmod(d + 180.0, 360.0);
  if (d < 0) d += 360.0;
  return d - 180.0;
}

}  // namespace

double zoomForSpeed(double v) {
  const double mph = v * 2.236936;
  // (mph, zoom): town streets close up, motorways further out to see ahead.
  constexpr double kTable[][2] = {{0, 17.8}, {15, 17.8}, {30, 17.3}, {50, 16.7}, {70, 16.5}};
  if (mph <= kTable[0][0]) return kTable[0][1];
  for (size_t i = 1; i < std::size(kTable); ++i) {
    if (mph <= kTable[i][0]) {
      const double f = (mph - kTable[i - 1][0]) / (kTable[i][0] - kTable[i - 1][0]);
      return kTable[i - 1][1] + (kTable[i][1] - kTable[i - 1][1]) * f;
    }
  }
  return kTable[std::size(kTable) - 1][1];
}

void FollowCamera::setRoute(const std::vector<LatLon>& points) {
  // The same one again: nothing has changed.
  if (points.size() == route_.size() &&
      std::equal(points.begin(), points.end(), route_.begin(), [](LatLon a, LatLon b) { return a.lat == b.lat && a.lon == b.lon; }))
    return;
  route_ = points;
  // The last distance was along the old one: go by the place until the next update.
  in_.onRoute = false;
  cum_.assign(points.size(), 0.0);
  for (size_t i = 1; i < points.size(); ++i) cum_[i] = cum_[i - 1] + distanceM(points[i - 1], points[i]);
  newRoute_ = true;
}

LatLon FollowCamera::routeAt(double along, double* headingDeg) const {
  if (route_.size() < 2) return route_.empty() ? LatLon{} : route_[0];
  along = std::clamp(along, 0.0, cum_.back());
  size_t i = static_cast<size_t>(std::upper_bound(cum_.begin(), cum_.end(), along) - cum_.begin());
  i = std::clamp<size_t>(i, 1, route_.size() - 1);
  // Skip zero-length pieces for the heading.
  size_t a = i - 1, b = i;
  while (b + 1 < route_.size() && cum_[b] - cum_[a] < 0.5) ++b;
  const double seg = std::max(cum_[i] - cum_[i - 1], 1e-9);
  const double f = (along - cum_[i - 1]) / seg;
  if (headingDeg) *headingDeg = bearingDeg(route_[a], route_[b]);
  return {route_[i - 1].lat + (route_[i].lat - route_[i - 1].lat) * f,
          route_[i - 1].lon + (route_[i].lon - route_[i - 1].lon) * f};
}

std::vector<LatLon> FollowCamera::routeSlice(double fromM, double toM) const {
  std::vector<LatLon> out;
  if (route_.size() < 2 || toM <= fromM) return out;
  fromM = std::max(fromM, 0.0);
  toM = std::min(toM, cum_.back());
  out.push_back(routeAt(fromM, nullptr));
  for (size_t i = 0; i < route_.size(); ++i)
    if (cum_[i] > fromM && cum_[i] < toM) out.push_back(route_[i]);
  out.push_back(routeAt(toM, nullptr));
  return out;
}

void FollowCamera::update(const FollowInput& in) {
  in_ = in;
  fresh_ = true;
  if (!have_) {
    have_ = true;
    pose_.valid = true;
    pose_.pos = in.pos;
    pose_.headingDeg = pose_.bearingDeg = in.headingDeg;
    pose_.zoom = std::isnan(zoomOverride_) ? zoomForSpeed(in.speedMps) : zoomOverride_;
    pose_.pitchDeg = cfg_.pitchDeg;
    pose_.alongM = in.alongM;
    lastT_ = in.t;
  }
}

FollowPose FollowCamera::frame(double t) {
  if (!have_) return pose_;
  const double dt = std::clamp(t - lastT_, 0.0, 0.5);
  lastT_ = t;
  // Where the car should be now.
  const double ahead = std::clamp(t - in_.t, 0.0, cfg_.maxPredictS) * in_.speedMps;
  LatLon target;
  double heading = in_.headingDeg;
  double along = in_.alongM;
  if (in_.onRoute && route_.size() >= 2) {
    along = in_.alongM + ahead;
    // On the route the arrow points along the road, moving or stopped.
    target = routeAt(along, &heading);
  } else {
    // Off the route (just nearby, or lost): the car's own direction.
    target = ahead > 0 ? destination(in_.pos, in_.headingDeg, ahead) : in_.pos;
  }
  // Ease out the correction, not the motion: the drawn car carries an offset
  // from where it should be that dies away, so at steady speed it is never
  // behind. On the route the correction runs along the road, so the car stays on it.
  // A big one takes longer, so it glides rather than leaps.
  auto keep = [&](double offM) { return 1.0 - ease(dt, cfg_.posTimeS + std::min(0.6, std::fabs(offM) / 40.0)); };
  const bool byRoad = in_.onRoute && route_.size() >= 2;
  if (distanceM(pose_.pos, target) > cfg_.snapM) {
    offLat_ = offLon_ = offAlong_ = 0;
  } else if (byRoad && wasOnRoute_ && !newRoute_) {
    if (fresh_) {
      offAlong_ = pose_.alongM - along;
      // The route may pass here twice: a leap along it is not a drive along it.
      if (std::fabs(offAlong_) > cfg_.snapM) offAlong_ = 0;
    }
  } else if (fresh_ || newRoute_) {
    // Onto the route, off it, or onto another one: straight across.
    offLat_ = pose_.pos.lat - target.lat;
    offLon_ = pose_.pos.lon - target.lon;
    offAlong_ = 0;
  }
  const bool same = byRoad && wasOnRoute_ && !newRoute_;
  fresh_ = newRoute_ = false;
  wasOnRoute_ = byRoad;
  const double acrossKeep = keep(std::hypot(offLat_, offLon_ * std::cos(target.lat * 0.017453292519943295)) * 111320.0);
  offLat_ *= acrossKeep;
  offLon_ *= acrossKeep;
  offAlong_ *= keep(offAlong_);
  double drawn = along + offAlong_;
  if (same && drawn < pose_.alongM && pose_.alongM - along <= cfg_.holdM) drawn = pose_.alongM;
  offAlong_ = drawn - along;
  const LatLon at = byRoad ? routeAt(drawn, &heading) : target;
  pose_.pos = {at.lat + offLat_, at.lon + offLon_};
  pose_.alongM = drawn;
  const double kh = ease(dt, cfg_.headingTimeS);
  pose_.headingDeg = std::fmod(pose_.headingDeg + wrap180(heading - pose_.headingDeg) * kh + 360.0, 360.0);
  pose_.bearingDeg = pose_.headingDeg;
  // Closer in as a turn comes up, like a junction close-up; back out after it.
  pose_.toTurnM = in_.nextTurnAtM >= 0 && in_.onRoute ? in_.nextTurnAtM - along : -1;
  pose_.turnLengthM = in_.nextTurnEndM > in_.nextTurnAtM ? in_.nextTurnEndM - in_.nextTurnAtM : 0.0;
  // Faster: start sooner (about 18 s before the turn). Stay in until the turn
  // is done (round a roundabout to its exit).
  const double reach = std::max(cfg_.turnZoomM, in_.speedMps * 18);
  const double maxBoost = in_.closeUp ? cfg_.closeUpZoomMax : cfg_.turnZoomMax;
  double boost = 0;
  if (in_.onRoute && in_.nextTurnAtM >= 0 && pose_.toTurnM >= -15 - pose_.turnLengthM && pose_.toTurnM < reach)
    boost = maxBoost * std::clamp((reach - pose_.toTurnM) / (reach - 60), 0.0, 1.0);
  // Leave more of a large ring in view at low speed.
  // Far from the turn, zoom less so the turn stays in view: 18.8 when close, 18.3 at 300 m.
  const double farFrac = boost > 0 ? std::clamp((pose_.toTurnM - 60.0) / 240.0, 0.0, 1.0) : 0.0;
  double zoomCap = 18.8 - 0.5 * farFrac;
  if (boost > 0 && pose_.turnLengthM > 100.0)
    zoomCap = std::min(zoomCap, std::max(16.6, 18.8 - std::log2(pose_.turnLengthM / 100.0)));
  // The road bends before the turn, which would be past the side of the screen: further out, until it is on it.
  if (boost > 0 && byRoad && pose_.toTurnM > 0) {
    const LatLon turn = routeAt(in_.nextTurnAtM, nullptr);
    const double off = wrap180(bearingDeg(pose_.pos, turn) - pose_.bearingDeg) * 0.017453292519943295, far = distanceM(pose_.pos, turn);
    // Half the view is some 165 points wide at the car, and wider further up the tilted map.
    const double mpp = (std::fabs(std::sin(off)) * far - 0.06 * std::max(0.0, std::cos(off) * far)) / 165.0;
    if (mpp > 0) zoomCap = std::min(zoomCap, std::max(16.4, std::log2(78271.5 * std::cos(pose_.pos.lat * 0.017453292519943295) / mpp)));
  }
  const double zt = std::isnan(zoomOverride_) ? std::min(zoomForSpeed(in_.speedMps) + boost, zoomCap) : zoomOverride_;
  pose_.zoom += (zt - pose_.zoom) * ease(dt, std::isnan(zoomOverride_) ? (boost > 0 ? cfg_.turnTimeS : cfg_.zoomTimeS) : 0.05);
  // Tilt up at the junction (towards junctionPitchDeg) so the turn and the car are both visible.
  // Plan section 13: this replaces the old drop to 9 degrees, which flattened the view at the turn.
  const double junctionFrac = std::min(1.0, boost / cfg_.turnZoomMax);
  const double wantPitch = cfg_.pitchDeg + (cfg_.junctionPitchDeg - cfg_.pitchDeg) * junctionFrac;
  pose_.pitchDeg += (wantPitch - pose_.pitchDeg) * ease(dt, cfg_.turnTimeS);
  return pose_;
}

}  // namespace dm::map
