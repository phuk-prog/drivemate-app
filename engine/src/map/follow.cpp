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

namespace {

// Straight lines between (mph, value) points.
template <size_t N>
double byMph(const double (&t)[N][2], double mph) {
  if (mph <= t[0][0]) return t[0][1];
  for (size_t i = 1; i < N; ++i)
    if (mph <= t[i][0]) return t[i - 1][1] + (t[i][1] - t[i - 1][1]) * (mph - t[i - 1][0]) / (t[i][0] - t[i - 1][0]);
  return t[N - 1][1];
}

// What sort of road it is, as a speed: mostly the car's own, partly the limit, so that a queue on a motorway is not a side street.
double roadMph(double v, int limitMph) {
  const double mph = v * kMphPerMps;
  return limitMph > 0 ? 0.6 * mph + 0.4 * limitMph : mph;
}

// One step of a critically damped spring towards `to`.
void spring(double& x, double& v, double to, double w, double dt) {
  const double k = std::exp(-w * dt), d = x - to, c = v + w * d;
  x = to + (d + c * dt) * k;
  v = (v - w * c * dt) * k;
}

}  // namespace

CameraMode cameraMode(bool byHand, bool wholeRoute, bool browsing, bool driving, const FollowPose& pose) {
  if (byHand) return CameraMode::Manual;
  if (wholeRoute) return driving ? CameraMode::Overview : CameraMode::Preview;
  if (browsing) return CameraMode::Idle;
  if (pose.arriving) return CameraMode::Arrival;
  return pose.nearTurn >= 0.5 ? CameraMode::Junction : CameraMode::Cruise;
}

// The immersive view's: high enough that the picture holds the road of the next minute and more (some 70 seconds of it, at a tilt of 60 degrees),
// whatever the speed; in town the next few hundred metres.
double closeZoom(double mph) { return std::clamp(18.2 - std::log2(std::max(mph, 1.0) / 30.0), 16.85, 18.3); }

double zoomForSpeed(double v, int limitMph) {
  static constexpr double kTable[][2] = {{0, 18.1}, {15, 18.0}, {25, 17.4}, {35, 16.8}, {45, 16.1}, {55, 15.5}, {65, 14.8}, {72, 14.5}};
  return byMph(kTable, roadMph(v, limitMph));
}

double pitchForSpeed(double v, int limitMph) {
  static constexpr double kTable[][2] = {{0, 34}, {12, 38}, {22, 46}, {40, 50}, {60, 54}, {70, 55}};
  return byMph(kTable, roadMph(v, limitMph));
}

