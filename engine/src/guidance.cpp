#include "guidance_ctx.hpp"

namespace dm {

using namespace guide;

std::string ordinal(int n) {
  const int t = n % 100;
  const char* suffix = (t >= 11 && t <= 13) ? "th" : n % 10 == 1 ? "st" : n % 10 == 2 ? "nd" : n % 10 == 3 ? "rd" : "th";
  return std::to_string(n) + suffix;
}

Guidance buildGuidance(const Route& route, const TagSource& tags, LatLon destination,
                       const JunctionSource* junctions, const Roadside* roadside) {
  if (route.points.size() < 2 || route.ways.size() + 1 != route.points.size() ||
      route.nodeIds.size() != route.points.size())
    throw RoutingError("Route is incomplete");
  Ctx c{route, tags, {}, {}, nullptr, {}, {}, {}};
  c.roadside = roadside;
  const size_t n = route.points.size();
  c.d.assign(n, 0.0);
  for (size_t i = 1; i < n; ++i) c.d[i] = c.d[i - 1] + distanceM(route.points[i - 1], route.points[i]);
  for (int64_t w : route.ways) c.piece.push_back(&c.wayTags(w));
  c.recount();

  Guidance g;
  g.pointAtM = c.d;
  for (const Tags* t : c.piece) {
    RoadPiece p;
    p.name = nameOf(*t);
    p.ref = refOf(*t);
    p.refStyle = styleOf(*t, p.ref);
    p.speedLimitMph = speedLimitMph(*t);
    p.advisedMph = advisedSpeedMph(*t);
    // Do not infer a section from a pair of unrelated speed cameras.
    p.averageZone = t->get("enforcement") == "average_speed" || t->get("average_speed") == "yes";
    p.motorway = isMotorway(*t) || highway(*t) == "motorway_link";
    const std::string& hw = highway(*t);
    p.kind = hw == "primary" || hw == "trunk" || hw == "primary_link" || hw == "trunk_link" ? RoadKind::ARoad
             : hw == "secondary" || hw == "tertiary" || hw == "secondary_link" || hw == "tertiary_link" ? RoadKind::Main
                                                                                                         : RoadKind::Minor;
    p.oneWay = isOneway(*t);
    p.dual = p.speedLimitMph >= 50 && t->get("oneway") == "yes";
    g.pieces.push_back(p);
  }
  // A few metres of road without a limit, or with another (a crossing carriageway's), between two stretches with the
  // same one: a gap in the map, not a change of limit.
  for (size_t i = 1; i < g.pieces.size();) {
    size_t e = i;
    while (e < g.pieces.size() && g.pieces[e].speedLimitMph != g.pieces[i - 1].speedLimitMph) ++e;
    const int limit = g.pieces[i - 1].speedLimitMph;
    if (e == i) {
      ++i;
      continue;
    }
    const bool blank = std::all_of(g.pieces.begin() + static_cast<long>(i), g.pieces.begin() + static_cast<long>(e), [](const RoadPiece& p) { return p.speedLimitMph == 0; });
    // A lower one is believed sooner: the sign must not show more than the road allows.
    const bool lower = std::any_of(g.pieces.begin() + static_cast<long>(i), g.pieces.begin() + static_cast<long>(e), [&](const RoadPiece& p) { return p.speedLimitMph > 0 && p.speedLimitMph < limit; });
    if (e < g.pieces.size() && limit > 0 && c.d[e] - c.d[i] < (blank ? 150.0 : lower ? 25.0 : 40.0)) {
      for (size_t k = i; k < e; ++k) g.pieces[k].speedLimitMph = limit;
      i = e + 1;
    } else {
      ++i;
    }
  }
  for (size_t i = 0; i < n; ++i) {
    const Tags* nt = tags.node(route.nodeIds[i]);
    if (nt && nt->get("highway") == "speed_camera") g.camerasAtM.push_back(c.d[i]);
    if (nt && nt->get("highway") == "traffic_signals") g.signalsAtM.push_back(c.d[i]);
    if (nt && nt->get("highway") == "crossing") g.crossingsAtM.push_back(c.d[i]);
    if (nt && (nt->get("highway") == "crossing" || nt->get("highway") == "traffic_signals") && !g.pieces.empty()) {
      RoadProp p;
      const RoadPiece& road = g.pieces[i > 0 ? i - 1 : 0];  // the one it is met on
      const int lanes = laneCount(*c.piece[i > 0 ? i - 1 : 0]);
      p.oneWay = road.oneWay;
      p.halfM = lanes > 0 ? std::clamp(lanes * 1.6 + 0.2, 2.5, 8.0) : road.kind == RoadKind::ARoad ? 3.6 : 3.0;
      p.atM = c.d[i];
      if (nt->get("highway") == "traffic_signals") {
        // Mapped in the middle of the junction, the line to stop at is some way before it. One junction has several sets: the first is met.
        const auto ways = route.choices.find(static_cast<int>(i));
        if (route.exits.count(static_cast<int>(i)) || (ways != route.choices.end() && ways->second > 1)) p.atM -= 9.0;
        if (p.atM > 5.0 && std::none_of(g.props.begin(), g.props.end(), [&](const RoadProp& o) { return o.kind == RoadProp::Signal && p.atM - o.atM < 45.0; })) g.props.push_back(p);
      } else {
        const std::string &kind = nt->get("crossing"), &ref = nt->get("crossing_ref");
        const bool lights = kind == "traffic_signals" || nt->get("crossing:signals") == "yes" || ref == "pelican" || ref == "puffin" || ref == "toucan" || ref == "pegasus";
        // Only a crossing that is said to be a zebra gets stripes.
        const bool zebra = !lights && (kind == "zebra" || kind == "uncontrolled" || ref == "zebra");
        p.kind = lights ? RoadProp::SignalCrossing : RoadProp::Zebra;
        if (p.atM > 5.0 && (lights || zebra) && std::none_of(g.props.begin(), g.props.end(), [&](const RoadProp& o) { return p.atM - o.atM < (lights && o.kind != RoadProp::Zebra ? 30.0 : 12.0); })) g.props.push_back(p);
      }
    }
    // A25: speed humps, tables and bumps (OSM traffic_calming on the node).
    if (nt) {
      const std::string calming = nt->get("traffic_calming");
      if (calming.find("hump") != std::string::npos || calming.find("table") != std::string::npos ||
          calming.find("bump") != std::string::npos || calming.find("cushion") != std::string::npos)
        g.humpsAtM.push_back(c.d[i]);
    }
  }
  if (roadside) {
    std::vector<double> more = roadside->camerasOn(route, c.d);
    for (const auto& [from, to] : roadside->zonesOn(route, c.d)) {
      g.averageFromM.push_back(from);
      more.push_back(from);
      // The app measures the average speed from here to the end of the zone.
      for (size_t i = 0; i + 1 < n; ++i)
        if (c.d[i] >= from - 1.0 && c.d[i] < to) g.pieces[i].averageZone = true;
    }
    // Not twice for one the road details have as well.
    for (double at : more) {
      const bool known = std::any_of(g.camerasAtM.begin(), g.camerasAtM.end(), [&](double k) { return std::fabs(k - at) < 60.0; });
      if (!known) g.camerasAtM.push_back(at);
    }
    std::sort(g.camerasAtM.begin(), g.camerasAtM.end());
    const auto nextTo = [](const std::vector<double>& all, double at) { return std::any_of(all.begin(), all.end(), [&](double l) { return std::fabs(l - at) < 60.0; }); };
    for (const Roadside::Passed& p : roadside->spotsOn(route, c.d)) {
      if (p.kind == Roadside::Spot::Hump) {
        // Those mapped on a stretch of road, which the points of the route do not have.
        if (std::none_of(g.humpsAtM.begin(), g.humpsAtM.end(), [&](double l) { return std::fabs(l - p.atM) < 15.0; })) g.humpsAtM.push_back(p.atM);
        continue;
      }
      // Only with lights on this route next to it (else it watches the other road), and not twice for a camera that is told already.
      if (p.kind == Roadside::Spot::RedLight && (!nextTo(g.signalsAtM, p.atM) || nextTo(g.camerasAtM, p.atM))) continue;
      g.spots.push_back(p);
    }
    std::sort(g.humpsAtM.begin(), g.humpsAtM.end());
  }

  // Depart.
  {
    Step s;
    s.type = Maneuver::Depart;
    s.point = 0;
    s.atM = 0;
    fillRoad(s, *c.piece[0]);
    s.turnDeg = 0;
    const std::string on = s.road.empty() ? "" : " on " + (ontoName(*c.piece[0]).empty() ? s.road : ontoName(*c.piece[0]));
    s.text = "Head " + compass(c.outBearing(0)) + on;
    g.steps.push_back(s);
  }

  auto pass = [&](const LaneHint& lanes, size_t i, const Tags& out, const Tags& in) {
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
  };
  // Staying on a motorway or dual carriageway past an exit. Lanes that leave are shown, and said when people are in them.
  auto stay = [&](LaneHint lanes, size_t i, const Tags& out, const Tags& in, bool exitLeft) {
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
    pass(lanes, i, out, in);
    if (g.passes.empty() || (g.passes.size() == before && g.passes.back().atM == lastM) || g.passes.back().point != static_cast<int>(i)) return;
    g.passes.back().side = exitLeft ? -1 : 1;
    if (!drops) return;
    LanePass& p = g.passes.back();
    const FastLanes had = fastLanesBefore(c, i);
    p.say = had.usual > after;
    // A lane that opened for the exit: nobody is in it, every lane the driver can be in goes on, and there is nothing to show.
    if (!p.say) g.passes.pop_back();
  };
  for (size_t i = 1; i + 1 < n; ++i) {
    const size_t at = i;  // i moves on past a roundabout
    const Tags& in = *c.piece[i - 1];
    const Tags& out = *c.piece[i];
    const int choices = c.choicesAt(i);
    const double inB = c.inBearing(i);
    const double takenRel = norm180(c.outBearing(i) - inB);
    const double turn = c.turnAt(i);
    Step s;
    s.point = static_cast<int>(i);
    s.atM = c.d[i];
    s.turnDeg = turn;

    // ---- roundabouts
    if (!isRoundabout(in) && isRoundabout(out)) {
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
      } else if (std::fabs(overall) >= 150.0) {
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
      continue;
    }
    if (isRoundabout(in) && !isRoundabout(out)) {
      // The route started on the roundabout.
      s.type = Maneuver::Roundabout;
      fillRoad(s, out);
      s.leaveAtM = c.d[i];
      s.text = "Leave the roundabout" + onto(out);
      g.steps.push_back(s);
      continue;
    }
    if (isRoundabout(in) && isRoundabout(out)) continue;

    const Tags* nodeTags = tags.node(route.nodeIds[i]);
    if (nodeTags && nodeTags->get("highway") == "mini_roundabout" && choices > 1) {
      s.type = Maneuver::MiniRoundabout;
      fillRoad(s, out);
      s.text = std::fabs(turn) <= 35.0 ? "At the mini-roundabout, go straight on" + onto(out)
               : std::fabs(turn) >= 150.0 ? "At the mini-roundabout, turn back"
               : std::string("At the mini-roundabout, turn ") + (turn < 0 ? "left" : "right") + onto(out);
      s.lanes = c.lanesOut(at, turn);
      g.steps.push_back(s);
      continue;
    }

    // ---- joining a motorway (said even without a choice: the driver merges)
    if (isLink(in) && isMotorway(out)) {
      // "Keep right onto the A167(M)" a moment ago has said it.
      if (!g.steps.empty() && g.steps.back().type != Maneuver::Depart && !refOf(out).empty() && g.steps.back().ref == refOf(out) && c.d[i] - g.steps.back().atM < 800.0) continue;
      s.type = Maneuver::Join;
      fillRoad(s, out);
      const std::string ref = refOf(out);
      s.text = ref.empty() ? "Join the motorway" : "Join the " + ref;
      g.steps.push_back(s);
      continue;
    }

    // No other legal way: a bend needs no word, but arriving at a different road
    // (a T-junction onto a dual carriageway, where only one way is legal) does.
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
      if ((!otherRoad && !(forbidden && rank(in) >= 2)) || std::fabs(turn) < (ontoSlip ? 30.0 : 45.0)) continue;
    }

    // The other ways out, relative to the way the car is heading.
    std::vector<std::pair<double, const Tags*>> others;
    for (const RouteExit& e : c.exitsAt(i)) others.push_back({norm180(e.bearingDeg - inB), &c.wayTags(e.way)});

    const double takenFirst = norm180(bearingDeg(route.points[i], route.points[i + 1]) - inB);
    if (std::fabs(takenRel) < 75.0) {
      s.branches.push_back(takenRel);
      for (const auto& o : others)
        if (std::fabs(o.first) < 75.0) s.branches.push_back(o.first);
    }

    // ---- leaving a fast road by a slip road (the fast road carries on beside it)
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
      continue;
    }

