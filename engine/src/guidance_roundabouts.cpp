// Roundabouts: which exit, which lanes, and the lanes painted on the ring.
#include "guidance_junction.hpp"

namespace dm::guide {

bool Junction::roundabout() {
  if (isRoundabout(in) || !isRoundabout(out)) return false;
  size_t leave = i + 1;
  while (leave < n - 1 && isRoundabout(*c.piece[leave])) ++leave;
  const bool leaves = leave < n - 1;
  int passed = 0;
  // Where each point of the ring sits, as a clock bearing with the entry at the
  // bottom: going round clockwise the car's heading turns as far as its place
  // on the ring does, so the sum of the turns gives the place without a centre.
  std::vector<double> ringAt(leave + 1 - i, 180.0);
  {
    // turnAt[k]: the turn at ring point i + k between the pieces either side;
    // each piece's arc is the mean of the turns at its ends (the first and
    // last borrow their neighbour's, as the entry and exit turns are not the ring's).
    const size_t m = leave - i;  // ring pieces
    std::vector<double> turnAt(m + 1, 0.0);
    for (size_t k = 1; k < m; ++k)
      turnAt[k] = norm180(bearingDeg(route.points[i + k], route.points[i + k + 1]) -
                          bearingDeg(route.points[i + k - 1], route.points[i + k]));
    if (m >= 2) {
      turnAt[0] = turnAt[1];
      turnAt[m] = turnAt[m - 1];
    }
    double sum = 0.0;
    for (size_t k = 0; k < m; ++k) {
      sum += std::max(0.0, 0.5 * (turnAt[k] + turnAt[k + 1]));
      ringAt[k + 1] = std::fmod(180.0 + sum, 360.0);
    }
  }
  auto consider = [&](const RouteExit& e, size_t p, double nudge) {
    const Tags& t = c.wayTags(e.way);
    if (isRoundabout(t)) return;
    if (const auto& kind = t.get("service"); kind == "driveway" || kind == "parking_aisle" || kind == "emergency_access") return;
    // Every arm a driver counts is an exit, from its geometry: the road's
    // class only decides whether it has a name. The way into a retail park
    // or services is one too; private drives, tracks and paths are not.
    if (!ignorable(t) || (highway(t) == "service" && !e.accessOnly)) {
      ++passed;
      s.roundaboutExitsAtM.push_back(c.d[p]);
      s.ringArmsDeg.push_back(std::fmod(ringAt[p - i] + nudge + 360.0, 360.0));
    }
  };
  for (size_t p = i + 1; p < leave; ++p) {
    for (const RouteExit& e : c.exitsAt(p)) consider(e, p, 0.0);
    if (const auto barred = route.barred.find(static_cast<int>(p)); barred != route.barred.end())
      for (const RouteExit& e : barred->second) consider(e, p, 0.0);
    if (const auto seen = route.seen.find(static_cast<int>(p)); seen != route.seen.end())
      for (const RouteExit& e : seen->second)  // on the outside: a road to the right cuts through the island
        if (norm180(e.bearingDeg - c.inBearing(p)) < norm180(c.outBearing(p) - c.inBearing(p))) consider(e, p, 0.0);
  }
  const Tags& exitWay = leaves ? *c.piece[leave] : out;
  double overall = 0.0;
  if (leaves) {
    // Exits leaving at the same point but before ours (further left, clockwise order).
    const double atB = c.inBearing(leave);
    const double ours = norm180(c.outBearing(leave) - atB);
    for (const RouteExit& e : c.exitsAt(leave))
      if (norm180(e.bearingDeg - atB) < ours) consider(e, leave, -12.0);
    overall = norm180(c.outBearing(leave) - inB);
    s.leaveAtM = c.d[leave];
    s.ringExitDeg = leave - i >= 2 ? ringAt[leave - i] : std::fmod(overall + 360.0, 360.0);
    s.ringArmsDeg.push_back(s.ringExitDeg);
  }
  int exitNo = leaves ? passed + 1 : 0;
  // Nobody counts past 6, and a 1st exit most of the way round means that arms are missing from the map.
  // (Well to the right it can be true: the arms before it only lead onto the roundabout.)
  if (exitNo > 6 || (exitNo == 1 && overall > 130.0)) exitNo = 0;
  // An exit well past straight on can point back to the left of the way in (Sharston, the 4th of 4: 149 degrees). To the driver it is
  // nearly all the way round, to the right: how far round it is, the ring says.
  if (leaves && exitNo != 1 && overall < -45.0 && s.ringExitDeg >= 0.0 && std::fmod(s.ringExitDeg + 180.0, 360.0) > 225.0) overall = std::min(179.0, overall + 360.0);
  // Where a road cuts through the island one driver counts it and another does not (Milton Interchange: Google says 5th, the exits on the
  // left are 4): which side and which road are never in doubt. With no road or sign to name, the number is still better than neither.
  const auto cut = [&](size_t p) { return route.crossed.count(static_cast<int>(p)) != 0; };
  bool cutThrough = false;
  for (size_t p = i + 1; p < leave && !cutThrough; ++p) cutThrough = cut(p);
  if (cutThrough && exitNo > 1 && leaves && !(ontoName(exitWay).empty() && towardsOf(exitWay).empty())) exitNo = 0;
  s.type = Maneuver::Roundabout;
  s.roundaboutExit = exitNo;
  s.turnDeg = overall;
  fillRoad(s, exitWay);
  if (leaves) {
    s.towards = towardsOf(exitWay);
    // An unnamed connector may lead directly to a signed motorway. Stop
    // at the first choice so a later branch cannot label this exit.
    size_t q = leave;
    while (q + 1 < n - 1 && isLink(*c.piece[q]) && c.choicesAt(q + 1) <= 1 &&
           c.d[q + 1] - c.d[leave] < 1500.0) {
      ++q;
      if (s.towards.empty()) s.towards = towardsOf(*c.piece[q]);
      if (s.road.empty() && !isRoundabout(*c.piece[q])) fillRoad(s, *c.piece[q]);
    }
    // Where the way out is split by an island, its first yards often have no name on the map: the road's own name follows.
    for (size_t k = leave + 1; s.road.empty() && s.towards.empty() && k + 1 < n && c.d[k] - c.d[leave] < 90.0; ++k) {
      if (isRoundabout(*c.piece[k]) || highway(*c.piece[k]).empty() || std::fabs(norm180(c.outBearing(k) - c.inBearing(k, 10.0))) > 45.0) break;
      if (!ontoName(*c.piece[k]).empty()) fillRoad(s, *c.piece[k]);
    }
  }
  // Roundabout lane arrows show the exit's general direction: within 45 degrees is "ahead".
  // A 1st exit is the left lanes, all the way round the right lanes.
  const int laneDir = exitNo == 1 && overall < 45.0 ? -1
                      : std::fabs(overall) >= 150.0 ? 1
                      : overall < -45.0 ? -1
                      : overall > 45.0 ? 1 : 0;
  s.lanes = lanesFor(c.lanesUpTo(at), laneDir);
  if (laneDir == -1 && overall > -45.0 && s.lanes.arrows.empty()) s.lanes = lanesFor(c.lanesUpTo(at), 0);
  // Signs often mark no lane "right": then "ahead" is every exit past the
  // left lane's. Not for an exit well round, where only the inner one may do.
  if (laneDir == 1 && exitNo != 1 && s.lanes.arrows.empty()) {
    const std::string marked = c.lanesUpTo(at);
    if (marked.find("right") == std::string::npos) s.lanes = lanesFor(marked, 0);
    // Of those the one on the right, for an exit well round.
    if (overall > 110.0)
      for (size_t k = 0, left = static_cast<size_t>(std::count(s.lanes.use.begin(), s.lanes.use.end(), true)); k < s.lanes.use.size() && left > 1; ++k)
        if (s.lanes.use[k]) s.lanes.use[k] = false, s.lanes.follow[k].clear(), --left;
  }
  if (!leaves) {
    s.text = "Enter the roundabout";
  } else if (exitNo > 0) {
    s.text = "At the roundabout, take the " + ordinal(exitNo) + " exit" + onto(exitWay);
  } else if (std::fabs(overall) <= 35.0) {
    s.text = "At the roundabout, go straight on" + onto(exitWay);
  } else if (std::fabs(overall) >= (cutThrough ? 170.0 : 150.0)) {
    s.text = "At the roundabout, go all the way round" + onto(exitWay);
  } else {
    s.text = std::string("At the roundabout, take the exit on the ") + (overall < 0 ? "left" : "right") + onto(exitWay);
  }
  if (leaves && ontoName(exitWay).empty()) {
    if (!s.towards.empty()) s.text += " towards " + signSaid(s.towards);
    else if (!s.road.empty()) s.text += " onto " + (s.road == s.ref ? "the " + s.ref : s.road);
  }
  g.steps.push_back(s);
  // The lanes painted on the roundabout itself: at each way out, which stay on it and which leave. Only where the map has them for
  // that very stretch; the way round is not worked out from the lanes at the entry, because a lane may be added or lost on it.
  for (size_t p = i + 1; p <= leave && p < n - 1; ++p) {
    if (p == leave ? !leaves : c.choicesAt(p) <= 1) continue;
    const auto painted = c.paintedUpTo(p);
    if (painted.lanes.empty() || painted.until <= i || !isRoundabout(*c.piece[painted.until - 1])) continue;
    if (const std::string beyond = c.lanesOn(p); p != leave && beyond == painted.lanes) continue;  // about a later way out
    LanePass r;
    r.lanes = c.lanesOut(p, norm180(c.outBearing(p) - c.inBearing(p)));
    const auto& use = r.lanes.use;
    if (use.empty()) continue;
    // Round a roundabout here the way out is always on the left: the lanes that leave are the left ones and those that stay the
    // right ones, with no exception. Arrows that come out otherwise are about something else: then nothing is shown.
    const bool leaving = p == leave;
    const auto split = std::find(use.begin(), use.end(), !leaving);
    if (split == use.begin() || split == use.end() || std::find(split, use.end(), leaving) != use.end()) continue;
    r.atM = c.d[p];
    r.point = static_cast<int>(p);
    r.ring = p == leave ? 2 : 1;
    r.fromM = std::max(c.d[i] + 1.0, c.d[p] - 150.0);
    g.passes.push_back(r);
  }
  if (leaves) i = leave;  // the loop's ++ moves past the leaving point
  return true;
}

// The route started on the roundabout.
bool Junction::offTheRoundabout() {
  if (isRoundabout(in) && !isRoundabout(out)) {
    // The route started on the roundabout.
    s.type = Maneuver::Roundabout;
    fillRoad(s, out);
    s.leaveAtM = c.d[i];
    s.text = "Leave the roundabout" + onto(out);
    g.steps.push_back(s);
    return true;
  }
  return false;
}

bool Junction::miniRoundabout() {
  if (nodeTags && nodeTags->get("highway") == "mini_roundabout" && choices > 1) {
    s.type = Maneuver::MiniRoundabout;
    fillRoad(s, out);
    s.text = std::fabs(turn) <= 35.0 ? "At the mini-roundabout, go straight on" + onto(out)
             : std::fabs(turn) >= 150.0 ? "At the mini-roundabout, turn back"
             : std::string("At the mini-roundabout, turn ") + (turn < 0 ? "left" : "right") + onto(out);
    s.lanes = c.lanesOut(at, turn);
    g.steps.push_back(s);
    return true;
  }
  return false;
}

}  // namespace dm::guide
