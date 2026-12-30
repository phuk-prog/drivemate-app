#include "dm/free_drive.hpp"

#include <algorithm>
#include <cmath>
#include <unordered_set>

namespace dm {
namespace {

std::string firstRef(const Tags& t) {
  std::string r = t.get("ref");
  if (const size_t semi = r.find(';'); semi != std::string::npos) r.resize(semi);
  return r.size() <= 12 ? r : "";
}

bool isLink(const std::string& highway) { return highway.size() > 5 && highway.compare(highway.size() - 5, 5, "_link") == 0; }

}  // namespace

int64_t FreeDrive::wayOf(int32_t state) const {
  RoutingCore::SegmentInfo s;
  return state >= 0 && core_.segment(state >> 1, &s) ? s.way : 0;
}

bool FreeDrive::sameRoad(int64_t a, int64_t b) const {
  if (a == b) return true;
  const Tags *x = tags_.way(a), *y = tags_.way(b);
  if (!x || !y || isLink(x->get("highway")) != isLink(y->get("highway"))) return false;
  const std::string rx = firstRef(*x), ry = firstRef(*y);
  if (!rx.empty() || !ry.empty()) return rx == ry;
  return !x->get("name").empty() && x->get("name") == y->get("name");
}

Route FreeDrive::ahead(const RoutingCore::OnPiece& on) const {
  Route r;
  r.points.push_back(on.foot);
  std::unordered_set<int32_t> been;
  std::vector<int32_t> next;
  int32_t state = on.state;
  double gone = 0.0, skip = on.fromStartM;
  while (state >= 0 && gone < cfg_.lookAheadM && been.insert(state).second) {
    RoutingCore::SegmentInfo s;
    if (!core_.segment(state >> 1, &s) || s.points.size() < 2) break;
    if (state & 1) std::reverse(s.points.begin(), s.points.end());
    double at = 0.0;
    for (size_t i = 1; i < s.points.size(); ++i) {
      at += distanceM(s.points[i - 1], s.points[i]);
      if (at <= skip + 0.5) continue;
      gone += distanceM(r.points.back(), s.points[i]);
      r.points.push_back(s.points[i]);
      r.ways.push_back(s.way);
    }
    skip = 0.0;
    const double heading = bearingDeg(s.points[s.points.size() - 2], s.points.back());
    // On along the same road; where it changes its name, only if there is no choice.
    core_.leadsTo(state, next);
    std::vector<int32_t> same;
    for (const int32_t n : next) {
      RoutingCore::SegmentInfo o;
      if (!core_.segment(n >> 1, &o) || o.points.size() < 2) continue;
      if (n & 1) std::reverse(o.points.begin(), o.points.end());
      if (sameRoad(s.way, o.way) && bearingDiffDeg(heading, bearingDeg(o.points[0], o.points[1])) < 60.0) same.push_back(n);
    }
    std::sort(same.begin(), same.end());
    same.erase(std::unique(same.begin(), same.end()), same.end());
    state = same.size() == 1 ? same.front() : same.empty() && next.size() == 1 ? next.front() : -1;
  }
  return r;
}

FreeDriveState FreeDrive::update(const GpsEstimate& est) {
  FreeDriveState s;
  if (!est.valid) return s;
  s.wrongWay = wrongWay_.update(core_, est);
  if (wrongWay_.toSay(est.t)) {
    s.say.push_back(WrongWay::kSaid);
    promptT_ = est.t;
  }
  // Standing still, the direction is not known: it stays where it was.
  if (est.speedMps < 2.0 && last_.sure && distanceM(est.pos, last_.place) < 40.0) {
    last_.say.clear();
    last_.wrongWay = s.wrongWay;
    return last_;
  }
  // Without a position that can be leaned on nothing is claimed: a tunnel may have any road over it.
  if (est.track != TrackState::Tracked || est.speedMps < 2.0) {
    last_ = s;
    return s;
  }

  std::vector<RoutingCore::OnPiece> fits;
  for (const auto& p : core_.roadsAt(est.pos, cfg_.maxOffM))
    if (p.state >= 0 && bearingDiffDeg(p.bearingDeg, est.headingDeg) <= 35.0) fits.push_back(p);
  if (fits.empty()) {
    way_ = 0;
    last_ = s;
    return s;
  }
  // How far off it is, counting a direction that does not quite fit.
  const auto cost = [&](const RoutingCore::OnPiece& p) { return p.distanceM + 0.25 * bearingDiffDeg(p.bearingDeg, est.headingDeg); };
  std::sort(fits.begin(), fits.end(), [&](const auto& a, const auto& b) { return cost(a) < cost(b); });
  RoutingCore::OnPiece on = fits.front();
  bool sure = true;
  const int64_t best = wayOf(on.state);
  for (const auto& p : fits)
    if (!sameRoad(best, wayOf(p.state)) && cost(p) - cost(on) < cfg_.clearByM) sure = false;
  if (way_ != 0 && !sameRoad(way_, best)) {
    // Another road than a moment ago: believed at once when nothing else fits, else after three fixes that say so.
    const auto was = std::find_if(fits.begin(), fits.end(), [&](const auto& p) { return sameRoad(way_, wayOf(p.state)); });
    otherFits_ = other_ != 0 && sameRoad(other_, best) ? otherFits_ + 1 : 1;
    other_ = best;
    if (was != fits.end() && otherFits_ < 3) {
      on = *was;
      sure = true;
    }
  } else {
    other_ = 0;
    otherFits_ = 0;
    if (way_ != 0) sure = true;
  }
  if (!sure) {
    last_ = s;
    return s;
  }
  way_ = wayOf(on.state);
  s.sure = true;
  s.place = on.foot;
  const Tags* t = tags_.way(way_);
  if (t) {
    s.name = t->get("name");
    s.ref = firstRef(*t);
    const std::string& h = t->get("highway");
    const bool motorway = h == "motorway" || h == "motorway_link";
    if (!s.ref.empty()) s.refStyle = motorway ? RefStyle::Motorway : h == "trunk" || h == "trunk_link" ? RefStyle::Primary : RefStyle::Other;
    const int sign = speedLimitMph(*t);
    s.limitMph = vehicleLimitMph(vehicle_, sign, motorway, sign >= 50 && t->get("oneway") == "yes", vehicle_.kind == Vehicle::Lorry && lowerLorryLimits(est.pos));
  }

  if (roadside_) {
    const Route road = ahead(on);
    if (road.points.size() >= 2) {
      std::vector<double> at(road.points.size(), 0.0);
      for (size_t i = 1; i < at.size(); ++i) at[i] = at[i - 1] + distanceM(road.points[i - 1], road.points[i]);
      uint32_t seen = 0;
      for (const Roadside::Passed& p : roadside_->spotsOn(road, at)) {
        // Whether the lights a camera watches are on this road is not known here: only one that is right beside it.
        if (seen >> p.kind & 1 || !spotMatters(p, vehicle_) || (p.kind == Roadside::Spot::RedLight && p.offM > 15.0)) continue;
        seen |= 1u << p.kind;
        s.spots.push_back(p);
      }
      const auto cams = cfg_.warnCameras ? roadside_->camerasOn(road, at) : std::vector<double>{};
      if (!cams.empty()) {
        s.nextCameraM = cams.front();
        for (const auto& z : roadside_->zonesOn(road, at)) s.averageCameras = s.averageCameras || std::fabs(z.first - cams.front()) < 60.0;
        const size_t seg = static_cast<size_t>(std::lower_bound(at.begin(), at.end(), cams.front()) - at.begin());
        const LatLon place = road.points[std::min(seg, road.points.size() - 1)];
        const double reach = std::clamp(std::max(est.speedMps, 8.0) * (20.0 + cfg_.speechLeadS), 150.0, 650.0);
        const bool told = std::any_of(said_.begin(), said_.end(), [&](LatLon p) { return distanceM(p, place) < 120.0; });
        if (!told && s.nextCameraM <= reach && s.nextCameraM > est.speedMps * 2.0 && est.t - promptT_ >= cfg_.minPromptGapS) {
          s.say.push_back(s.averageCameras ? "Average speed cameras ahead" : "Speed camera ahead");
          promptT_ = est.t;
          said_.push_back(place);
          if (said_.size() > 8) said_.erase(said_.begin());
        }
      }
    }
  }
  last_ = s;
  return s;
}

}  // namespace dm