    // ---- a staggered crossroads: a sharp turn, and within a car's length or two the opposite one back into line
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
            continue;
          }
          s.type = Maneuver::Continue;
          s.turnDeg = 0.0;
          s.leaveAtM = c.d[k];
          fillRoad(s, over);
          s.text = "Go straight over the crossroads" + (nameOf(in) == nameOf(over) && !nameOf(in).empty() ? std::string() : onto(over));
          g.steps.push_back(s);
          i = k;  // the loop's ++ moves past it
          continue;
        }
      }
    }

    // ---- following the road: same road, and it is the straightest way on.
    // Continuing can still require a lane choice before the next turn.
    const bool sameRoad = (!nameOf(in).empty() && nameOf(in) == nameOf(out)) ||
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
    double round = c.d[i] + upTo < c.d.back() ? norm180(bearingDeg(c.along(c.d[i] + upTo - 20.0), c.along(c.d[i] + upTo)) - inB) : turn;
    // Not when it sets off the other way: that is a turn, and then another.
    if (std::fabs(takenFirst) >= 30.0 && takenFirst * round < 0) round = turn;
    if (std::fabs(turn) > std::fabs(round) && turn * round > 0) round = turn;
    // The road goes straight on without us: however gently ours peels off, the driver must be told.
    bool leaves = false;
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
    bool straightest = true;
    for (const auto& o : others) straightest &= std::fabs(o.first) >= std::fabs(takenRel) - 10.0;
    // It parts left and right, two ways as big as each other and neither of them ahead: nobody can tell which without a word.
    if (!isFast(in) && std::fabs(takenRel) >= 45.0)
      for (const auto& o : others)
        if (o.first * takenRel < 0 && std::fabs(o.first) >= 45.0 && std::fabs(o.first) < 100.0 && rank(*o.second) >= rank(in) && (isLink(in) || !isLink(*o.second)))
          straightest = false;
    // A main road carrying on past a slip road or service road is also the obvious way.
    bool overMinor = true;
    for (const auto& o : others) overMinor &= isLink(*o.second) || highway(*o.second) == "service" ||
                                             (isFast(in) && !isFast(*o.second));
    // Turning onto another street by a long curve at a crossroads (Hollywood Way
    // into Brinksway: both the A560, 75 degrees in five small bends). Each bend
    // looks like following the road; to the driver it is a turn.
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
        continue;
      }
    }
    // A way out on either side of ours, all ahead: neither left nor right.
    const auto between = [&](double ours) {
      bool l = false, r = false;
      for (const auto& o : others)
        if (std::fabs(o.first) < 60.0 && std::fabs(o.first - ours) >= 5.0 && std::fabs(o.first - ours) < 45.0 && highway(*o.second) != "service") (o.first < ours ? l : r) = true;
      return l && r;
    };
    if (straightest && !leaves && std::fabs(turn) < 60.0 && (sameRoad || (overMinor && !isLink(out) && std::fabs(turn) < 30.0))) {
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
        continue;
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
          continue;
        }
      }
      // Nothing to do. If some lanes leave the road here, the screen shows which stay on it.
      if (isFast(in) && isFast(out) && !others.empty() &&
          std::all_of(others.begin(), others.end(), [&](const auto& o) { return isLink(*o.second) && (o.first < takenRel) == (others.front().first < takenRel); }))
        stay(s.lanes, i, out, in, others.front().first < takenRel);
      else
        pass(s.lanes, i, out, in);
      continue;
    }

    // ---- forks: another way out close to ours, both roughly ahead
    // Compared with the main road carrying on, if there is one; else with the nearest way.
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
      continue;
    }

    // ---- ordinary junctions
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
        pass(s.lanes, i, out, in);
        continue;
      }
      s.type = Maneuver::Continue;
      fillRoad(s, out);
      s.text = "Continue" + onto(out);
      if (s.text == "Continue") s.text = "Continue straight on";
      g.steps.push_back(s);
      continue;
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

  finish(c, g, destination);
  return g;
}

}  // namespace dm
