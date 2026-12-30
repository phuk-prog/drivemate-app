// The second half of the guidance: steps that are one turn to a driver are joined, then lanes, lights, bends and the road's own shape.
#include "guidance_ctx.hpp"

namespace dm::guide {
namespace {

void addDeck(const Ctx& c, Guidance& g, size_t point, const LaneHint& lanes) {
  constexpr double kMost = 140.0, kLeast = 30.0;
  const size_t n = lanes.arrows.size();
  if (point == 0 || n < 2 || lanes.use.size() != n) return;
  if (std::count(lanes.use.begin(), lanes.use.end(), true) == 0) return;
  const auto painted = c.paintedUpTo(point);
  if (painted.lanes.empty() || static_cast<size_t>(std::count(painted.lanes.begin(), painted.lanes.end(), '|')) + 1 != n) return;
  const double end = c.d[painted.until];
  if (c.d[point] - end > 25.0) return;  // painted for something before the junction
  size_t from = painted.until;
  if (from == 0) return;
  // On a two-way road the arrows are those for this direction, on the last stretch of it alone. With fewer lanes in all than they
  // are and one to come back on, something is wrong.
  const bool twoWay = !isOneway(*c.piece[from - 1]);
  while (from > 0 && end - c.d[from] < kMost) {
    const Tags& t = *c.piece[from - 1];
    if (isOneway(t) == twoWay || isRoundabout(t)) break;
    if (twoWay) {
      const int all = laneCount(t);
      if (c.r.ways[from - 1] != c.r.ways[painted.until - 1] || (all > 0 && all < static_cast<int>(n) + 1)) break;
    } else if (c.lanesOn(from - 1) != painted.lanes || t.get("lanes") != std::to_string(n)) {
      break;
    }
    --from;
  }
  const double start = std::max(c.d[from], end - kMost);
  if (end - start < kLeast) return;
  if (!g.decks.empty() && std::fabs(g.decks.back().toM - end) < 1.0) return;
  g.decks.push_back({start, end, lanes, twoWay});
}

}  // namespace

void finish(const Ctx& c, Guidance& g, LatLon destination) {
  const Route& route = c.r;
  const size_t n = route.points.size();
  // Two turns the same way a few metres apart are one turn to a driver
  // (crossing a dual carriageway's central gap): say it once, onto the final road.
  auto side = [](Maneuver m) {
    switch (m) {
      case Maneuver::Left: case Maneuver::SharpLeft: case Maneuver::SlightLeft: return -1;
      case Maneuver::Right: case Maneuver::SharpRight: case Maneuver::SlightRight: return 1;
      default: return 0;
    }
  };
  // Where the first of them is only the way across to the second (a stop line, then the real corner a car's length or two
  // on), the first is no turn at all: its bend was measured round the second. Then the road names may differ.
  auto leadsIn = [&](const Step& a, const Step& b) {
    const size_t i = static_cast<size_t>(a.point);
    if (b.atM - a.atM > 25.0 || i == 0 || i + 1 >= n) return false;
    const double first = norm180(bearingDeg(route.points[i], route.points[i + 1]) - c.inBearing(i));
    return std::fabs(first) < 30.0 || first * side(a.type) < 0;
  };
  for (size_t k = 1; k + 1 < g.steps.size();) {
    Step& a = g.steps[k];
    const Step& b = g.steps[k + 1];
    // A short sequence of identical through decisions can describe the two
    // nodes of a single split. Preserve any change of lane or road.
    if (a.type == Maneuver::Continue && b.type == a.type && a.text == b.text &&
        a.ref == b.ref && a.lanes.arrows == b.lanes.arrows && a.lanes.use == b.lanes.use &&
        b.atM - a.atM < 30.0) {
      g.steps.erase(g.steps.begin() + static_cast<long>(k) + 1);
      continue;
    }
    // Keeping left into the short slip of a left turn is part of that turn, not
    // something to do first: say the turn, from where the slip starts.
    const int keep = a.type == Maneuver::KeepLeft ? -1 : a.type == Maneuver::KeepRight ? 1 : 0;
    if (keep != 0 && keep == side(b.type) && b.atM - a.atM < 60.0 && a.junction.empty() &&
        !isFast(*c.piece[static_cast<size_t>(a.point) - 1])) {
      Step merged = b;
      merged.point = a.point;
      merged.atM = a.atM;
      merged.leaveAtM = b.atM;
      if (!a.lanes.arrows.empty()) merged.lanes = a.lanes;  // those the driver meets first
      g.steps[k] = merged;
      g.steps.erase(g.steps.begin() + static_cast<long>(k) + 1);
      if (k > 1) --k;  // now it may be the rest of the turn before it
      continue;
    }
    // The same side twice within a few car lengths: said once, for where it leads.
    if (keep != 0 && b.type == a.type && b.atM - a.atM < 30.0 && a.junction.empty() && b.junction.empty()) {
      Step merged = b;
      merged.point = a.point;
      merged.atM = a.atM;
      merged.leaveAtM = std::max(b.atM, b.leaveAtM);
      if (!a.lanes.arrows.empty()) merged.lanes = a.lanes;
      g.steps[k] = merged;
      g.steps.erase(g.steps.begin() + static_cast<long>(k) + 1);
      continue;
    }
    // Keeping to the side just turned to, on the road just turned on to: that is the rest of the turn.
    const int then = b.type == Maneuver::KeepLeft ? -1 : b.type == Maneuver::KeepRight ? 1 : 0;
    if (then != 0 && then == side(a.type) && b.atM - std::max(a.atM, a.leaveAtM) < 30.0 && b.junction.empty() && b.ref == a.ref && b.road == a.road) {
      if (a.lanes.arrows.empty()) a.lanes = b.lanes;
      a.leaveAtM = std::max(b.atM, b.leaveAtM);
      g.steps.erase(g.steps.begin() + static_cast<long>(k) + 1);
      continue;
    }
    // A nameless link to the road that both of them name is one turn, also when it is a little longer.
    const bool link = !a.road.empty() && a.road == b.road && a.point > 0 && ontoName(*c.piece[static_cast<size_t>(a.point)]).empty();
    if (side(a.type) != 0 && side(a.type) == side(b.type) && b.atM - a.atM < (link ? 75.0 : 40.0) &&
        (a.road == b.road || a.road.empty() || b.road.empty() || leadsIn(a, b) ||
         a.road == displayRoad(*c.piece[static_cast<size_t>(a.point) - 1]))) {  // the slip still has the old road's name
      a.road = b.road.empty() ? a.road : b.road;
      a.ref = b.road.empty() ? a.ref : b.ref;
      a.refStyle = b.road.empty() ? a.refStyle : b.refStyle;
      // From the way in to the first to the way out of the last: the two turns share the metres between them.
      double both = norm180(c.outBearing(static_cast<size_t>(b.point)) - c.inBearing(static_cast<size_t>(a.point)));
      if (both * side(a.type) < 0) both += 360.0 * side(a.type);
      a.leaveAtM = std::max(b.atM, b.leaveAtM);
      a.turnDeg = both;
      const bool left = side(a.type) < 0;
      const double t = std::fabs(a.turnDeg);
      a.type = t < 50 ? (left ? Maneuver::SlightLeft : Maneuver::SlightRight)
               : t < 130 ? (left ? Maneuver::Left : Maneuver::Right)
               : t < 165 ? (left ? Maneuver::SharpLeft : Maneuver::SharpRight)
               : Maneuver::UTurn;
      std::string onto;
      for (const char* word : {" onto ", " to stay on "})
        if (const size_t p = b.text.find(word); p != std::string::npos) onto = b.text.substr(p + std::string(word).size());
      if (!onto.empty()) {
        const Tags& from = *c.piece[static_cast<size_t>(a.point) - 1];
        const std::string was = ontoName(from);
        onto = onto == was || onto == signedName(from) ? " to stay on " + was : " onto " + onto;
      }
      // The arrows are for the whole turn, not for its first bend.
      if (a.lanes.arrows.empty()) a.lanes = c.lanesUpTo(static_cast<size_t>(a.point)).empty() ? b.lanes : c.lanesOut(static_cast<size_t>(a.point), both);
      a.text = a.type == Maneuver::UTurn ? "Make a U-turn" + onto
               : t < 50 ? std::string("Bear ") + (left ? "left" : "right") + onto
               : t < 130 ? std::string("Turn ") + (left ? "left" : "right") + onto
               : std::string("Take the sharp ") + (left ? "left" : "right") + onto;
      g.steps.erase(g.steps.begin() + static_cast<long>(k) + 1);
      continue;
    }
    ++k;
  }

  // A turn is over before the next one: else its card stays up past it.
  for (size_t k = 1; k + 1 < g.steps.size(); ++k)
    if (g.steps[k].type != Maneuver::Roundabout && g.steps[k].leaveAtM > g.steps[k + 1].atM - 10.0) g.steps[k].leaveAtM = std::max(g.steps[k].atM, g.steps[k + 1].atM - 10.0);

  for (Step& s : g.steps) signTowards(c, s);
  for (Step& s : g.steps)
    if (s.type != Maneuver::Depart && s.type != Maneuver::Continue && s.lanes.arrows.empty() && s.point > 0 && c.lanesUpTo(static_cast<size_t>(s.point)).empty()) {
      s.lanes = lanesBySigns(c, s);
      if (s.lanes.arrows.empty()) s.lanes = lanesByLinks(c, s);
    }

  // An exit off a fast road that takes lanes with it, by their number: four before it, three on the road beyond.
  for (Step& s : g.steps) {
    if ((s.type != Maneuver::ExitLeft && s.type != Maneuver::ExitRight) || s.point < 1 || !s.lanes.arrows.empty()) continue;
    const size_t i = static_cast<size_t>(s.point);
    const int now = lanesOn(*c.piece[i - 1]);
    int after = 0;
    for (const RouteExit& e : c.exitsAt(i))
      if (isFast(c.wayTags(e.way))) after = lanesOn(c.wayTags(e.way));
    if (after < 1 || after >= now || !c.lanesUpTo(i).empty()) continue;
    const bool left = s.type == Maneuver::ExitLeft;
    // Four lanes, then three and two: one lane may do both, or the slip road may widen. The numbers do not say which, the signs
    // over the lanes do. Without signs show nothing, but for three lanes, then two and two: there the slip road widens (so it is
    // painted at 58 of the 64 such places in the UK that have arrows on the map; at four, three and two it is 15 of 26).
    const int signs = c.roadside ? c.roadside->signsPart(c.r.ways[i - 1], now, left ? now - after : after) : 0;
    if (signs < 0) continue;
    if (lanesOn(*c.piece[i]) > now - after && signs == 0 && !(left && now == 3 && after == 2 && lanesOn(*c.piece[i]) == 2)) continue;
    const std::vector<bool> bus = c.busLanes(i - 1, now);
    if (std::find(bus.begin(), bus.end(), true) != bus.end()) continue;  // which lanes leave cannot be told by counting
    for (int k = 0; k < now; ++k) {
      const bool ours = left ? k < now - after : k >= after;
      s.lanes.arrows.push_back(!ours ? "through" : left ? "slight_left" : "slight_right");
      s.lanes.use.push_back(ours);
      s.lanes.follow.push_back(ours ? s.lanes.arrows.back() : "");
    }
  }

  for (Step& s : g.steps)
    if (s.lanes.arrows.empty()) s.lanes = usualLane(c, s);

  // Told to stay on the road, or to go on ahead, past a lane that was added for others to leave by: the lanes say nothing to anybody.
  for (Step& s : g.steps) {
    if ((s.type != Maneuver::Continue && s.type != Maneuver::KeepLeft && s.type != Maneuver::KeepRight) || s.point < 1 || s.lanes.use.empty()) continue;
    const Tags &in = *c.piece[static_cast<size_t>(s.point) - 1], &out = *c.piece[static_cast<size_t>(s.point)];
    const bool same = (!refOf(in).empty() && refOf(in) == refOf(out)) || (!nameOf(in).empty() && nameOf(in) == nameOf(out));
    if (same && !isLink(out) && addedToLeave(c, static_cast<size_t>(s.point), s.lanes)) s.lanes = {}, s.stages.clear();
  }

  // Two or more lanes would do, and another turn follows soon: the ones on that side save a lane change.
  auto towards = [](const Step& s) {
    switch (s.type) {
      case Maneuver::Left: case Maneuver::SharpLeft: case Maneuver::SlightLeft: case Maneuver::KeepLeft: case Maneuver::ExitLeft: return -1;
      case Maneuver::Right: case Maneuver::SharpRight: case Maneuver::SlightRight: case Maneuver::KeepRight: case Maneuver::ExitRight: return 1;
      case Maneuver::Roundabout: case Maneuver::MiniRoundabout: return s.turnDeg < -45.0 ? -1 : s.turnDeg > 45.0 ? 1 : 0;
      default: return 0;
    }
  };
  auto prefer = [&](LaneHint& lanes, double fromM, const Step& next, double fast) {
    if (lanes.arrows.empty() || next.atM - fromM > fast) return;
    // The next one's own lanes are chosen already, for the turn after it: so these are right for two turns.
    const std::vector<bool>& wanted = next.lanes.best.empty() ? next.lanes.use : next.lanes.best;
    const auto need = std::count(wanted.begin(), wanted.end(), true);
    int side = towards(next);
    if (side == 0 && need > 0 && need < static_cast<long>(wanted.size()) && wanted.front() != wanted.back()) side = wanted.front() ? -1 : 1;
    preferLane(lanes, side, std::max(1, static_cast<int>(need)));
  };
  const auto within = [&](int point) { return isFast(*c.piece[static_cast<size_t>(std::max(0, point - 1))]) ? 1200.0 : 400.0; };
  for (size_t k = g.steps.size(); k-- > 1;)  // from the end, as each looks at the one after it
    if (k + 1 < g.steps.size()) prefer(g.steps[k].lanes, std::max(g.steps[k].atM, g.steps[k].leaveAtM), g.steps[k + 1], within(g.steps[k].point));
  // Paint that a turn close ahead uses is the turn's.
  std::erase_if(g.passes, [&](const LanePass& p) {
    return std::any_of(g.steps.begin(), g.steps.end(), [&](const Step& s) {
      return s.atM >= p.atM - 1.0 && s.atM - p.atM < 80.0 && s.type != Maneuver::Arrive && (s.lanes.arrows == p.lanes.arrows || s.atM - p.atM < 25.0);
    });
  });
  for (LanePass& p : g.passes) {
    const auto next = std::find_if(g.steps.begin(), g.steps.end(), [&](const Step& s) { return s.atM > p.atM; });
    if (next != g.steps.end()) prefer(p.lanes, p.atM, *next, within(p.point));
  }
  // A turn to a side that no arrow points to: the paint is for something else (a filter lane left out, an old tag). Better none.
  for (Step& s : g.steps) {
    const int way = s.type == Maneuver::Left || s.type == Maneuver::SharpLeft ? -1 : s.type == Maneuver::Right || s.type == Maneuver::SharpRight ? 1 : 0;
    if (way == 0 || std::fabs(s.turnDeg) < 45.0) continue;
    const bool any = std::any_of(s.lanes.arrows.begin(), s.lanes.arrows.end(), [&](const std::string& a) { return a.empty() || a == "none" || a.find(way < 0 ? "left" : "right") != std::string::npos; });
    if (!s.lanes.arrows.empty() && !any) s.lanes = {}, s.stages.clear();
  }
  for (Step& s : g.steps)
    if (!s.lanes.arrows.empty() && s.point > 0 && (isFast(*c.piece[static_cast<size_t>(s.point) - 1]) || highway(*c.piece[static_cast<size_t>(s.point) - 1]) == "motorway_link")) {
      const bool left = s.type == Maneuver::ExitLeft || s.type == Maneuver::KeepLeft, right = s.type == Maneuver::ExitRight || s.type == Maneuver::KeepRight;
      if ((left && s.lanes.use.front()) || (right && s.lanes.use.back())) s.stages = laneStages(c, static_cast<size_t>(s.point), s.lanes, left ? -1 : 1);
    }
  for (LanePass& p : g.passes) {
    if (p.side == 0 && p.lanes.use.front() != p.lanes.use.back() && isMotorway(*c.piece[static_cast<size_t>(p.point) - 1])) p.side = p.lanes.use.front() ? 1 : -1;
    p.stages = laneStages(c, static_cast<size_t>(p.point), p.lanes, p.side);
    if (!p.stages.empty()) p.fromM = std::max(p.fromM, p.stages.front().fromM);
  }

  // "At the lights, turn right": the lights are at the turn (OpenStreetMap puts
  // them at the junction or its stop line). Not when another set comes shortly
  // before, or the driver could turn there.
  for (Step& s : g.steps) {
    switch (s.type) {
      case Maneuver::Left: case Maneuver::Right: case Maneuver::SharpLeft: case Maneuver::SharpRight:
      case Maneuver::SlightLeft: case Maneuver::SlightRight: break;
      default: continue;
    }
    const double end = std::max(s.atM, s.leaveAtM) + 10.0;
    bool before = false;
    for (const double at : g.signalsAtM) {
      before |= at >= s.atM - 150.0 && at < s.atM - 30.0;
      s.atLights |= at >= s.atM - 30.0 && at <= end;
    }
    s.atLights &= !before;
  }

  // Arrive.
  {
    Step s;
    s.type = Maneuver::Arrive;
    s.point = static_cast<int>(n - 1);
    s.atM = c.d[n - 1];
    const LatLon end = route.points[n - 1];
    if (distanceM(end, destination) > 5.0) {
      const double rel = norm180(bearingDeg(end, destination) - c.inBearing(n - 1));
      if (std::fabs(rel) > 20.0 && std::fabs(rel) < 160.0) {
        s.destinationSideKnown = true;
        s.destinationOnLeft = rel < 0;
      }
    }
    s.text = s.destinationSideKnown
                 ? std::string("You have arrived. Your destination is on the ") + (s.destinationOnLeft ? "left" : "right")
                 : "You have arrived";
    g.steps.push_back(s);
  }
  std::vector<Span> turns;
  for (const Step& st : g.steps) turns.push_back({st.atM, std::max(st.atM, st.leaveAtM)});
  g.bends = bendsOn(route.points, g.pointAtM, turns);
  for (const Step& s : g.steps) addDeck(c, g, static_cast<size_t>(std::max(0, s.point)), s.lanes);
  for (const LanePass& p : g.passes)
    if (p.ring == 0) addDeck(c, g, static_cast<size_t>(p.point), p.lanes);
  for (size_t i = 0; i < c.piece.size() && i + 1 < c.d.size(); ++i) {
    const Tags& t = *c.piece[i];
    const std::string& kind = t.get("highway");
    RoadRun r;
    r.fromM = c.d[i], r.toM = c.d[i + 1];
    r.lanes = std::clamp(laneCount(t), 0, 8);
    r.oneWay = isOneway(t);
    r.ring = isRoundabout(t);
    if (const std::string& at = t.get("placement"); r.oneWay && r.lanes > 1 && !at.empty())
      if (const size_t colon = at.find(':'); colon != std::string::npos) {
        // "right_of:1": the line is drawn along the right edge of the 1st lane from the left.
        const int lane = std::atoi(at.c_str() + colon + 1);
        const std::string where = at.substr(0, colon);
        const double edge = where == "right_of" ? lane : where == "left_of" ? lane - 1 : where == "middle_of" ? lane - 0.5 : -1.0;
        if (lane >= 1 && lane <= r.lanes && edge >= 0.0) r.shiftM = (r.lanes / 2.0 - edge) * 3.2;
      }
    r.link = kind.size() > 5 && kind.compare(kind.size() - 5, 5, "_link") == 0;
    const std::string base = r.link ? kind.substr(0, kind.size() - 5) : kind;
    r.cls = base == "motorway" ? 6 : base == "trunk" ? 5 : base == "primary" ? 4 : base == "secondary" ? 3 : base == "tertiary" ? 2 : base == "service" ? 0 : 1;
    if (!g.runs.empty()) {
      RoadRun& last = g.runs.back();
      if (last.lanes == r.lanes && last.cls == r.cls && last.oneWay == r.oneWay && last.ring == r.ring && last.link == r.link && last.shiftM == r.shiftM) {
        last.toM = r.toM;
        continue;
      }
    }
    if (r.toM > r.fromM) g.runs.push_back(r);
  }
  for (const Step& s : g.steps) {
    if (s.type == Maneuver::Depart || s.type == Maneuver::Arrive || s.type == Maneuver::Continue) continue;
    if (std::fabs(s.turnDeg) > 35.0) g.gapsAtM.push_back(s.atM);
    if (s.leaveAtM > s.atM) g.gapsAtM.push_back(s.leaveAtM);
  }
  std::sort(g.decks.begin(), g.decks.end(), [](const LaneDeck& a, const LaneDeck& b) { return a.toM < b.toM; });
  planRings(g);
  afterTheLights(route, g);
}

}  // namespace dm::guide
