// The lanes, all of them: which are lit at a turn, which lead on past a way off, which suit the turn after, and from where they are there.
// It is decided here and nowhere else. What an online service says comes on top (provider.cpp), and what the driver has said on top of that.
#include "guidance_ctx.hpp"

namespace dm::guide {
namespace {

// Where the lane for a way off opens: the last place before it where the road gets wider. Not past a slip road that comes on, and not so
// far back that the lane is just one of the road's.
double laneOpens(const Ctx& c, size_t i) {
  size_t last = i;
  while (last > 1 && lanesOn(*c.piece[last - 1]) <= 0 && c.d[i] - c.d[last - 1] < 60.0) --last;
  const int now = lanesOn(*c.piece[last - 1]);
  if (now < 2) return c.d[i];
  for (size_t k = last; k-- > 0 && c.d[i] - c.d[k + 1] <= 600.0;) {
    if (isLink(*c.piece[k]) || !isOneway(*c.piece[k])) break;
    const int lanes = lanesOn(*c.piece[k]);
    if (lanes == now || lanes <= 0) continue;
    // (A few metres with another number is a slip in the map.)
    if (c.d[k + 1] - c.d[k] < 30.0 && k > 0 && lanesOn(*c.piece[k - 1]) == now) continue;
    return lanes < now && c.d[i] - c.d[k + 1] >= 50.0 ? c.d[k + 1] : c.d[i];
  }
  return c.d[i];
}

// An exit off a fast road that takes lanes with it, by their number: four before it, three on the road beyond.
LaneHint lanesByNumber(const Ctx& c, const Step& s) {
  if ((s.type != Maneuver::ExitLeft && s.type != Maneuver::ExitRight) || s.point < 1 || !c.lanesUpTo(static_cast<size_t>(s.point)).empty()) return {};
  const size_t i = static_cast<size_t>(s.point);
  const int now = lanesOn(*c.piece[i - 1]);
  int after = 0;
  for (const RouteExit& e : c.exitsAt(i))
    if (isFast(c.wayTags(e.way))) after = lanesOn(c.wayTags(e.way));
  if (after < 1 || after >= now) return {};
  LaneHint h;
  const bool left = s.type == Maneuver::ExitLeft;
  // Four lanes, then three and two: one lane may do both, or the slip road may widen. The numbers do not say which, the signs
  // over the lanes do. Without signs show nothing, but for three lanes, then two and two: there the slip road widens (so it is
  // painted at 58 of the 64 such places in the UK that have arrows on the map; at four, three and two it is 15 of 26).
  const int signs = c.roadside ? c.roadside->signsPart(c.r.ways[i - 1], now, left ? now - after : after) : 0;
  if (signs < 0) return {};
  if (lanesOn(*c.piece[i]) > now - after && signs == 0 && !(left && now == 3 && after == 2 && lanesOn(*c.piece[i]) == 2)) return {};
  const std::vector<bool> bus = c.busLanes(i - 1, now);
  if (std::find(bus.begin(), bus.end(), true) != bus.end()) return {};  // which lanes leave cannot be told by counting
  for (int k = 0; k < now; ++k) {
    const bool ours = left ? k < now - after : k >= after;
    h.arrows.push_back(!ours ? "through" : left ? "slight_left" : "slight_right");
    h.use.push_back(ours);
    h.follow.push_back(ours ? h.arrows.back() : "");
  }
  return h;
}

// A slip road is left for by the outermost lane, always, and by as many as it has. Paint that comes out otherwise was measured against the
// wrong arrow ("left|left|slight_left|through" is one way off after another) or has a lane without one.
void byTheOutside(const Ctx& c, Step& s) {
  if ((s.type != Maneuver::ExitLeft && s.type != Maneuver::ExitRight) || s.point < 1 || s.lanes.use.size() < 2) return;
  const bool left = s.type == Maneuver::ExitLeft;
  const int n = static_cast<int>(s.lanes.use.size());
  const auto lane = [&](int k) { return static_cast<size_t>(left ? k : n - 1 - k); };
  int first = 0;
  while (first < n && s.lanes.arrows[lane(first)] == "bus") ++first;
  if (first == n || s.lanes.use[lane(first)]) return;
  const std::string side = left ? "left" : "right";
  const auto leads = [&](int k) {
    const std::string& a = s.lanes.arrows[lane(k)];
    return a.empty() || a == "none" || a.find(side) != std::string::npos;
  };
  // The outermost is painted for something else: then the paint is not about this way off, and no lane is better than a wrong one.
  if (!leads(first)) {
    s.lanes = {};
    return;
  }
  const int off = std::max(1, laneCount(*c.piece[static_cast<size_t>(s.point)]));
  s.lanes.use.assign(s.lanes.use.size(), false);
  s.lanes.follow.assign(s.lanes.use.size(), "");
  s.lanes.best.clear();
  for (int k = first; k < n && k - first < off && leads(k); ++k) {
    std::string& a = s.lanes.arrows[lane(k)];
    if (a.empty() || a == "none") a = "slight_" + side;
    s.lanes.use[lane(k)] = true;
    // Of the arrows painted in it, the one to that side.
    std::string follow = a;
    for (size_t from = 0; from <= a.size();) {
      const size_t to = std::min(a.find(';', from), a.size());
      if (const std::string one = a.substr(from, to - from); one.find(side) != std::string::npos) follow = one;
      from = to + 1;
    }
    s.lanes.follow[lane(k)] = follow;
  }
}

// The surest first: what is painted (it is there already), the signs over the lanes, which lane leads into which, how many lanes there are
// before and after, and at last the lane that is always right for that side.
void ofEachStep(const Ctx& c, Step& s) {
  if (s.type == Maneuver::Depart) return;
  byTheOutside(c, s);
  if (s.lanes.arrows.empty() && s.type != Maneuver::Continue && s.point > 0 && c.lanesUpTo(static_cast<size_t>(s.point)).empty()) {
    s.lanes = lanesBySigns(c, s);
    if (s.lanes.arrows.empty()) s.lanes = lanesByLinks(c, s);
  }
  if (s.lanes.arrows.empty()) s.lanes = lanesByNumber(c, s);
  if (s.lanes.arrows.empty()) s.lanes = usualLane(c, s);
}

}  // namespace

void chooseLanes(const Ctx& c, Guidance& g) {
  for (Step& s : g.steps) ofEachStep(c, s);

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
  for (Step& s : g.steps)
    if (s.point > 0 && isFast(*c.piece[static_cast<size_t>(s.point) - 1]) &&
        (s.type == Maneuver::ExitLeft || s.type == Maneuver::ExitRight || s.type == Maneuver::KeepLeft || s.type == Maneuver::KeepRight))
      s.laneAtM = laneOpens(c, static_cast<size_t>(s.point));
  for (LanePass& p : g.passes) {
    if (p.side == 0 && p.lanes.use.front() != p.lanes.use.back() && isMotorway(*c.piece[static_cast<size_t>(p.point) - 1])) p.side = p.lanes.use.front() ? 1 : -1;
    p.stages = laneStages(c, static_cast<size_t>(p.point), p.lanes, p.side);
    if (!p.stages.empty()) p.fromM = std::max(p.fromM, p.stages.front().fromM);
  }
}

}  // namespace dm::guide
