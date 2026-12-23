#include "dm/guidance.hpp"
#include "dm/roadside.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>

namespace dm {
namespace {

constexpr double kTurnWindowM = 25.0;

double norm180(double a) {
  a = std::fmod(a + 540.0, 360.0) - 180.0;
  return a == -180.0 ? 180.0 : a;
}

const std::string& highway(const Tags& t) { return t.get("highway"); }
bool isRoundabout(const Tags& t) {
  const auto& j = t.get("junction");
  return j == "roundabout" || j == "circular";
}
bool isLink(const Tags& t) {
  const auto& h = highway(t);
  return h.size() > 5 && h.compare(h.size() - 5, 5, "_link") == 0;
}
bool isMotorway(const Tags& t) { return highway(t) == "motorway"; }
// Fast roads where exits are by slip road: motorways and trunk dual carriageways.
bool isFast(const Tags& t) { return highway(t) == "motorway" || highway(t) == "trunk"; }
bool ignorable(const Tags& t) {
  static const char* minor[] = {"service", "track", "path", "footway", "cycleway", "bridleway", "steps",
                                "pedestrian", "busway", "bus_guideway", "construction", "proposed", "escape"};
  for (const char* r : minor)
    if (highway(t) == r) return true;
  return false;
}
bool isOneway(const Tags& t) {
  const auto& o = t.get("oneway");
  return o == "yes" || o == "1" || o == "true" || isRoundabout(t) || isMotorway(t) || highway(t) == "motorway_link";
}

std::string trim(const std::string& s) {
  const auto a = s.find_first_not_of(" \t");
  if (a == std::string::npos) return "";
  const auto b = s.find_last_not_of(" \t");
  return s.substr(a, b - a + 1);
}

std::string nameOf(const Tags& t) {
  std::string n = trim(t.get("name"));
  return n.size() <= 120 ? n : "";
}

// The first road number, if it looks like one ("A38", "M4", "A1(M)", "B4034").
std::string refOf(const Tags& t) {
  std::string r = t.get("ref");
  const auto semi = r.find(';');
  if (semi != std::string::npos) r = r.substr(0, semi);
  r = trim(r);
  if (r.empty() || r.size() > 12) return "";
  for (char c : r)
    if (!(std::isalnum(static_cast<unsigned char>(c)) || c == ' ' || c == '(' || c == ')')) return "";
  return r;
}

RefStyle styleOf(const Tags& t, const std::string& ref) {
  if (ref.empty()) return RefStyle::None;
  const auto& h = highway(t);
  if (h == "motorway" || h == "motorway_link") return RefStyle::Motorway;
  if (h == "trunk" || h == "trunk_link") return RefStyle::Primary;
  return RefStyle::Other;
}

// How the road is said after "onto": numbered main roads by number ("the A38"),
// streets by name.
std::string ontoName(const Tags& t) {
  const std::string ref = refOf(t), name = nameOf(t);
  const auto& h = highway(t);
  const bool numbered = h == "motorway" || h == "trunk" || h == "primary" || h == "secondary" ||
                        h == "motorway_link" || h == "trunk_link";
  if (!ref.empty() && (numbered || name.empty())) return "the " + ref;
  return name;
}

std::string displayRoad(const Tags& t) {
  const std::string name = nameOf(t);
  return name.empty() ? refOf(t) : name;
}

// Signposted destinations on a slip road or fork: "A429 Chippenham, Malmesbury".
std::string towardsOf(const Tags& t) {
  std::string dref = t.get("destination:ref"), dest = t.get("destination");
  auto tidy = [](std::string s) {
    for (size_t p = s.find(';'); p != std::string::npos; p = s.find(';', p)) s.replace(p, 1, ", ");
    return trim(s);
  };
  dref = tidy(dref);
  dest = tidy(dest);
  if (!dref.empty() && !dest.empty()) return dref + " " + dest;
  return dref.empty() ? dest : dref;
}

std::string compass(double bearing) {
  static const char* names[] = {"north", "north-east", "east", "south-east", "south", "south-west", "west", "north-west"};
  const int i = static_cast<int>(std::lround(std::fmod(bearing + 360.0, 360.0) / 45.0)) % 8;
  return names[i];
}

struct Ctx {
  const Route& r;
  const TagSource& tags;
  std::vector<double> d;  // distance at each point
  std::vector<const Tags*> piece;
  const Roadside* roadside = nullptr;

