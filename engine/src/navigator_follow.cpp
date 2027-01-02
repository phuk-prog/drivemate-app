// Is the car still on the route? Each part looks at one sign of it; Navigator::step has the order.
#include "navigator_parts.hpp"

namespace dm {

using namespace nav;

void Navigator::wrongWay(Now& now) {
  const GpsEstimate& raw = now.raw;
  const GpsEstimate& est = now.est;
  NavState& s = now.s;
  if (firstT_ < 0.0) firstT_ = lastRerouteTry_ = est.t;
  // Before all else, on the route or off it.
  {
    // Known to have slid to one side lately: then it cannot say which of two carriageways the car is on.
    GpsEstimate seen = raw;
    if (std::hypot(biasE_, biasN_) >= 6.0) seen.accuracyM = std::max(seen.accuracyM, 99.0);
    s.wrongWay = wrongWay_.update(core_, seen);
  }
  if (wrongWay_.toSay(est.t)) {
    lastAlertKind_ = Alert::WrongWay;
    s.say.push_back(lastAlert_ = WrongWay::kSaid);
    lastPromptT_ = est.t;
  }
  if (est.speedMps >= 3.0 && !est.coasting) headingT_ = est.t;
  if (!est.coasting && est.accuracyM <= 20.0) {
    if (++goodFixes_ >= 3) settled_ = true;
  } else {
    goodFixes_ = 0;
  }
}

// Without GPS for long, the car may be in a queue well behind: it is held at the next turn.
void Navigator::waitForSignal(Now& now) {
  GpsEstimate& est = now.est;
  RouteMatch& m = now.m;
  // Without GPS for long, the car may be in a queue well behind: wait at the next turn for the signal
  // to come back, rather than read out one turn after another.
  double hold = 1e18;
  if (est.coasting && matcher_->blindS() > cfg_.blindSureS) {
    const double at = matcher_->last().alongM;
    for (size_t k = 1; k < guidance_.steps.size(); ++k) {
      const Step& st = guidance_.steps[k];
      if (st.type == Maneuver::Continue || st.atM <= at) continue;
      hold = std::max(at, st.atM - 10.0);
      break;
    }
  }
  matcher_->holdAt(hold);
  // Less what the GPS has slid to one side by itself.
  if (!est.coasting && (biasE_ != 0.0 || biasN_ != 0.0))
    est.pos = destination(destination(est.pos, 90.0, -biasE_), 0.0, -biasN_);
  m = matcher_->update(est);
  if (m.leftRoute) why_ = m.why;
  else if (m.onRoute) why_ = "";
}

// Where the GPS is off to one side by itself, and where the car has steered there.
void Navigator::steering(Now& now) {
  const GpsEstimate& est = now.est;
  const RouteMatch& m = now.m;
  // To one side of the route but still going its way: tall buildings and trees do that to GPS. The car has
  // only left if there is another road there for it to be on.
  // A car that has moved over has steered there; a drifting GPS moves over with the car still pointing
  // straight along the road. (The heading comes from Doppler, which walls hardly disturb.)
  if (m.coasting || !m.onRoute) {
    if (!m.leftRoute) steeredM_ = steeredVar_ = 0.0;
    if (m.coasting) beside_ = 45, drivenM_ = 1e9;  // what it did without GPS is not known
  } else if (est.speedMps >= 2.0 && steeredT_ > 0.0) {
    const double dt = std::clamp(est.t - steeredT_, 0.0, 3.0);
    const double course = std::isnan(est.courseDeg) ? est.headingDeg : est.courseDeg;
    // Against the way the road goes about here: in a bend, a few metres early or late is no steering.
    double d = std::remainder(course - line_->bearingAt(m.alongM), 360.0);
    for (const double x : {-20.0, -10.0, 10.0, 20.0}) {
      const double o = std::remainder(course - line_->bearingAt(std::clamp(m.alongM + x, 0.0, line_->lengthM())), 360.0);
      if (d * o <= 0.0 && std::fabs(d - o) < 60.0) d = 0.0;
      else if (std::fabs(o) < std::fabs(d)) d = o;
    }
    if (std::fabs(d) < 100.0) {
      const double keep = std::exp(-dt / 25.0), doubt = est.speedMps * dt * 0.045;  // a receiver's direction is good to 2 or 3 degrees
      steeredM_ = steeredM_ * keep + est.speedMps * dt * std::sin(d * kRad);
      steeredVar_ = steeredVar_ * keep * keep + doubt * doubt;
    }
  }
  if (m.onRoute && !m.coasting && est.speedMps >= 2.0 && steeredT_ > 0.0 && m.headingDiffDeg < 25.0) {
    const double dt = std::clamp(est.t - steeredT_, 0.0, 3.0);
    const double way = line_->bearingAt(m.alongM);
    // To the right of the route, and how much of that no steering explains.
    const double right = m.offsetM * std::sin((bearingDeg(m.snapped, est.pos) - way) * kRad);
    const double strange = right - steeredM_;
    const double keep = std::exp(-dt / 120.0);
    biasE_ *= keep;
    biasN_ *= keep;
    if (strange * right > 0.0) {
      const double step = std::clamp(0.2 * dt * std::copysign(std::min(std::fabs(strange), std::fabs(right)), right), -3.0 * dt, 3.0 * dt);
      biasE_ += step * std::cos(way * kRad);
      biasN_ -= step * std::sin(way * kRad);
    }
    const double size = std::hypot(biasE_, biasN_);
    if (size > cfg_.biasMaxM) biasE_ *= cfg_.biasMaxM / size, biasN_ *= cfg_.biasMaxM / size;
  } else if (m.coasting) {
    biasE_ = biasN_ = 0.0;
  }
  steeredT_ = est.t;
}

// Put right by a lot, yet as it came it sits squarely on another road going the same way, and goes on doing
// so: that is a car on that road (a service road beside the main one), not a slide.
void Navigator::onAnotherRoad(Now& now) {
  const GpsEstimate& raw = now.raw;
  const GpsEstimate& est = now.est;
  RouteMatch& m = now.m;
  if (m.onRoute && !m.coasting && est.speedMps >= 3.0 && est.accuracyM <= 10.0 && std::hypot(biasE_, biasN_) >= 8.0) {
    RoutingCore::NearRoad q;
    const double beside = distanceM(raw.pos, m.snapped);
    const bool there = beside >= 14.0 && core_.nearestRoad(raw.pos, raw.headingDeg, 25.0, &q) && q.distanceM <= 6.0 &&
                       q.distanceM + 8.0 <= beside && !routeUsesWayNear(q.way, m.alongM);
    other_ = there ? other_ + 1 : std::max(0, other_ - 2);
    if (other_ >= 60) {
      other_ = 0;
      m.onRoute = false;
      m.leftRoute = true;
      m.sameWay = false;
      otherwise_ = true;
      why_ = "on another road for long";
    }
  } else if (est.speedMps >= 3.0) {
    other_ = 0;
  }
}

// Nor does it get far off in one go. (After a time without GPS nobody knows what it did.)
void Navigator::howFarOff(Now& now) {
  const GpsEstimate& est = now.est;
  RouteMatch& m = now.m;
  if (m.coasting) jumpedT_ = -1e9;
  else if (offsetWas_ >= 0.0 && m.offsetM - offsetWas_ > est.speedMps * std::clamp(est.t - drivenT_, 0.0, 3.0) + 25.0) jumpedT_ = est.t;
  const double grew = offsetWas_ >= 0.0 && !m.coasting ? m.offsetM - offsetWas_ : 0.0;
  // (No faster than it drives: that is the GPS.)
  if (grew >= 2.0 && grew <= 1.4 * est.speedMps + 2.0) ++parting_, partingM_ += grew;
  else parting_ = 0, partingM_ = 0.0;
  offsetWas_ = m.coasting ? -1.0 : m.offsetM;
  offsetSlow_ += (m.offsetM < offsetSlow_ ? 1.0 : 0.2) * (m.offsetM - offsetSlow_);
  // Far out a GPS slides there and stays there; a car on another road gets further and further away.
  farS_ = !m.coasting && est.speedMps >= 3.0 && m.offsetM >= cfg_.farM && m.offsetM - offsetSlow_ > 4.0 ? farS_ + 1 : 0;
  now.leaving = farS_ >= 8;
  // Nor can a car be further from the route than it has driven since it was on it.
  if (m.offsetM < 10.0) drivenM_ = 0.0;
  drivenM_ += est.speedMps * std::clamp(est.t - drivenT_, 0.0, 3.0);
  drivenT_ = est.t;
  if (m.leftRoute && !est.coasting && est.speedMps < 3.0 && m.offsetM < cfg_.besideM && drivenM_ < 1.5 * m.offsetM &&
      std::fabs(steeredM_) < 0.5 * m.offsetM) m = matcher_->stay();
}

// A car that has turned off is on some road. If where the GPS puts it is on none going that way, it is
// more likely the GPS (a corner cut by an error of 30 m looks just like a turn): look for a few fixes more.
void Navigator::turnedOff(Now& now) {
  const GpsEstimate& raw = now.raw;
  const GpsEstimate& est = now.est;
  RouteMatch& m = now.m;
  const bool leaving = now.leaving;
  if (otherwise_) {
    otherwise_ = false;  // settled above
  } else if (m.leftRoute && !m.goingBack && !leaving && m.offsetM < (est.accuracyM <= 10.0 && m.headingDiffDeg > 60.0 ? 45.0 : 70.0)) {
    RoutingCore::NearRoad q;
    // Hardly moving: wait until it goes somewhere.
    const bool still = est.speedMps < 2.0;
    // It plainly steered there: no need to look for the road. Unless the route itself goes that way a little
    // before or after: then it may be taking the route's own corner, with the GPS ahead or behind.
    bool corner = false;
    for (double x = -80.0; x <= 130.0 && !corner; x += 10.0)
      corner = bearingDiffDeg(est.headingDeg, line_->bearingAt(std::clamp(m.alongM + x, 0.0, line_->lengthM()))) < 25.0;
    const bool turned = !corner && std::fabs(steeredM_) >= 0.7 * m.offsetM && m.headingDiffDeg > 35.0;
    const bool fits = !still && (turned || (core_.nearestRoad(raw.pos, raw.headingDeg, 35.0, &q) && q.distanceM < std::max(10.0, est.accuracyM) &&
                      q.distanceM + 6.0 <= m.offsetM));
    // At the route's own corner one fix on some road is not enough.
    fitted_ = fits ? fitted_ + 1 : 0;
    // Straight on past the corner, on another road, and much further than a good receiver is ever out: no need to wait.
    const bool wellPast = m.headingDiffDeg > 60.0 && m.offsetM >= std::max(22.0, 4.0 * est.accuracyM) && std::hypot(biasE_, biasN_) < 6.0;
    // The other way along, and not on its line: whatever road that is, it is not the route.
    against180_ = m.headingDiffDeg > 130.0 && est.speedMps >= 3.0 && m.offsetM >= 15.0 ? against180_ + 1 : 0;
    const bool sureOfIt = (fits && (turned || !corner || fitted_ >= 2 || wellPast)) || against180_ >= 3;
    nowhere_ = sureOfIt ? 0 : nowhere_ + 1;
    if (!sureOfIt && nowhere_ < (still ? 30 : corner ? 20 : 8)) m = matcher_->stay();
  } else if (m.offsetM < 10.0) {
    nowhere_ = fitted_ = against180_ = 0;
  }
}

// Once the GPS has been put right by a good deal, a little apparent steering is no proof (bends met early or late).
void Navigator::besideTheRoute(Now& now) {
  const GpsEstimate& raw = now.raw;
  const GpsEstimate& est = now.est;
  RouteMatch& m = now.m;
  const bool leaving = now.leaving;
  const bool slid = std::hypot(biasE_, biasN_) >= 12.0;
  // The route turned and the car did not: nothing in its own direction shows that. But it is squarely on another road, a good receiver says
  // so, and each fix is further from the route by what it drove. A GPS that slides does not keep to a road while it does that.
  if (m.onRoute || (m.leftRoute && m.sameWay)) {
    RoutingCore::NearRoad q;
    if (parting_ >= 3 && partingM_ >= 15.0 && !m.coasting && joined_ && est.speedMps >= 4.0 && !std::isnan(raw.courseDeg) && raw.accuracyM <= 10.0 &&
        std::hypot(biasE_, biasN_) < 6.0 && m.offsetM >= std::max(18.0, 3.0 * raw.accuracyM) &&
        core_.nearestRoad(raw.pos, raw.headingDeg, 25.0, &q) && q.distanceM <= raw.accuracyM && q.distanceM + 14.0 <= m.offsetM && !routeUsesWayNear(q.way, m.alongM)) {
      parting_ = 0, partingM_ = 0.0;
      m.onRoute = false;
      m.leftRoute = true;
      m.sameWay = false;
      why_ = "further and further off, on another road";
      return;
    }
  }
  // Nor is it one where the receiver gives no direction of its own: what is worked out from its places turns whenever they wander.
  // To the side that it is on: to the right is more than 0.
  const double aside = m.offsetM * std::sin((bearingDeg(m.snapped, est.pos) - line_->bearingAt(m.alongM)) * kRad);
  const bool plainly = !slid && !std::isnan(raw.courseDeg) && std::fabs(steeredM_) >= 0.35 * m.offsetM && steeredM_ * aside > 0.0 &&
                       std::fabs(steeredM_) >= 2.0 * std::sqrt(steeredVar_);  // more than the wobble of the direction adds up to at this speed
  const bool steered = plainly || beside_ >= (std::isnan(raw.courseDeg) ? 20 : 45);
  if (m.leftRoute && m.sameWay && m.offsetM < cfg_.besideM) {
    RoutingCore::NearRoad q;
    const bool other = steered && core_.nearestRoad(est.pos, est.headingDeg, 30.0, &q) &&
                       q.distanceM < std::max(8.0, est.accuracyM) && q.distanceM + 8.0 <= m.offsetM && !routeUsesWayNear(q.way, m.alongM);
    if (!other && !leaving) m = matcher_->stay();
  }
  // Far to one side all at once, further than it can have driven, and still going the route's way: no car does that, a GPS does. Not for ever.
  if (m.leftRoute && m.sameWay && m.offsetM >= cfg_.besideM && est.t - jumpedT_ <= 30.0) m = matcher_->stay();
  // With the road network: a few metres off the route but right on another road
  // going the same way (a slip road running alongside) means the car is on that road.
  if (m.onRoute && !m.coasting && est.speedMps >= 5.0 && m.offsetM >= std::max(14.0, 2.0 * est.accuracyM)) {
    RoutingCore::NearRoad q;
    const bool other = core_.nearestRoad(est.pos, est.headingDeg, 30.0, &q) && q.distanceM <= 5.0 &&
                       q.distanceM + 8.0 <= m.offsetM && !routeUsesWayNear(q.way, m.alongM);
    beside_ = other ? beside_ + 1 : 0;
    otherRoad_ = other && steered ? otherRoad_ + 1 : 0;
  } else {
    otherRoad_ = 0;
    if (m.offsetM < 10.0) beside_ = 0;
  }
  // Known to have steered there, a few fixes do. After a time without GPS only its places speak, and those are off for many seconds on end.
  if (otherRoad_ >= (plainly ? 4 : 12)) {
    otherRoad_ = 0;
    m.onRoute = false;
    m.leftRoute = true;
    why_ = "on another road";
  }
}

// All the roads around weighed against each other (road_tracker.hpp).
void Navigator::whichRoad(Now& now) {
  const GpsEstimate& raw = now.raw;
  const GpsEstimate& est = now.est;
  RouteMatch& m = now.m;
  const RoadTracker::Verdict which = now.which = tracker_.update(raw, m.alongM);
  // A car leaves a road by steering off it, and that shows in its direction, which walls and trees hardly disturb.
  bool wentThere = std::fabs(steeredM_) >= 0.85 * std::min(which.apartM, 60.0);
  // Nothing to go by: the receiver gives no direction of its own (what is worked out from its places lags in a corner), or it is known to
  // have slid off already.
  const bool blunt = std::isnan(raw.courseDeg) || std::hypot(biasE_, biasN_) >= 8.0 || est.t - firstT_ < 30.0;
  if (which.left && !wentThere && raw.speedMps >= 4.0) {
    // Or goes a way that the route goes nowhere near here (its own corner may be met a little early or late).
    const double course = std::isnan(raw.courseDeg) ? raw.headingDeg : raw.courseDeg;
    wentThere = true;
    for (double x = -60.0; x <= 60.0 && wentThere; x += 10.0)
      wentThere = bearingDiffDeg(course, line_->bearingAt(std::clamp(m.alongM + x, 0.0, line_->lengthM()))) > 30.0;
  }
  // Two roads that part at a small angle, as at an exit off a motorway: the roads weighed against each other say which one it is long before
  // the car is far from the route. A GPS that slides takes the place with it but not the direction, so some steering to that side is enough
  // to believe it, also where the slide that was put right is in truth this very parting.
  bool parted = false;
  if (which.odds > (raw.speedMps >= 15.0 ? 3.0 : 6.0) && which.apartM >= 8.0 && which.apartM < 200.0 && m.onRoute && !m.coasting && joined_ &&
      !std::isnan(raw.courseDeg) && raw.speedMps >= 8.0 && raw.accuracyM <= 10.0 && est.t - firstT_ >= 30.0) {
    const double way = line_->bearingAt(m.alongM);
    const double to = std::sin((bearingDeg(m.snapped, which.place) - way) * kRad) < 0.0 ? -1.0 : 1.0;
    parted = steeredM_ * to >= std::max(0.45 * std::min(which.apartM, 60.0), 1.7 * std::sqrt(steeredVar_));
  }
  parted_ = parted ? parted_ + 1 : 0;
  // More likely on the other of the two than on ours, though not sure yet: nothing that is only true of ours is told as a fact, or a driver
  // who stays on the motorway is warned of the slip road's 30.
  forkDoubt_ = m.onRoute && !m.coasting && which.odds > 0.0 && which.apartM >= 5.0 && which.apartM < 200.0;
  const bool fork = now.fork = parted_ >= 2;
  if ((which.left && wentThere && !blunt && m.onRoute && !m.coasting && joined_) || fork) {
    parted_ = 0;
    m.onRoute = false;
    m.leftRoute = true;
    why_ = "another road fits";
  }
}

// Joined: on the route and going its way for a few fixes in a row.
void Navigator::joinedIt(Now& now) {
  const GpsEstimate& est = now.est;
  const RouteMatch& m = now.m;
  const bool goingItsWay = m.onRoute && !m.coasting && m.offsetM < 15.0 && (est.speedMps < 3.0 || m.headingDiffDeg < 45.0);
  onIt_ = goingItsWay ? onIt_ + 1 : 0;
  if (onIt_ >= 3) {
    joined_ = true;
    misses_ = 0;
  }
}

// Told to turn round: a little further on is where it is done, and no reason to plan again. Not for long.
void Navigator::newRoute(Now& now) {
  const GpsEstimate& raw = now.raw;
  GpsEstimate& est = now.est;
  NavState& s = now.s;
  RouteMatch& m = now.m;
  const RoadTracker::Verdict& which = now.which;
  const bool fork = now.fork;
  const bool turning = turnChosen_ && turnRound_ && est.t - turnAskedT_ < 20.0 && distanceM(est.pos, route_.points.front()) < 80.0;
  if (!m.onRoute && !arrived_ && !turning) {
    s.offRoute = true;
    // Plan again at once if the car had joined this route and then left it. If it
    // never joined (it is on a road the map does not route, a car park, a track),
    // wait, longer each time, instead of planning every second.
    const double wait = std::min(cfg_.rerouteMaxWaitS, cfg_.rerouteRetryS * std::pow(2.0, std::max(0, misses_ - 1)));
    // The receiver has only just started and does not know yet: wait for it.
    const bool settling = !settled_ && est.t - firstT_ < 60.0;
    // New route after new route helps nobody: the car is somewhere the map does not know, or the driver has
    // a way of their own. After three in a minute, take longer over each.
    std::erase_if(rerouteT_, [&](double x) { return x < est.t - 60.0; });
    const bool enough = rerouteT_.size() >= 3 && est.t - lastRerouteTry_ < (rerouteT_.size() >= 4 ? 20.0 : 10.0);
    const bool due = !cfg_.autoReroute || settling || enough ? false : (m.leftRoute && joined_) || (est.t - lastRerouteTry_ >= wait);
    if (due) {
      if (!joined_) ++misses_;
      joined_ = false;
      onIt_ = 0;
      lastRerouteTry_ = est.t;
      // Slowing down does not turn the car: the direction it had still holds.
      const double heading = est.speedMps >= 3.0 || est.t - headingT_ < 60.0 ? est.headingDeg : std::nan("");
      biasE_ = biasN_ = 0.0;
      est = raw;
      // The GPS may be nearer to the old road than to the one the car is on.
      if (which.left || fork) est.pos = which.place;
      // Asked once: a driver who goes on is not told again at the next corner.
      const bool mayTurn = est.t - turnAskedT_ > 180.0 && est.speedMps >= 3.0;
      turnChosen_ = false;
      if (plan(est.pos, heading, nullptr, 60'000, est.speedMps, mayTurn)) {
        rerouteT_.push_back(est.t);
        // Chosen, not forced: the car's direction was sure enough to choose by, so say it at once.
        turnRoundT_ = turnChosen_ ? est.t - 5.0 : est.t;
        if (turnRound_) turnAskedT_ = est.t;
        ++reroutes_;
        s.rerouted = true;
        s.why = m.leftRoute && *why_ ? why_ : "not on it yet";
        s.offRoute = false;
        m = matcher_->update(est);
        // The next prompt may come at once, but not on top of the last one.
        lastPromptT_ += 1.5 - cfg_.minPromptGapS;
      }
    }
  }
}

// A school street ahead that will be shut by the time the car gets there after all: another way, in good time.
void Navigator::stillTheWay(Now& now) {
  const GpsEstimate& est = now.est;
  NavState& s = now.s;
  RouteMatch& m = now.m;
  if (!route_.timed.empty() && m.onRoute && !m.coasting && !s.offRoute && !arrived_ && est.t - timedLookT_ >= 20.0) {
    timedLookT_ = est.t;
    if (shutAhead(m.alongM) && plan(est.pos, est.speedMps >= 3.0 ? est.headingDeg : std::nan(""), nullptr, 60'000, est.speedMps)) {
      ++reroutes_;
      s.rerouted = true;
      m = matcher_->update(est);
    }
  }
  // Against a route it has not joined: there was no way on, or it set off the wrong way.
  if (m.onRoute && !m.coasting && est.speedMps >= 2.0) {
    const double against = bearingDiffDeg(est.headingDeg, line_->bearingAt(m.alongM));
    against_ = (!joined_ || turnRound_) && against > 130.0 && m.offsetM < 20.0 ? against_ + 1 : 0;
    if (against_ >= 3 && !turnRound_) turnRound_ = true, turnRoundT_ = est.t - 4.0;
    if (against < 60.0) turnRound_ = false;
  }
  // (The direction lags in the turn that brought it here: be sure first.)
  s.turnRound = turnRound_ && !s.offRoute && !arrived_ && (against_ >= 2 || est.t - turnRoundT_ >= 4.0);
  s.match = m;
}

}  // namespace dm