void FollowCamera::setRoute(const std::vector<LatLon>& points, std::vector<double> cum) {
  // The same one again: nothing has changed.
  if (points.size() == route_.size() &&
      std::equal(points.begin(), points.end(), route_.begin(), [](LatLon a, LatLon b) { return a.lat == b.lat && a.lon == b.lon; }))
    return;
  route_ = points;
  // The last distance was along the old one: go by the place until the next update.
  in_.onRoute = false;
  if (cum.size() == points.size()) {
    cum_ = std::move(cum);
  } else {
    cum_.assign(points.size(), 0.0);
    for (size_t i = 1; i < points.size(); ++i) cum_[i] = cum_[i - 1] + distanceM(points[i - 1], points[i]);
  }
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

bool FollowCamera::placeOn(double alongM, LatLon* at) const {
  if (route_.size() < 2) return false;
  *at = routeAt(std::min(alongM + 0.5, cum_.back()), nullptr);
  return true;
}

void FollowCamera::update(const FollowInput& in) {
  in_ = in;
  fresh_ = true;
  if (!have_) {
    have_ = true;
    pose_.valid = true;
    pose_.pos = in.pos;
    pose_.headingDeg = in.headingDeg;
    pose_.bearingDeg = view_ == FollowView::North ? 0.0 : in.headingDeg;
    pose_.zoom = std::isnan(zoomOverride_) ? zoomForSpeed(in.speedMps, in.limitMph) : zoomOverride_;
    pose_.pitchDeg = browse_ ? 20.0 : view_ != FollowView::Tilted ? 0.0 : pitchForSpeed(in.speedMps, in.limitMph);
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
  pose_.bearingDeg = view_ == FollowView::North ? 0.0 : pose_.headingDeg;
  // Closer in as a turn comes up, like a junction close-up; back out after it.
  pose_.toTurnM = in_.nextTurnAtM >= 0 && in_.onRoute ? in_.nextTurnAtM - along : -1;
  pose_.turnLengthM = in_.nextTurnEndM > in_.nextTurnAtM ? in_.nextTurnEndM - in_.nextTurnAtM : 0.0;
  // Faster: start sooner (about 18 s before the turn). Stay in until the turn
  // is done (round a roundabout to its exit).
  const double reach = std::max(cfg_.turnZoomM, in_.speedMps * 18);
  double near = 0;  // 0 on the open road, 1 at the turn
  if (in_.onRoute && in_.nextTurnAtM >= 0 && pose_.toTurnM >= -15 - pose_.turnLengthM && pose_.toTurnM < reach)
    near = std::clamp((reach - pose_.toTurnM) / (reach - 60), 0.0, 1.0);
  const double mph = in_.speedMps * kMphPerMps;
  // The last 150 m: close enough to pick out the building.
  const double toEnd = in_.onRoute && in_.arriveAtM >= 0 ? in_.arriveAtM - pose_.alongM : 1e9;
  const bool arriving = toEnd < 150.0;
  if (arriving) near = std::max(near, std::clamp((150.0 - toEnd) / 70.0, 0.0, 1.0));

  pose_.nearTurn = near;
  pose_.arriving = arriving;

  // The open road's zoom: in at once, out only when it is wanted for a while.
  const bool close = close_ && byRoad && !browse_ && !calm_ && view_ == FollowView::Tilted;
  const double road = close ? closeZoom(roadMph(in_.speedMps, in_.limitMph)) : zoomForSpeed(in_.speedMps, in_.limitMph);
  if (cruiseZoom_ < 0 || road >= cruiseZoom_ - 0.05 || near > 0) {
    cruiseZoom_ = road;
    outT_ = -1;
  } else if (outT_ < 0) {
    outT_ = t;
  } else if (t - outT_ >= cfg_.outAfterS) {
    cruiseZoom_ = road;  // and on from here with every frame, until it is there
  }

  // At the turn: close enough to see its shape. A slip road or fork is seen from further back.
  const double atTurn = arriving ? 18.6 : in_.closeUp ? 16.9 : std::clamp(18.8 - (mph - 20.0) * 0.035, 17.2, 18.8);
  double want = cruiseZoom_ + std::max(0.0, atTurn - cruiseZoom_) * near;
  // Far from the turn, zoom less so the turn stays in view: 18.8 when close, 18.3 at 300 m.
  const double farFrac = near > 0 ? std::clamp((pose_.toTurnM - 60.0) / 240.0, 0.0, 1.0) : 0.0;
  double zoomCap = 18.8 - 0.5 * farFrac;
  // Leave more of a large ring in view.
  if (near > 0 && pose_.turnLengthM > 100.0)
    zoomCap = std::min(zoomCap, std::max(16.6, 18.8 - std::log2(pose_.turnLengthM / 100.0)));

  // Tilt: low and far ahead on the open road; at a turn just enough to see it and the car; higher over a roundabout, so that all
  // of the ring shows; low at a motorway split, where the lanes part a long way ahead.
  const double open = std::isnan(cfg_.pitchDeg) ? (close ? 60.0 : pitchForSpeed(in_.speedMps, in_.limitMph)) : cfg_.pitchDeg;
  const bool ring = pose_.turnLengthM > 30.0 && !in_.closeUp;
  const double turnPitch = !std::isnan(cfg_.junctionPitchDeg) ? cfg_.junctionPitchDeg : in_.closeUp ? std::max(open, 50.0) : ring ? (close ? 38.0 : 27.0) : close ? 48.0 : 34.0;
  // Lanes in space: seen from low down, until the car is nearly at their end; then the turn is what matters.
  const bool lanes = lanesTo_ > 0 && byRoad && !browse_ && !calm_ && view_ == FollowView::Tilted && !arriving &&
                     pose_.alongM > lanesFrom_ - std::max(120.0, in_.speedMps * 6) && pose_.alongM < lanesTo_ - 12;
  if (lanes) want = std::max(want, std::clamp(19.1 - (mph - 25.0) * 0.02, 18.3, 19.1));
  const double wantPitch = lanes ? 60.0 : browse_ ? 20.0 : view_ != FollowView::Tilted ? 0.0 : calm_ ? 38.0 : open + (turnPitch - open) * near;

  // The road bends before the turn, which would be past the side of the screen: further out, until it is on it. Not so
  // far that the road the car is on is lost among a whole district: that turn comes into view by itself round the bend.
  if (near > 0 && byRoad && pose_.toTurnM > 0) {
    const LatLon turn = routeAt(in_.nextTurnAtM, nullptr);
    const double off = wrap180(bearingDeg(pose_.pos, turn) - pose_.bearingDeg) * 0.017453292519943295, far = distanceM(pose_.pos, turn);
    // Half the view is some 165 points wide at the car, and wider further up the tilted map.
    const double mpp = (std::fabs(std::sin(off)) * far - 0.14 * std::sin(wantPitch * 0.017453292519943295) * std::max(0.0, std::cos(off) * far)) / 165.0;
    if (mpp > 0) zoomCap = std::min(zoomCap, std::max(std::min(cruiseZoom_, std::max(16.4, cruiseZoom_ - 0.8)), std::log2(78271.5 * std::cos(pose_.pos.lat * 0.017453292519943295) / mpp)));
  }
  want = std::min(want, zoomCap);
  // A bend: the road of the next seconds stays on the screen, not past its side.
  if (byRoad && near < 0.5 && in_.speedMps > 5) {
    double wide = 0;
    for (const double s : {3.0, 6.0, 9.0}) {
      const double ahead = in_.speedMps * s;
      if (pose_.alongM + ahead > cum_.back()) break;
      const LatLon q = routeAt(pose_.alongM + ahead, nullptr);
      const double off = wrap180(bearingDeg(pose_.pos, q) - pose_.bearingDeg) * 0.017453292519943295, far = distanceM(pose_.pos, q);
      wide = std::max(wide, (std::fabs(std::sin(off)) * far - 0.14 * std::sin(wantPitch * 0.017453292519943295) * std::max(0.0, std::cos(off) * far)) / 150.0);
    }
    if (wide > 0) want = std::min(want, std::max(want - 0.6, std::log2(78271.5 * std::cos(pose_.pos.lat * 0.017453292519943295) / wide)));
  }
  if (!std::isnan(zoomOverride_)) {
    pose_.zoom += (zoomOverride_ - pose_.zoom) * ease(dt, 0.05);
    zoomV_ = 0;
  } else {
    spring(pose_.zoom, zoomV_, want, (want > pose_.zoom ? cfg_.inPerS : cfg_.outPerS) * (calm_ ? 0.5 : 1.0), dt);
  }
  spring(pose_.pitchDeg, pitchV_, wantPitch, near > 0 ? cfg_.inPerS : cfg_.outPerS, dt);
  return pose_;
}

}  // namespace dm::map