  LatLon along(double m) const {
    if (m <= 0) return r.points.front();
    const auto it = std::lower_bound(d.begin(), d.end(), m);
    if (it == d.end()) return r.points.back();
    const size_t i = static_cast<size_t>(it - d.begin());
    if (i == 0) return r.points.front();
    const double len = d[i] - d[i - 1];
    const double f = len > 0 ? (m - d[i - 1]) / len : 1.0;
    const LatLon a = r.points[i - 1], b = r.points[i];
    return {a.lat + (b.lat - a.lat) * f, a.lon + (b.lon - a.lon) * f};
  }
  // Bearing arriving at point i, measured over the last 25 m.
  double inBearing(size_t i) const {
    const LatLon before = along(std::max(0.0, d[i] - kTurnWindowM));
    if (distanceM(before, r.points[i]) < 3.0) return bearingDeg(r.points[i - 1], r.points[i]);
    return bearingDeg(before, r.points[i]);
  }
  // Bearing leaving point i, measured over the next 25 m.
  double outBearing(size_t i) const {
    const LatLon after = along(std::min(d.back(), d[i] + kTurnWindowM));
    if (distanceM(r.points[i], after) < 3.0) return bearingDeg(r.points[i], r.points[i + 1]);
    return bearingDeg(r.points[i], after);
  }
  // A turn made as a long curve: the change of heading from i to where the curve
  // is done (45 to 70 m on), when no single bend on the way is sharp enough to be
  // a turn of its own. 0 when there is no such curve.
  double curveFrom(size_t i) const {
    if (d[i] + 70.0 > d.back()) return 0.0;
    for (size_t k = i; k + 1 < r.points.size() && d[k] <= d[i] + 70.0; ++k) {
      if (k == 0) continue;
      const double bend = norm180(bearingDeg(r.points[k], r.points[k + 1]) - bearingDeg(r.points[k - 1], r.points[k]));
      if (std::fabs(bend) > 40.0) return 0.0;
    }
    return norm180(bearingDeg(along(d[i] + 45.0), along(d[i] + 70.0)) - inBearing(i));
  }
  // The turn lanes painted on the way up to junction i. Often the last few
  // metres (past the stop line) are a road piece of their own without the tag, so
  // it looks back up to 100 m, but never past another junction.
  std::string lanesUpTo(size_t i) const {
    for (size_t k = i; k-- > 0;) {
      const Tags& t = *piece[k];
      if (k + 1 == i || r.ways[k] != r.ways[k + 1]) {
        std::string v = isOneway(t) ? t.get("turn:lanes") : "";
        if (v.empty() && isOneway(t)) v = t.get("turn:lanes:forward");
        if (v.empty() && roadside) v = roadside->lanesTowards(r.ways[k], r.nodeIds[k + 1]);
        if (!v.empty()) return v;
      }
      if (k == 0 || d[i] - d[k] > 100.0 || choicesAt(k) > 1) break;
    }
    return "";
  }
  const std::vector<RouteExit>& exitsAt(size_t i) const {
    static const std::vector<RouteExit> none;
    auto it = r.exits.find(static_cast<int>(i));
    return it == r.exits.end() ? none : it->second;
  }
  int choicesAt(size_t i) const {
    auto it = r.choices.find(static_cast<int>(i));
    return it == r.choices.end() ? 1 : it->second;
  }
  const Tags& wayTags(int64_t id) const {
    const Tags* t = tags.way(id);
    if (!t) throw RoutingError("Road details do not match the routing core");
    return *t;
  }
};

// Lanes leading the route's way, from the approach's turn:lanes `v`. `dir` is
// -1 left, 0 straight, +1 right. Empty when the map does not say or every lane
// is fine anyway.
LaneHint lanesFor(const std::string& v, int dir) {
  LaneHint h;
  if (v.empty()) return h;
  size_t start = 0;
  while (true) {
    const size_t bar = v.find('|', start);
    std::string lane = v.substr(start, bar == std::string::npos ? std::string::npos : bar - start);
    // Unmarked lanes cannot be assumed to continue through the junction.
    if (lane.empty() || lane == "none" || lane.find("merge_to_") != std::string::npos) return LaneHint{};
    h.arrows.push_back(lane);
    if (bar == std::string::npos) break;
    start = bar + 1;
  }
  auto has = [](const std::string& lane, const char* word) { return lane.find(word) != std::string::npos; };
  h.use.assign(h.arrows.size(), false);
  int count = 0;
  for (size_t i = 0; i < h.arrows.size(); ++i) {
    const std::string& a = h.arrows[i];
    bool ok;
    if (dir < 0) ok = has(a, "left") && !has(a, "merge_to_left");
    else if (dir > 0) ok = has(a, "right") && !has(a, "merge_to_right");
    else ok = has(a, "through");
    h.use[i] = ok;
    count += ok;
  }
  // For forks lacking explicit markings, leave the arrow panel hidden.
  if (count == 0 || count == static_cast<int>(h.arrows.size())) return LaneHint{};
  return h;
}

// Whether going straight on needs a card for its lanes. On a two-way road the
// usual extra lane is a pocket for turning right: whoever keeps left is fine,
// and a card for each would hide the next real turn.
bool lanesMatter(const LaneHint& lanes, const Tags& in) {
  return !lanes.use.empty() && (isOneway(in) || !lanes.use.front());
}

int dirOf(double turn) { return turn < -20.0 ? -1 : turn > 20.0 ? 1 : 0; }

void fillRoad(Step& s, const Tags& out) {
  s.road = displayRoad(out);
  s.ref = refOf(out);
  s.refStyle = styleOf(out, s.ref);
}

std::string onto(const Tags& out) {
  const std::string n = ontoName(out);
  return n.empty() ? "" : " onto " + n;
}

// A slip road off a fast road: the junction number, the signposted places
// (from any piece of the slip road), and the road it leads to, as the driver
// reads them on the signs. Not the road being left: a slip road numbered
// "M61" off the M61 says nothing. Returns " onto ..." when no sign is known.
std::string exitDetails(const Ctx& c, Step& s, size_t i, const Tags& in, const JunctionSource* junctions) {
  const size_t n = c.r.points.size();
  size_t q = i;
  while (q < n - 1 && isLink(*c.piece[q]) && c.d[q] - c.d[i] < 3000.0) {
    if (s.towards.empty()) s.towards = towardsOf(*c.piece[q]);
    ++q;
  }
  const Tags& out = *c.piece[i];
  const std::string leaving = refOf(in);
  std::string said;
  if (!refOf(out).empty() && refOf(out) != leaving) {
    fillRoad(s, out);
    said = ontoName(out);
  } else if (q < n - 1 && !isLink(*c.piece[q])) {
    const Tags& next = *c.piece[q];
    fillRoad(s, next);
    if (!isRoundabout(next)) said = ontoName(next);
  }
  if (!leaving.empty() && s.ref == leaving) {
    if (s.road == s.ref) s.road.clear();
    s.ref.clear();
    s.refStyle = RefStyle::None;
  }
  if (junctions) s.junction = junctions->junctionNear(c.r.points[i], 250.0);
  if (s.towards.empty() && s.road.empty() && !s.junction.empty()) s.road = "Junction " + s.junction;
  return said.empty() || s.road.rfind("Junction ", 0) == 0 ? "" : " onto " + said;
}

}  // namespace

void SavedSection::match(const Route& route, const Guidance& g) {
  start = end = -1;
  if (distanceM(from, to) < 100.0) return;
  auto locate = [&](LatLon pin) {
    double best = 25.0, at = -1.0;
    for (size_t i = 1; i < route.points.size(); ++i) {
      const auto hit = projectOntoSegment(pin, route.points[i - 1], route.points[i]);
      if (hit.distanceM >= 25.0) continue;
      const double along = g.pointAtM[i - 1] + hit.fraction * (g.pointAtM[i] - g.pointAtM[i - 1]);
      if (at >= 0 && std::fabs(at - along) > 75.0) return -1.0;  // repeated pass
      if (hit.distanceM < best) {
        best = hit.distanceM;
        at = along;
      }
    }
    return at;
  };
  const double a = locate(from), b = locate(to);
  if (a < 0 || b - a < 100 || b - a > 3 * distanceM(from, to)) return;
  start = a;
  end = b;
}

double SectionAverage::sample(bool valid, double along, double time) {
  if (!valid || !std::isfinite(along) || !std::isfinite(time)) {
    active = false;
    return 0;
  }
  if (!active || time < startT || along < previousM - 15) {
    active = true;
    startM = along;
    startT = time;
  }
  previousM = along;
  if (time - startT < 3 || along - startM < 15) return 0;
  return (along - startM) / (time - startT) / 0.44704;
}

std::string laneAdvice(const LaneHint& lanes) {
  if (lanes.use.size() != lanes.arrows.size() || lanes.use.size() < 2) return "";
  std::vector<int> use;
  for (size_t i = 0; i < lanes.use.size(); ++i) {
    if (lanes.use[i]) use.push_back(static_cast<int>(i + 1));
  }
  if (use.empty() || use.size() == lanes.use.size()) return "";
  if (use.size() == 1) return "Use lane " + std::to_string(use.front());
  if (use.size() == 2) return "Use lane " + std::to_string(use[0]) + " or " + std::to_string(use[1]);
  if (use.back() - use.front() + 1 != static_cast<int>(use.size())) return "";
  return "Use lanes " + std::to_string(use.front()) + " to " + std::to_string(use.back());
}

int lowerLimitAhead(const Guidance& g, size_t piece, double alongM, double& distanceM) {
  distanceM = 0;
  const int current = g.pieces.at(piece).speedLimitMph;
  for (size_t i = piece + 1; i < g.pieces.size(); ++i) {
    const double gap = g.pointAtM.at(i) - alongM;
    if (gap > 200.0) break;
    const int next = g.pieces[i].speedLimitMph;
    if (next == current) continue;
    if (gap <= 0 || next <= 0 || next > current) break;
    distanceM = gap;
    return next;
  }
  return 0;
}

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
  Ctx c{route, tags, {}, {}};
  c.roadside = roadside;
  const size_t n = route.points.size();
  c.d.assign(n, 0.0);
  for (size_t i = 1; i < n; ++i) c.d[i] = c.d[i - 1] + distanceM(route.points[i - 1], route.points[i]);
  for (int64_t w : route.ways) c.piece.push_back(&c.wayTags(w));

