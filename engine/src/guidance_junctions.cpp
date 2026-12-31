// What to say and show where the route meets other roads. Each part looks for one kind of junction, in the order of Junction::look().
#include "guidance_junction.hpp"

namespace dm::guide {

// Joining a motorway (said even without a choice: the driver merges)
bool Junction::joiningMotorway() {
  if (isLink(in) && isMotorway(out)) {
    // "Keep right onto the A167(M)" a moment ago has said it.
    if (!g.steps.empty() && g.steps.back().type != Maneuver::Depart && !refOf(out).empty() && g.steps.back().ref == refOf(out) && c.d[i] - g.steps.back().atM < 800.0) return true;
    s.type = Maneuver::Join;
    fillRoad(s, out);
    const std::string ref = refOf(out);
    s.text = ref.empty() ? "Join the motorway" : "Join the " + ref;
    g.steps.push_back(s);
    return true;
  }
  return false;
}

// No other legal way: a bend needs no word, but arriving at a different road
// (a T-junction onto a dual carriageway, where only one way is legal) does.
bool Junction::noOtherWay() {
  if (choices <= 1) {
    const bool otherRoad = nameOf(in) != nameOf(out) || refOf(in) != refOf(out);
    // The same name, but at the end of the road there is a way left and a way right, and only one of them is allowed.
    bool forbidden = false;
    if (const auto no = route.barred.find(static_cast<int>(i)); no != route.barred.end() && !isRoundabout(in) && !isRoundabout(out))
      for (const RouteExit& e : no->second) {
        const double there = norm180(e.bearingDeg - inB);
        forbidden |= rank(c.wayTags(e.way)) >= 2 && there * turn < 0 && std::fabs(there) >= 45.0 && std::fabs(there) < 100.0;
      }
    // Off a main road on to a slip road, the only way that is allowed: the driver sees more ways than that.
    const bool ontoSlip = isLink(out) && !isLink(in) && rank(in) >= 3;
    if ((!otherRoad && !(forbidden && rank(in) >= 2)) || std::fabs(turn) < (ontoSlip ? 30.0 : 45.0)) return true;
  }
  return false;
}

// The other ways out, relative to the way the car is heading.
void Junction::otherWays() {
  others.clear();
  for (const RouteExit& e : c.exitsAt(i)) others.push_back({norm180(e.bearingDeg - inB), &c.wayTags(e.way)});

  takenFirst = norm180(bearingDeg(route.points[i], route.points[i + 1]) - inB);
  if (std::fabs(takenRel) < 75.0) {
    s.branches.push_back(takenRel);
    for (const auto& o : others)
      if (std::fabs(o.first) < 75.0) s.branches.push_back(o.first);
  }
}

// The tip of an island: behind a roundabout, or where a dual carriageway ends. The only other way there is the road's own other side,
// back to where the car has just come from. Nobody sees a choice in that.
bool Junction::onlyBack() const {
  const auto same = [&](const Tags& t) { return nameOf(t) == nameOf(out) && refOf(t) == refOf(out); };
  // A road that may not be driven into is a road all the same to look at.
  if (const auto no = route.barred.find(static_cast<int>(i)); no != route.barred.end())
    for (const RouteExit& e : no->second)
      if (!same(c.wayTags(e.way)) && !ignorable(c.wayTags(e.way))) return false;
  return same(in) && isOneway(in) && !isLink(out) && std::fabs(turn) < 70.0 && !others.empty() &&
         std::all_of(others.begin(), others.end(), [&](const auto& o) { return isOneway(*o.second) && same(*o.second) && std::fabs(o.first) >= 100.0; });
}

// Leaving a fast road by a slip road (the fast road carries on beside it)
bool Junction::leavingFastRoad() {
  double mainRel = 0.0;
  bool mainGoesOn = false;
  for (const auto& [rel, t] : others)
    if (isFast(*t) && std::fabs(rel) < 60.0) {
      mainRel = rel;
      mainGoesOn = true;
    }
  if (isFast(in) && isLink(out) && mainGoesOn) {
    const bool left = takenRel < mainRel;
    s.type = left ? Maneuver::ExitLeft : Maneuver::ExitRight;
    const std::string ontoText = exitDetails(c, s, i, in, junctions);
    s.lanes = c.lanesOut(at, takenRel);
    s.text = (s.junction.empty() ? std::string("Take the exit") : "At junction " + s.junction + ", take the exit") +
             (left ? "" : " on the right") + (s.towards.empty() ? ontoText : " towards " + signSaid(s.towards));
    g.steps.push_back(s);
    return true;
  }
  return false;
}

// A staggered crossroads: a sharp turn, and within a car's length or two the opposite one back into line
bool Junction::straightOver() {
  if (std::fabs(takenFirst) >= 50.0) {
    size_t k = i + 1;
    while (k + 1 < n && c.d[k] - c.d[i] < 14.0 && c.choicesAt(k) <= 1) ++k;
    if (k + 1 < n && c.d[k] - c.d[i] < 14.0 && c.d[k] + 25.0 < c.d.back()) {
      const double after = norm180(bearingDeg(route.points[k], c.along(c.d[k] + 25.0)) - inB);
      if (std::fabs(after) < 30.0) {
        const Tags& over = *c.piece[k];
        // Between the rows of a car park there is nothing to say.
        if (highway(in) == "service" && highway(over) == "service") {
          i = k;
          return true;
        }
        s.type = Maneuver::Continue;
        s.turnDeg = 0.0;
        s.leaveAtM = c.d[k];
        fillRoad(s, over);
        s.text = "Go straight over the crossroads" + (nameOf(in) == nameOf(over) && !nameOf(in).empty() ? std::string() : onto(over));
        g.steps.push_back(s);
        i = k;  // the loop's ++ moves past it
        return true;
      }
    }
  }
  return false;
}

// How our way compares with the others: the same road or another, the straightest or not, how far round it goes.
// Following the road: same road, and it is the straightest way on.
// Continuing can still require a lane choice before the next turn.
void Junction::weigh() {
  sameRoad = (!nameOf(in).empty() && nameOf(in) == nameOf(out)) ||
             (!refOf(in).empty() && refOf(in) == refOf(out));
  // The corner measured where it is done, 20 to 45 m on: it often starts some metres past the point where the roads part.
  // Up to the next junction with a real road; one within 30 m is a part of this one.
  // One within 30 m is a part of this one; a later one ends the look.
  double upTo = 45.0, open = 80.0;  // how far to the next junction with a real road
  for (size_t k = i + 1; k + 1 < n && c.d[k] < c.d[i] + open; ++k)
    if (c.choicesAt(k) > 1 && c.d[k] > c.d[i] + 30.0)
      for (const RouteExit& e : c.exitsAt(k))
        if (rank(c.wayTags(e.way)) >= 2) open = c.d[k] - c.d[i];
  upTo = std::min(upTo, open);
  round = c.d[i] + upTo < c.d.back() ? norm180(bearingDeg(c.along(c.d[i] + upTo - 20.0), c.along(c.d[i] + upTo)) - inB) : turn;
  // Not when it sets off the other way: that is a turn, and then another.
  if (std::fabs(takenFirst) >= 30.0 && takenFirst * round < 0) round = turn;
  if (std::fabs(turn) > std::fabs(round) && turn * round > 0) round = turn;
  // The road goes straight on without us: however gently ours peels off, the driver must be told.
  leaves = false;
  if (open >= 80.0 && std::fabs(round) < 25.0 && c.d[i] + 80.0 < c.d.back() && !isFast(in))
    for (const auto& o : others)
      if (std::fabs(o.first) < 12.0 && !ignorable(*o.second) && !isLink(*o.second) && rank(*o.second) >= rank(out)) {
        const double far = norm180(bearingDeg(c.along(c.d[i] + 60.0), c.along(c.d[i] + 80.0)) - inB);
        if (std::fabs(far) >= 30.0 && far * takenRel >= 0.0 && std::fabs(far) > std::fabs(round)) round = far;
      }
  if (!isFast(in))
    for (const auto& o : others)
      leaves |= !ignorable(*o.second) && !isLink(*o.second) && std::fabs(o.first) < 20.0 && rank(*o.second) >= std::min(2, rank(out)) &&
                ((std::fabs(round) >= 25.0 && std::fabs(round - o.first) >= 25.0) || (isLink(out) && !isLink(in)));
  straightest = true;
  for (const auto& o : others) straightest &= std::fabs(o.first) >= std::fabs(takenRel) - 10.0;
  // It parts left and right, two ways as big as each other and neither of them ahead: nobody can tell which without a word.
  if (!isFast(in) && std::fabs(takenRel) >= 45.0)
    for (const auto& o : others)
      if (o.first * takenRel < 0 && std::fabs(o.first) >= 45.0 && std::fabs(o.first) < 100.0 && rank(*o.second) >= rank(in) && (isLink(in) || !isLink(*o.second)))
        straightest = false;
  // A main road carrying on past a slip road or service road is also the obvious way.
  overMinor = true;
  for (const auto& o : others) overMinor &= isLink(*o.second) || highway(*o.second) == "service" || (isFast(in) && !isFast(*o.second));
}

// Turning onto another street by a long curve at a crossroads (Hollywood Way
// into Brinksway: both the A560, 75 degrees in five small bends). Each bend
// looks like following the road; to the driver it is a turn.
bool Junction::longCurve() {
  if (std::fabs(turn) < 60.0 && !isFast(in) && !isFast(out) && !nameOf(in).empty() && !nameOf(out).empty() &&
      nameOf(in) != nameOf(out)) {
    const double curve = c.curveFrom(i);
    bool crossroads = false;
    for (const auto& o : others)
      crossroads |= !isLink(*o.second) && highway(*o.second) != "service" && std::fabs(o.first) > 45.0;
    if (crossroads && std::fabs(curve) >= 55.0 && std::fabs(curve) < 150.0) {
      const bool left = curve < 0;
      fillRoad(s, out);
      s.type = left ? Maneuver::Left : Maneuver::Right;
      s.turnDeg = curve;
      s.leaveAtM = c.d[i] + 45.0;
      s.branches.clear();
      s.text = std::string("Turn ") + (left ? "left" : "right") + onto(out);
      s.lanes = c.lanesOut(at, curve);
      g.steps.push_back(s);
      return true;
    }
  }
  return false;
}

// A way out on either side of ours, all ahead: neither left nor right.
bool Junction::between(double ours) const {
  bool l = false, r = false;
  for (const auto& o : others)
    if (std::fabs(o.first) < 60.0 && std::fabs(o.first - ours) >= 5.0 && std::fabs(o.first - ours) < 45.0 && highway(*o.second) != "service") (o.first < ours ? l : r) = true;
  return l && r;
}

// Nothing but the road itself to follow. A word all the same where two fast roads part, or the road goes round a corner.
bool Junction::followingTheRoad() {
  if (!(straightest && !leaves && std::fabs(turn) < 60.0 && (sameRoad || (overMinor && !isLink(out) && std::fabs(turn) < 30.0)))) return false;
  // Two fast roads part (M6 and M6 Toll), or both arms have fork arrows: staying on takes a choice.
  const std::pair<double, const Tags*>* parting = nullptr;
  const std::string markings = c.lanesUpTo(at);
  const bool forkArrows = others.size() == 1 && markings.find("slight_left") != std::string::npos &&
                          markings.find("slight_right") != std::string::npos && markings.find("through") == std::string::npos;
  for (const auto& o : others)
    if (std::fabs(o.first) < 60.0 && std::fabs(o.first - takenRel) >= 1.0 && std::fabs(o.first - takenRel) < 45.0 &&
        (forkArrows || (isFast(in) && isFast(out) && isFast(*o.second))))
      parting = &o;
  s.lanes = c.lanesOut(at, takenRel);
  // Paint that leaves fewer lanes for us than the road has beyond the exit is about something else.
  if (isFast(in) && isFast(out) && laneCount(out) < laneCount(in) &&
      std::all_of(others.begin(), others.end(), [](const auto& o) { return isLink(*o.second); }) && std::count(s.lanes.use.begin(), s.lanes.use.end(), true) < laneCount(out)) s.lanes = LaneHint{};
  // The paint itself says it is no straight on: our lanes have only a left or right arrow.
  const bool sideArrow = !s.lanes.arrows.empty() && std::none_of(s.lanes.follow.begin(), s.lanes.follow.end(), [](const std::string& a) {
    return a == "through" || a == "none";
  });
  if (!parting && sideArrow)
    for (const auto& o : others)
      if (std::fabs(o.first) < 60.0 && highway(*o.second) != "service" && (!parting || std::fabs(o.first) < std::fabs(parting->first))) parting = &o;
  if (parting) {
    const bool left = takenRel < parting->first, middle = between(takenRel);
    s.type = middle ? Maneuver::Continue : left ? Maneuver::KeepLeft : Maneuver::KeepRight;
    fillRoad(s, out);
    s.text = std::string(middle ? "Keep to the middle" : left ? "Keep left" : "Keep right") + (sameRoad ? toStay(out) : onto(out));
    g.steps.push_back(s);
    return true;
  }
  // The road itself goes round a corner at a junction, and another road leaves there: on the ground that is a turn.
  // Or the other road leaves as straight as ours: which is it?
  bool either = false;
  for (const auto& o : others)
    either |= !isFast(in) && std::fabs(takenRel) >= 20.0 && std::fabs(o.first) < std::fabs(takenRel) + 15.0 && o.first * takenRel < 0 &&
              !isLink(*o.second) && rank(*o.second) >= std::min(2, rank(out)) && rank(*o.second) >= rank(out) - 1;
  if ((std::fabs(round) >= 45.0 || either) && sameRoad) {
    const bool lit = nodeTags && nodeTags->get("highway") == "traffic_signals";
    bool rival = false;
    for (const auto& o : others)
      rival |= highway(*o.second) != "service" && !isLink(*o.second) &&
               (lit || std::fabs(o.first) < 60.0 || (rank(*o.second) >= std::min(2, rank(out)) && (either || std::fabs(round) >= 50.0 || rank(*o.second) >= rank(out) - 1)));
    if (rival) {
      fillRoad(s, out);
      const bool left = round < 0, bear = std::fabs(round) < 45.0;
      s.type = left ? (bear ? Maneuver::SlightLeft : Maneuver::Left) : (bear ? Maneuver::SlightRight : Maneuver::Right);
      s.turnDeg = round;
      if (std::fabs(round - turn) > 15.0) s.leaveAtM = c.d[i] + 20.0;
      s.text = std::string(bear ? "Bear " : "Turn ") + (left ? "left" : "right") + toStay(out);
      s.lanes = c.lanesOut(at, round);
      g.steps.push_back(s);
      return true;
    }
  }
  // Nothing to do. If some lanes leave the road here, the screen shows which stay on it.
  if (isFast(in) && isFast(out) && !others.empty() &&
      std::all_of(others.begin(), others.end(), [&](const auto& o) { return isLink(*o.second) && (o.first < takenRel) == (others.front().first < takenRel); }))
    stay(s.lanes, others.front().first < takenRel);
  else
    pass(s.lanes);
  return true;
}

// Forks: another way out close to ours, both roughly ahead
// Compared with the main road carrying on, if there is one; else with the nearest way.
bool Junction::fork() {
  const std::pair<double, const Tags*>* rival = nullptr;
  auto main = [&](const Tags& t) {
    return isFast(t) || (!refOf(in).empty() && refOf(t) == refOf(in)) || (!nameOf(in).empty() && nameOf(t) == nameOf(in));
  };
  for (const auto& o : others) {
    if (std::fabs(o.first - takenRel) >= 45.0 || std::fabs(o.first) >= 60.0 || std::fabs(takenRel) >= 60.0) continue;
    const bool better = !rival || (main(*o.second) && !main(*rival->second)) ||
                        (main(*o.second) == main(*rival->second) &&
                         std::fabs(o.first - takenRel) < std::fabs(rival->first - takenRel));
    if (better) rival = &o;
  }
  if (rival) {
    const bool left = takenRel < rival->first;
    s.type = left ? Maneuver::KeepLeft : Maneuver::KeepRight;
    std::string where;
    if (isFast(in) && isLink(out)) {
      where = exitDetails(c, s, i, in, junctions);
    } else {
      fillRoad(s, out);
      s.towards = towardsOf(out);
      where = sameRoad ? toStay(out) : onto(out);
      // A slip road without a name or a sign: where it comes out.
      if (where.empty() && s.towards.empty() && isLink(out))
        for (size_t k = i + 1; k + 1 < n && c.d[k] - c.d[i] < 1500.0; ++k) {
          if (s.towards = towardsOf(*c.piece[k]); !s.towards.empty()) break;
          if (isLink(*c.piece[k])) continue;
          if (!isRoundabout(*c.piece[k]) && !ontoName(*c.piece[k]).empty()) where = " towards " + ontoName(*c.piece[k]);
          break;
        }
    }
    s.lanes = c.lanesOut(at, takenRel);
    s.text = (s.junction.empty() ? std::string("Keep ") : "At junction " + s.junction + ", keep ") + (left ? "left" : "right") +
             (!s.towards.empty() && (isFast(in) || isLink(out)) ? " towards " + signSaid(s.towards) : where);
    g.steps.push_back(s);
    return true;
  }
  return false;
}

// Ordinary junctions
void Junction::ordinary() {
  double seen = turn;
  if (std::fabs(turn) < 45.0 && std::fabs(round) > std::fabs(turn)) {
    bool rival = leaves;
    for (const auto& o : others) rival |= std::fabs(round) >= 45.0 && !ignorable(*o.second) && !isLink(*o.second) && rank(*o.second) >= std::min(2, rank(out));
    if (rival) seen = round, s.turnDeg = round, s.leaveAtM = c.d[i] + 20.0;
  }
  const double a = std::fabs(seen);
  const bool left = seen < 0;
  s.lanes = c.lanesOut(at, seen);
  if (a < 25.0) {
    // Straight on: only worth saying if the road changes and another way also looks straight.
    bool ambiguous = false;
    for (const auto& o : others) ambiguous |= std::fabs(o.first) < 50.0 && highway(*o.second) != "service";
    const bool changes = nameOf(in) != nameOf(out) || refOf(in) != refOf(out);
    if (!ambiguous || !changes) {
      pass(s.lanes);
      return;
    }
    s.type = Maneuver::Continue;
    fillRoad(s, out);
    s.text = "Continue" + onto(out);
    if (s.text == "Continue") s.text = "Continue straight on";
    g.steps.push_back(s);
    return;
  }
  // The road taken, by the name the driver meets: a few metres of nameless link lead to it.
  const Tags* named = &out;
  if (ontoName(out).empty())
    for (size_t k = i + 1; k + 1 < n && c.d[k] - c.d[i] < 90.0; ++k) {
      // (A bend with no other way out is the rest of this turn: the road after it is still the one it leads to.)
      if (isRoundabout(*c.piece[k]) || highway(*c.piece[k]).empty() || (c.choicesAt(k) > 1 && std::fabs(norm180(c.outBearing(k) - c.inBearing(k, 10.0))) > 45.0)) break;
      if (!ontoName(*c.piece[k]).empty()) {
        named = c.piece[k];
        break;
      }
    }
  fillRoad(s, *named);
  const std::string where = sameRoad ? toStay(*named) : onto(*named);
  // Leaving a road that carries straight on is a turn, however gentle; "bear" is for a road that divides.
  bool goesOn = false;
  for (const auto& o : others) goesOn |= std::fabs(o.first) < 20.0 && std::fabs(o.first) < a - 15.0 && rank(*o.second) >= rank(out);
  if (a < 50.0 && !(a >= 30.0 && goesOn)) {
    s.type = left ? Maneuver::SlightLeft : Maneuver::SlightRight;
    s.text = std::string("Bear ") + (left ? "left" : "right") + where;
  } else if (a < 130.0) {
    s.type = left ? Maneuver::Left : Maneuver::Right;
    s.text = std::string("Turn ") + (left ? "left" : "right") + where;
  } else if (a < 165.0) {
    s.type = left ? Maneuver::SharpLeft : Maneuver::SharpRight;
    s.text = std::string("Take the sharp ") + (left ? "left" : "right") + where;
  } else {
    s.type = Maneuver::UTurn;
    s.text = "Make a U-turn";
  }
  g.steps.push_back(s);
}

// Lanes that leave the road here, for the screen.
void Junction::pass(const LaneHint& lanes) {
  if (lanes.arrows.empty()) return;
  // On a two-way road the usual extra lane is a pocket for turning right: whoever keeps left is fine.
  if (!isOneway(in) && lanes.use.front()) return;
  // The same arrows are still painted beyond: they are about a junction further on.
  const std::string ahead = c.lanesOn(i);
  if (!ahead.empty() && ahead == c.lanesUpTo(i)) return;
  // Keeping out of a bus lane is nothing new to know.
  size_t first = lanes.use.size(), leaving = 0;
  for (size_t k = 0; k < lanes.use.size(); ++k)
    if (lanes.arrows[k] != "bus") first = std::min(first, k), leaving += !lanes.use[k];
  if (leaving == 0) return;
  for (const std::string& a : lanes.follow)
    if (!a.empty() && a != "through" && a != "none") return;  // not what a driver would call straight on
  if (addedToLeave(c, i, lanes)) return;
  LanePass p;
  p.atM = c.d[i];
  p.point = static_cast<int>(i);
  p.lanes = lanes;
  p.road = ontoName(out);
  // The left lane, where people drive, goes elsewhere. Not when it is a lane added for the exit: nobody is in it.
  const int before = lanesBefore(c, c.paintedUpTo(i).until);
  p.say = !lanes.use[first] && !(before > 0 && static_cast<int>(lanes.use.size()) > before) && !(isMotorway(in) && before == 0);
  if (!g.passes.empty() && p.atM - g.passes.back().atM < 40.0 && g.passes.back().lanes.arrows == lanes.arrows) g.passes.pop_back();
  g.passes.push_back(p);
}

// Staying on a motorway or dual carriageway past an exit. Lanes that leave are shown, and said when people are in them.
void Junction::stay(LaneHint lanes, bool exitLeft) {
  const int now = lanesOn(in), after = lanesOn(out);
  // Arrows for fewer lanes than the road has: one lane was missed, so the number of lanes is the better guide.
  if (!lanes.arrows.empty() && isOneway(in) && now > static_cast<int>(lanes.arrows.size())) lanes = LaneHint{};
  const bool drops = now > 0 && after > 0 && after < now;
  const auto used = std::count(lanes.use.begin(), lanes.use.end(), true);
  // Fewer lanes for us than there are beyond: the paint is about something else.
  if (drops && !lanes.arrows.empty() && used < after) lanes = LaneHint{};
  if (drops && lanes.arrows.empty()) {
    // The paint says that the lane by the exit goes on too.
    const std::string paint = c.lanesUpTo(i);
    const std::string outer = paint.empty() ? "" : exitLeft ? paint.substr(0, paint.find('|')) : paint.substr(paint.rfind('|') + 1);
    if (std::count(paint.begin(), paint.end(), '|') + 1 == now && outer.find("through") != std::string::npos) return;
    // No paint on the map, but the number of lanes is: four before the exit and three after it.
    const std::vector<bool> bus = c.busLanes(i - 1, now);
    for (int k = 0; k < now; ++k) {
      if (bus[static_cast<size_t>(k)]) {
        lanes.arrows.push_back("bus");
        lanes.use.push_back(false);
        lanes.follow.push_back("");
        continue;
      }
      const bool ours = exitLeft ? k >= now - after : k < after;
      lanes.arrows.push_back(ours ? "through" : exitLeft ? "slight_left" : "slight_right");
      lanes.use.push_back(ours);
      lanes.follow.push_back(ours ? "through" : "");
    }
  }
  const size_t before = g.passes.size();
  const double lastM = before ? g.passes.back().atM : -1.0;
  pass(lanes);
  if (g.passes.empty() || (g.passes.size() == before && g.passes.back().atM == lastM) || g.passes.back().point != static_cast<int>(i)) return;
  g.passes.back().side = exitLeft ? -1 : 1;
  if (!drops) return;
  LanePass& p = g.passes.back();
  const FastLanes had = fastLanesBefore(c, i);
  p.say = had.usual > after;
  // A lane that opened for the exit: nobody is in it, every lane the driver can be in goes on, and there is nothing to show.
  if (!p.say) g.passes.pop_back();
}

Junction::Junction(Ctx& ctx, Guidance& guidance, const TagSource& tags, const JunctionSource* source, size_t point)
    : c(ctx), g(guidance), route(ctx.r), junctions(source), n(ctx.r.points.size()), i(point), at(point), in(*ctx.piece[point - 1]), out(*ctx.piece[point]),
      choices(ctx.choicesAt(point)), inB(ctx.inBearing(point)), takenRel(norm180(ctx.outBearing(point) - inB)), turn(ctx.turnAt(point)),
      nodeTags(tags.node(ctx.r.nodeIds[point])) {
  s.point = static_cast<int>(i);
  s.atM = c.d[i];
  s.turnDeg = turn;
}

size_t Junction::look() {
  if (roundabout() || offTheRoundabout() || isRoundabout(in) || miniRoundabout() || joiningMotorway() || noOtherWay()) return i;
  otherWays();
  if (onlyBack() || leavingFastRoad() || straightOver()) return i;
  weigh();
  if (longCurve() || followingTheRoad() || fork()) return i;
  ordinary();
  return i;
}

}  // namespace dm::guide