  Guidance g;
  g.pointAtM = c.d;
  for (const Tags* t : c.piece) {
    RoadPiece p;
    p.name = nameOf(*t);
    p.ref = refOf(*t);
    p.refStyle = styleOf(*t, p.ref);
    p.speedLimitMph = speedLimitMph(*t);
    // Do not infer a section from a pair of unrelated speed cameras.
    p.averageZone = t->get("enforcement") == "average_speed" || t->get("average_speed") == "yes";
    p.motorway = isMotorway(*t) || highway(*t) == "motorway_link";
    const std::string& hw = highway(*t);
    p.kind = hw == "primary" || hw == "trunk" || hw == "primary_link" || hw == "trunk_link" ? RoadKind::ARoad
             : hw == "secondary" || hw == "tertiary" || hw == "secondary_link" || hw == "tertiary_link" ? RoadKind::Main
                                                                                                         : RoadKind::Minor;
    p.dual = p.speedLimitMph >= 50 && t->get("oneway") == "yes";
    g.pieces.push_back(p);
  }
  for (size_t i = 0; i < n; ++i) {
    const Tags* nt = tags.node(route.nodeIds[i]);
    if (nt && nt->get("highway") == "speed_camera") g.camerasAtM.push_back(c.d[i]);
    if (nt && nt->get("highway") == "traffic_signals") g.signalsAtM.push_back(c.d[i]);
    if (nt && nt->get("highway") == "crossing") g.crossingsAtM.push_back(c.d[i]);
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

  for (size_t i = 1; i + 1 < n; ++i) {
    const size_t at = i;  // i moves on past a roundabout
    const Tags& in = *c.piece[i - 1];
    const Tags& out = *c.piece[i];
    const int choices = c.choicesAt(i);
    const double inB = c.inBearing(i);
    const double takenRel = norm180(bearingDeg(route.points[i], route.points[i + 1]) - inB);
    const double turn = norm180(c.outBearing(i) - inB);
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
      auto consider = [&](const Tags& t, size_t p, double nudge) {
        if (isRoundabout(t)) return;
        // Every arm a driver counts is an exit, from its geometry: the road's
        // class only decides whether it has a name. Only service roads, tracks
        // and paths are left out.
        if (!ignorable(t)) {
          ++passed;
          s.roundaboutExitsAtM.push_back(c.d[p]);
          s.ringArmsDeg.push_back(std::fmod(ringAt[p - i] + nudge + 360.0, 360.0));
        }
      };
      for (size_t p = i + 1; p < leave; ++p)
        for (const RouteExit& e : c.exitsAt(p)) consider(c.wayTags(e.way), p, 0.0);
      const Tags& exitWay = leaves ? *c.piece[leave] : out;
      double overall = 0.0;
      if (leaves) {
        // Exits leaving at the same point but before ours (further left, clockwise order).
        const double atB = c.inBearing(leave);
        const double ours = norm180(bearingDeg(route.points[leave], route.points[leave + 1]) - atB);
        for (const RouteExit& e : c.exitsAt(leave))
          if (norm180(e.bearingDeg - atB) < ours) consider(c.wayTags(e.way), leave, -12.0);
        overall = norm180(c.outBearing(leave) - inB);
        s.leaveAtM = c.d[leave];
        s.ringExitDeg = leave - i >= 2 ? ringAt[leave - i] : std::fmod(overall + 360.0, 360.0);
        s.ringArmsDeg.push_back(s.ringExitDeg);
      }
      int exitNo = leaves ? passed + 1 : 0;
      // An exit number that disagrees with the turn is not trusted: a 1st exit
      // is never a right turn, a 3rd or later is never a sharp left, and nobody
      // counts past 6.
      if (exitNo > 6 || (exitNo == 1 && overall > 45.0)) exitNo = 0;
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
      }
      // Roundabout lane arrows show the exit's general direction: within 45 degrees is "ahead".
      // A 1st exit is the left lanes, all the way round the right lanes.
      const int laneDir = exitNo == 1 ? -1
                          : std::fabs(overall) >= 150.0 ? 1
                          : overall < -45.0 ? -1
                          : overall > 45.0 ? 1 : 0;
      s.lanes = lanesFor(c.lanesUpTo(at), laneDir);
      // Signs often mark no lane "right": then "ahead" is every exit past the
      // left lane's. Not for an exit well round, where only the inner one may do.
      if (laneDir == 1 && exitNo != 1 && overall <= 110.0 && s.lanes.arrows.empty()) {
        const std::string marked = c.lanesUpTo(at);
        if (marked.find("right") == std::string::npos) s.lanes = lanesFor(marked, 0);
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
        if (!s.towards.empty()) s.text += " towards " + s.towards;
        else if (!s.road.empty()) s.text += " onto " + (s.road == s.ref ? "the " + s.ref : s.road);
      }
      g.steps.push_back(s);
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
      g.steps.push_back(s);
      continue;
    }

    // ---- joining a motorway (said even without a choice: the driver merges)
    if (isLink(in) && isMotorway(out)) {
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
      if (!otherRoad || std::fabs(turn) < 45.0) continue;
    }

    // The other ways out, relative to the way the car is heading.
    std::vector<std::pair<double, const Tags*>> others;
    for (const RouteExit& e : c.exitsAt(i)) others.push_back({norm180(e.bearingDeg - inB), &c.wayTags(e.way)});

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
      s.lanes = lanesFor(c.lanesUpTo(at), left ? -1 : 1);
      s.text = (s.junction.empty() ? std::string("Take the exit") : "At junction " + s.junction + ", take the exit") +
               (left ? "" : " on the right") + (s.towards.empty() ? ontoText : " towards " + s.towards);
      g.steps.push_back(s);
      continue;
    }

    // ---- following the road: same road, and it is the straightest way on.
    // Continuing can still require a lane choice before the next turn.
    const bool sameRoad = (!nameOf(in).empty() && nameOf(in) == nameOf(out)) ||
                          (!refOf(in).empty() && refOf(in) == refOf(out));
    bool straightest = true;
    for (const auto& o : others) straightest &= std::fabs(o.first) >= std::fabs(takenRel) - 10.0;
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
        s.lanes = lanesFor(c.lanesUpTo(at), dirOf(curve));
        g.steps.push_back(s);
        continue;
      }
    }
    if (straightest && std::fabs(turn) < 60.0 && (sameRoad || (overMinor && !isLink(out) && std::fabs(turn) < 30.0))) {
      // A through lane can be in the middle, or shared with an exit. Never
      // infer lane numbers from the side of a slip road.
      s.lanes = lanesFor(c.lanesUpTo(at), 0);
      // When both arms have explicit fork markings, the straighter arm
      // can still be a keep-left/right rather than a through lane.
      const auto& markings = in.get("turn:lanes");
      if (others.size() == 1 && s.lanes.arrows.empty() &&
          markings.find("slight_left") != std::string::npos && markings.find("slight_right") != std::string::npos &&
          markings.find("through") == std::string::npos && std::fabs(others.front().first) < 60.0 &&
          std::fabs(others.front().first - takenRel) >= 1.0) {
        const bool left = takenRel < others.front().first;
        s.lanes = lanesFor(c.lanesUpTo(at), left ? -1 : 1);
        if (!s.lanes.arrows.empty()) {
          s.type = left ? Maneuver::KeepLeft : Maneuver::KeepRight;
          fillRoad(s, out);
          s.text = std::string(left ? "Keep left" : "Keep right") + onto(out);
          g.steps.push_back(s);
          continue;
        }
      }
      bool fastSplit = false;
      for (const auto& [rel, t] : others)
        fastSplit |= isFast(in) && isFast(out) && (isLink(*t) || isFast(*t)) && std::fabs(rel) < 60.0;
      // Even without arrows, keep the later exit off the card until this split is passed.
      if (choices > 1 && (lanesMatter(s.lanes, in) || fastSplit)) {
        s.type = Maneuver::Continue;
        fillRoad(s, out);
        s.text = "Continue straight on";
        if (!s.road.empty()) s.text = "Stay on " + (s.road == s.ref ? "the " + s.ref : s.road);
        g.steps.push_back(s);
      }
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
        where = onto(out);
      }
      s.lanes = lanesFor(c.lanesUpTo(at), left ? -1 : 1);
      s.text = (s.junction.empty() ? std::string("Keep ") : "At junction " + s.junction + ", keep ") + (left ? "left" : "right") +
               (!s.towards.empty() && (isFast(in) || isLink(out)) ? " towards " + s.towards : where);
      g.steps.push_back(s);
      continue;
    }

    // ---- ordinary junctions
    const double a = std::fabs(turn);
    const bool left = turn < 0;
    if (a < 25.0) {
      // Straight on: only worth saying if the road changes and another way also looks straight.
      bool ambiguous = false;
      for (const auto& o : others) ambiguous |= std::fabs(o.first) < 50.0;
      const bool changes = nameOf(in) != nameOf(out) || refOf(in) != refOf(out);
      s.lanes = lanesFor(c.lanesUpTo(at), 0);
      if ((!ambiguous || !changes) && !lanesMatter(s.lanes, in)) continue;
      s.type = Maneuver::Continue;
      fillRoad(s, out);
      s.text = "Continue" + onto(out);
      if (s.text == "Continue") s.text = "Continue straight on";
      g.steps.push_back(s);
      continue;
    }
    fillRoad(s, out);
    if (a < 50.0) {
      s.type = left ? Maneuver::SlightLeft : Maneuver::SlightRight;
      s.text = std::string("Bear ") + (left ? "left" : "right") + onto(out);
    } else if (a < 130.0) {
      s.type = left ? Maneuver::Left : Maneuver::Right;
      s.text = std::string("Turn ") + (left ? "left" : "right") + onto(out);
    } else if (a < 165.0) {
      s.type = left ? Maneuver::SharpLeft : Maneuver::SharpRight;
      s.text = std::string("Take the sharp ") + (left ? "left" : "right") + onto(out);
    } else {
      s.type = Maneuver::UTurn;
      s.text = "Make a U-turn";
    }
    s.lanes = lanesFor(c.lanesUpTo(at), s.type == Maneuver::UTurn ? -1 : dirOf(turn));
    g.steps.push_back(s);
  }

  // Two turns the same way a few metres apart are one turn to a driver
  // (crossing a dual carriageway's central gap): say it once, onto the final road.
  auto side = [](Maneuver m) {
    switch (m) {
      case Maneuver::Left: case Maneuver::SharpLeft: case Maneuver::SlightLeft: return -1;
      case Maneuver::Right: case Maneuver::SharpRight: case Maneuver::SlightRight: return 1;
      default: return 0;
    }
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
      if (merged.lanes.arrows.empty()) merged.lanes = a.lanes;
      g.steps[k] = merged;
      g.steps.erase(g.steps.begin() + static_cast<long>(k) + 1);
      continue;
    }
    if (side(a.type) != 0 && side(a.type) == side(b.type) && b.atM - a.atM < 40.0 &&
        (a.road == b.road || a.road.empty() || b.road.empty())) {
      a.road = b.road.empty() ? a.road : b.road;
      a.ref = b.road.empty() ? a.ref : b.ref;
      a.refStyle = b.road.empty() ? a.refStyle : b.refStyle;
      a.turnDeg = a.turnDeg + b.turnDeg;
      const bool left = side(a.type) < 0;
      const double t = std::fabs(a.turnDeg);
      a.type = t < 50 ? (left ? Maneuver::SlightLeft : Maneuver::SlightRight)
               : t < 130 ? (left ? Maneuver::Left : Maneuver::Right)
               : t < 165 ? (left ? Maneuver::SharpLeft : Maneuver::SharpRight)
               : Maneuver::UTurn;
      const std::string onto = b.text.find(" onto ") != std::string::npos ? b.text.substr(b.text.find(" onto ")) : "";
      a.text = a.type == Maneuver::UTurn ? "Make a U-turn" + onto
               : t < 50 ? std::string("Bear ") + (left ? "left" : "right") + onto
               : t < 130 ? std::string("Turn ") + (left ? "left" : "right") + onto
               : std::string("Take the sharp ") + (left ? "left" : "right") + onto;
      g.steps.erase(g.steps.begin() + static_cast<long>(k) + 1);
      continue;
    }
    ++k;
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
  return g;
}

}  // namespace dm
