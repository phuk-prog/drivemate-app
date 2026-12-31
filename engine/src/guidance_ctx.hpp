#pragma once
// Only for the files that make the guidance (guidance*.cpp): how a road's tags are read, and the route with its roads, turns and lanes.

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <deque>
#include <map>
#include <string>
#include <vector>

#include "dm/guidance.hpp"
#include "dm/roadside.hpp"

namespace dm::guide {

constexpr double kTurnWindowM = 25.0;

inline double norm180(double a) {
  a = std::fmod(a + 540.0, 360.0) - 180.0;
  return a == -180.0 ? 180.0 : a;
}

inline const std::string& highway(const Tags& t) { return t.get("highway"); }
inline bool isRoundabout(const Tags& t) {
  const auto& j = t.get("junction");
  return j == "roundabout" || j == "circular";
}
inline bool isLink(const Tags& t) {
  const auto& h = highway(t);
  return h.size() > 5 && h.compare(h.size() - 5, 5, "_link") == 0;
}
inline bool isMotorway(const Tags& t) { return highway(t) == "motorway"; }
// Fast roads where exits are by slip road: motorways and trunk dual carriageways.
inline bool isFast(const Tags& t) { return highway(t) == "motorway" || highway(t) == "trunk"; }
inline bool ignorable(const Tags& t) {
  static const char* minor[] = {"service", "track", "path", "footway", "cycleway", "bridleway", "steps",
                                "pedestrian", "busway", "bus_guideway", "construction", "proposed", "escape"};
  for (const char* r : minor)
    if (highway(t) == r) return true;
  return false;
}
inline bool isOneway(const Tags& t) {
  const auto& o = t.get("oneway");
  return o == "yes" || o == "1" || o == "true" || isRoundabout(t) || isMotorway(t) || highway(t) == "motorway_link";
}

inline std::string trim(const std::string& s) {
  const auto a = s.find_first_not_of(" \t");
  if (a == std::string::npos) return "";
  const auto b = s.find_last_not_of(" \t");
  return s.substr(a, b - a + 1);
}

inline std::string nameOf(const Tags& t) {
  std::string n = trim(t.get("name"));
  return n.size() <= 120 ? n : "";
}

// The first road number, if it looks like one ("A38", "M4", "A1(M)", "B4034").
inline std::string refOf(const Tags& t) {
  std::string r = t.get("ref");
  const auto semi = r.find(';');
  if (semi != std::string::npos) r = r.substr(0, semi);
  r = trim(r);
  if (r.empty() || r.size() > 12) return "";
  for (char c : r)
    if (!(std::isalnum(static_cast<unsigned char>(c)) || c == ' ' || c == '(' || c == ')')) return "";
  return r;
}

inline RefStyle styleOf(const Tags& t, const std::string& ref) {
  if (ref.empty()) return RefStyle::None;
  const auto& h = highway(t);
  if (h == "motorway" || h == "motorway_link") return RefStyle::Motorway;
  if (h == "trunk" || h == "trunk_link") return RefStyle::Primary;
  return RefStyle::Other;
}

// How the road is said after "onto": numbered main roads by number ("the A38"),
// streets by name.
inline std::string ontoName(const Tags& t) {
  const std::string ref = refOf(t), name = nameOf(t);
  const auto& h = highway(t);
  const bool numbered = h == "motorway" || h == "trunk" || h == "primary" || h == "secondary" ||
                        h == "motorway_link" || h == "trunk_link";
  if (!ref.empty() && (numbered || name.empty())) return "the " + ref;
  return name;
}

// A road being turned onto, as its signs have it: "Hibel Road, the A537". The number alone says little where several roads
// one after another carry it. Motorways go by number, and so does a road whose name is a sentence.
inline std::string signedName(const Tags& t) {
  const std::string shortly = ontoName(t), name = nameOf(t);
  if (shortly.empty() || name.empty() || shortly == name || isMotorway(t) || name.find(refOf(t)) != std::string::npos || name.size() > 28) return shortly;
  return name + ", " + shortly;
}

inline std::string displayRoad(const Tags& t) {
  const std::string name = nameOf(t);
  return name.empty() ? refOf(t) : name;
}

// Signposted destinations on a slip road or fork: "A429 Chippenham, Malmesbury".
inline std::string towardsOf(const Tags& t) {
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

// As much of a sign as can be taken in by ear: a road and a place, or two of either. "M25(S), M4, Watford (W), Ascot"
// is "the M25 South, Watford West".
inline std::string signSaid(const std::string& towards) {
  std::vector<std::string> roads, places;
  std::string part;
  int depth = 0;
  auto done = [&] {
    // Compass points in brackets are words; other notes in brackets are for reading.
    for (const auto& [sign, word] : {std::pair{"(N)", " North"}, {"(S)", " South"}, {"(E)", " East"}, {"(W)", " West"}, {"(C)", " Centre"}})
      if (const size_t at = part.find(sign); at != std::string::npos) part.replace(at, 3, word);
    for (size_t open = part.find('('); open != std::string::npos; open = part.find('(', open + 1)) {
      if (part.compare(open, 3, "(M)") == 0) continue;
      const size_t close = part.find(')', open);
      part.erase(open, close == std::string::npos ? std::string::npos : close - open + 1);
      if (open == 0) break;
      --open;
    }
    for (size_t two = part.find("  "); two != std::string::npos; two = part.find("  ")) part.erase(two, 1);
    part = trim(part);
    const bool road = part.size() > 1 && (part[0] == 'A' || part[0] == 'B' || part[0] == 'M') && std::isdigit(static_cast<unsigned char>(part[1]));
    if (road) {
      // The number, a compass point with it, then maybe the first place: "A3102 Swindon", "M25 South Watford".
      size_t end = part.find(' ');
      if (end != std::string::npos)
        for (const char* point : {" North", " South", " East", " West"})
          if (const size_t to = end + std::string(point).size(); part.compare(end, to - end, point) == 0 && (to == part.size() || part[to] == ' ')) {  // (not "A45 Northampton")
            end = to;
            break;
          }
      roads.push_back("the " + part.substr(0, end));
      if (end != std::string::npos && end < part.size()) places.push_back(trim(part.substr(end)));
    } else if (!part.empty()) {
      places.push_back(part);
    }
    part.clear();
  };
  for (const char ch : towards) {
    if (ch == '(') ++depth;
    if (ch == ')') --depth;
    if (ch == ',' && depth <= 0) done();
    else part += ch;
  }
  done();
  // "The NORTH", as painted on the sign, is "the North".
  for (std::string& p : places) {
    if (p.rfind("The ", 0) == 0) p[0] = 't';
    for (size_t a = 0; a < p.size();) {
      size_t b = a;
      while (b < p.size() && std::isupper(static_cast<unsigned char>(p[b]))) ++b;
      const bool word = b - a >= 4 && (b == p.size() || !std::isalpha(static_cast<unsigned char>(p[b])));
      if (word) std::transform(p.begin() + static_cast<long>(a) + 1, p.begin() + static_cast<long>(b), p.begin() + static_cast<long>(a) + 1, [](unsigned char ch) { return static_cast<char>(std::tolower(ch)); });
      a = std::max(b, a + 1);
    }
  }
  std::string s = roads.empty() ? "" : roads[0];
  const size_t most = roads.empty() ? 2 : 1;
  for (size_t k = 0; k < places.size() && k < most; ++k) s += (s.empty() ? "" : ", ") + places[k];
  if (places.empty() && roads.size() > 1) s += " and " + roads[1];
  return s.empty() ? towards : s;
}

inline std::string compass(double bearing) {
  static const char* names[] = {"north", "north-east", "east", "south-east", "south", "south-west", "west", "north-west"};
  const int i = static_cast<int>(std::lround(std::fmod(bearing + 360.0, 360.0) / 45.0)) % 8;
  return names[i];
}

// How big a road is, slip roads as the road they serve.
inline int rank(const Tags& t) {
  static const char* order[] = {"service", "residential", "tertiary", "secondary", "primary", "trunk", "motorway"};
  const std::string& h = highway(t);
  for (int k = 6; k > 1; --k)
    if (h.rfind(order[k], 0) == 0) return k;
  return h == "service" ? 0 : 1;
}

struct Ctx {
  const Route& r;
  const TagSource& tags;
  std::vector<double> d;  // distance at each point
  std::vector<const Tags*> piece;
  const Roadside* roadside = nullptr;
  std::map<int64_t, Tags> recounted;  // roads whose number of lanes on the map is wrong all along
  std::map<int64_t, std::string> reviewed;  // one-way roads whose arrows a person has put right
  std::deque<Tags> recountedEnds;     // and those where it is only the last metres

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
  double inBearing(size_t i, double overM = kTurnWindowM) const {
    const LatLon before = along(std::max(0.0, d[i] - overM));
    if (distanceM(before, r.points[i]) < 3.0) return bearingDeg(r.points[i - 1], r.points[i]);
    return bearingDeg(before, r.points[i]);
  }
  // Bearing leaving point i, measured over the next 25 m.
  double outBearing(size_t i, double overM = kTurnWindowM) const {
    const LatLon after = along(std::min(d.back(), d[i] + overM));
    if (distanceM(r.points[i], after) < 3.0) return bearingDeg(r.points[i], r.points[i + 1]);
    return bearingDeg(r.points[i], after);
  }
  // The change of direction a driver sees at i. A slip or a wide corner can point a long way round for its first
  // metres and then come back: over 45 m it is the turn it looks like. Never over the next junction.
  double turnAt(size_t i) const {
    const double near = norm180(outBearing(i) - inBearing(i));
    if (std::fabs(near) < 40.0) return near;
    for (size_t k = i + 1; k + 1 < r.points.size() && d[k] < d[i] + 45.0; ++k)
      if (choicesAt(k) > 1) return near;
    if (d[i] + 45.0 > d.back()) return near;
    const double far = norm180(bearingDeg(along(d[i] + 5.0), along(d[i] + 45.0)) - inBearing(i));
    return near * far > 0 && std::fabs(far) < std::fabs(near) && std::fabs(far) >= 25.0 ? far : near;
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
  struct Painted {
    std::string lanes;
    size_t until = 0;  // the point the lanes lead up to
  };
  // The two halves of one junction (across a central gap) count as one.
  bool sameJunction(size_t k, size_t i) const {
    // Nor does a side street or a car park just before the junction end the paint for it.
    bool minor = d[i] - d[k] <= 80.0;
    for (const RouteExit& e : exitsAt(k)) minor &= rank(wayTags(e.way)) <= 1 || ignorable(wayTags(e.way));
    if ((d[i] - d[k] > 35.0 && !minor) || exitsAt(k).empty()) return false;
    // Paint before a turn already made says nothing about the next junction.
    if (std::fabs(norm180(outBearing(k, 12.0) - inBearing(k))) > 30.0) return false;
    if (minor) return true;
    for (const RouteExit& e : exitsAt(k)) {
      const Tags& t = wayTags(e.way);
      if (!isOneway(t) && !ignorable(t)) return false;
    }
    return true;
  }
  // Lanes that only say which are for buses have no arrows to read.
  static std::string painted(const std::string& v) {
    std::string left = v;
    for (size_t at; (at = left.find("bus")) != std::string::npos;) left.erase(at, 3);
    return left.find_first_not_of('|') == std::string::npos ? "" : v;
  }
  // The arrows of a one-way road for a car where the road details have them wrong. Null when they are right.
  const std::string* carLanes(int64_t way) const {
    if (const auto it = reviewed.find(way); it != reviewed.end()) return &it->second;
    return roadside ? roadside->oneWayLanes(way) : nullptr;
  }
  // The arrows of piece k as they face a driver on the route, for a car.
  std::string lanesOn(size_t k) const {
    const Tags& t = *piece[k];
    if (!isOneway(t)) return roadside ? painted(roadside->lanesTowards(r.ways[k], r.nodeIds[k + 1])) : "";
    const std::string* cars = carLanes(r.ways[k]);
    return cars ? painted(*cars) : t.get("turn:lanes");
  }
  Painted paintedUpTo(size_t i) const {
    for (size_t k = i; k-- > 0;) {
      const Tags& t = *piece[k];
      if (k + 1 == i || r.ways[k] != r.ways[k + 1]) {
        std::string v = isOneway(t) ? t.get("turn:lanes") : "";
        if (v.empty() && isOneway(t)) v = t.get("turn:lanes:forward");
        if (isOneway(t))
          if (const std::string* cars = carLanes(r.ways[k])) v = *cars;
        if (v.empty() && roadside) v = roadside->lanesTowards(r.ways[k], r.nodeIds[k + 1]);
        v = painted(v);
        if (!v.empty()) return {v, k + 1};
      }
      if (k == 0 || d[i] - d[k] > 100.0 || (choicesAt(k) > 1 && !sameJunction(k, i))) break;
    }
    return {};
  }
  std::string lanesUpTo(size_t i) const { return paintedUpTo(i).lanes; }
  // Which of the `count` lanes of piece k are for buses ("bus||": the first of three).
  std::vector<bool> busLanes(size_t k, int count) const {
    std::vector<bool> out;
    if (const std::string* v = carLanes(r.ways[k]); v && !v->empty())
      for (size_t at = 0; at != std::string::npos; at = v->find('|', at)) {
        if (!out.empty()) ++at;
        out.push_back(v->compare(at, 3, "bus") == 0);
      }
    if (static_cast<int>(out.size()) != count) out.assign(static_cast<size_t>(count), false);
    return out;
  }
  // The lanes for leaving junction i `turn` degrees from the way in, against the other roads that leave there.
  LaneHint lanesOut(size_t i, double turn) const {
    const Painted p = paintedUpTo(i);
    if (p.lanes.empty()) return LaneHint{};
    const double base = inBearing(p.until);
    std::vector<double> others;
    for (size_t k = p.until; k <= i; ++k)
      for (const RouteExit& e : exitsAt(k)) {
        const double rel = norm180(e.bearingDeg - base);
        // The road ahead between the two halves of a junction is the way we go.
        if (k < i && std::fabs(rel) < 20.0) continue;
        // Nor is a side street passed on the way what the arrows are about.
        if (k < i && (rank(wayTags(e.way)) <= 1 || ignorable(wayTags(e.way)))) continue;
        others.push_back(rel);
      }
    const std::string here = p.until == i ? forThisExit(p.lanes, i) : p.lanes;
    LaneHint h = lanesTo(here, norm180(turn + inBearing(i) - base), others);
    if (here == p.lanes || h.arrows.empty()) return h;
    h.arrows = byLane(p.lanes);  // shown as painted
    for (std::string& lane : h.arrows)
      if (lane.empty()) lane = "none";
    return h;
  }
  static std::vector<std::string> byLane(const std::string& paint) {
    std::vector<std::string> out{""};
    for (const char ch : paint) {
      if (ch == '|') out.emplace_back();
      else out.back() += ch;
    }
    return out;
  }
  // Two exits close together are often painted as one: "slight_left|slight_left;through|through|through" before the first,
  // "slight_left;through|through|through" between them. The arrow the second still has is for the second. Only where the
  // lanes add up (four are one for the slip road and three beyond) and the paint beyond is the very same.
  std::string forThisExit(const std::string& paint, size_t i) const {
    if (!isFast(*piece[i - 1]) || !isOneway(*piece[i - 1]) || exitsAt(i).size() != 1) return paint;
    const RouteExit& other = exitsAt(i).front();
    const bool leaves = isLink(*piece[i]);
    if (leaves == isLink(wayTags(other.way))) return paint;
    const Tags& slip = leaves ? *piece[i] : wayTags(other.way);
    const Tags& on = leaves ? wayTags(other.way) : *piece[i];
    if (!isFast(on)) return paint;
    const bool left = (norm180(other.bearingDeg - inBearing(i)) < norm180(outBearing(i) - inBearing(i))) != leaves;
    std::vector<std::string> lanes = byLane(paint);
    const std::vector<std::string> beyond = byLane(on.get("turn:lanes"));
    const size_t off = static_cast<size_t>(std::max(0, std::atoi(slip.get("lanes").c_str())));
    if (off == 0 || lanes.size() != beyond.size() + off) return paint;
    const size_t from = left ? off : 0;
    const std::string arrow = left ? "left" : "right";
    std::string out;
    for (size_t k = 0; k < beyond.size(); ++k) {
      if (lanes[from + k] != beyond[k]) return paint;
      if (beyond[k].find(arrow) != std::string::npos && beyond[k].find("through") != std::string::npos) lanes[from + k] = "through";
    }
    for (size_t k = 0; k < lanes.size(); ++k) out += (k ? "|" : "") + lanes[k];
    return out;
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
    if (const auto it = recounted.find(id); it != recounted.end()) return it->second;
    return *t;
  }
  // Puts right the number of lanes where it was checked (Roadside::checkedCount). Arrows on the map win: it was looked at since.
  static bool wrongCount(const Tags& t, const Roadside::LaneCount& n) {
    return isOneway(t) && t.get("turn:lanes").empty() && std::atoi(t.get("lanes").c_str()) == n.was;
  }
  static Tags with(const Tags& t, const std::string& key, const std::string& value) {
    auto kv = t.all();
    const auto it = std::find_if(kv.begin(), kv.end(), [&](const auto& tag) { return tag.first == key; });
    if (it != kv.end()) it->second = value;
    else kv.emplace_back(key, value);
    return Tags(std::move(kv));
  }
  static Tags withLaneCount(const Tags& t, int lanes) { return with(t, "lanes", std::to_string(lanes)); }
  void recount() {
    if (!roadside) return;
    const auto whole = [&](int64_t way) {
      const auto* n = roadside->checkedCount(way);
      const Tags* t = n && n->lastM <= 0.0 && !recounted.count(way) ? tags.way(way) : nullptr;
      if (t && wrongCount(*t, *n)) recounted.emplace(way, withLaneCount(*t, n->lanes));
      const auto* a = roadside->reviewedOneWay(way);
      if (!a || reviewed.count(way) || !tags.way(way)) return;
      const Tags& road = wayTags(way);
      const std::string* cars = roadside->oneWayLanes(way);
      const std::string& said = cars ? *cars : road.get("turn:lanes").empty() ? road.get("turn:lanes:forward") : road.get("turn:lanes");
      if (!isOneway(road) || said != a->was) return;  // the map has changed since
      reviewed[way] = a->now;
      recounted[way] = with(road, "turn:lanes", a->now);
    };
    for (int64_t way : r.ways) whole(way);
    for (const auto& [point, exits] : r.exits)
      for (const RouteExit& e : exits) whole(e.way);
    double endM = -1.0;  // where the road of piece k ends, when the route follows it to there
    for (size_t k = piece.size(); k-- > 0;) {
      piece[k] = &wayTags(r.ways[k]);
      const auto* n = roadside->checkedCount(r.ways[k]);
      if (!n || n->lastM <= 0.0) continue;
      if (k + 1 == piece.size() || r.ways[k + 1] != r.ways[k]) endM = r.nodeIds[k + 1] == n->lastNode ? d[k + 1] : -1.0;
      if (endM < 0.0 || endM - (d[k] + d[k + 1]) / 2.0 > n->lastM || !wrongCount(*piece[k], *n)) continue;
      recountedEnds.push_back(withLaneCount(*piece[k], n->lanes));
      piece[k] = &recountedEnds.back();
    }
  }
};

// "to stay on the A57": the road goes on under the same number or name, but the driver must do something to follow it.
inline std::string toStay(const Tags& out) {
  const std::string n = ontoName(out);
  return n.empty() ? "" : " to stay on " + n;
}

// How many lanes the road had before the lanes painted up to `until` began; 0 when the map does not say.
inline int lanesBefore(const Ctx& c, size_t until) {
  if (until == 0) return 0;
  const std::string& painted = c.piece[until - 1]->get("turn:lanes");
  const std::string& wide = c.piece[until - 1]->get("lanes");
  size_t k = until - 1;
  const auto same = [&](size_t j) { return c.piece[j]->get("turn:lanes") == painted && c.piece[j]->get("lanes") == wide; };
  while (k > 0 && same(k)) --k;
  if (same(k)) return 0;
  return std::atoi(c.piece[k]->get("lanes").c_str());
}

inline int laneCount(const Tags& t) { return std::atoi(t.get("lanes").c_str()); }

// The lanes of a stretch: as many as have arrows painted, else the number on the map. Where the two differ, the paint was
// looked at lane by lane.
inline int lanesOn(const Tags& t) {
  const std::string& paint = t.get("turn:lanes");
  if (paint.empty()) return laneCount(t);
  const int painted = static_cast<int>(std::count(paint.begin(), paint.end(), '|')) + 1;
  // Arrows for fewer lanes than the road has: one was missed.
  return isFast(t) && isOneway(t) ? std::max(painted, laneCount(t)) : painted;
}

// Staying on a fast road past an exit: how many lanes it had for the people already on it, half a mile before (one opened
// for the exit since then has nobody in it), and where the widest part starts.
struct FastLanes {
  int usual = 0;
  double openedM = 0.0;
};
inline FastLanes fastLanesBefore(const Ctx& c, size_t i) {
  const int now = lanesOn(*c.piece[i - 1]);
  FastLanes f{now, 0.0};
  bool wide = true;
  for (size_t k = i; k-- > 0 && c.d[i] - c.d[k + 1] < 800.0;) {
    if (isLink(*c.piece[k])) {
      // Just joined, on the left: in the very lanes that leave.
      if (wide) f.usual = now;
      return f;
    }
    const int lanes = lanesOn(*c.piece[k]);
    if (lanes <= 0) continue;
    if (lanes < now && wide) wide = false, f.openedM = c.d[k + 1];
    f.usual = std::min(f.usual, lanes);
  }
  return f;
}

// The lanes that leave have only been added for that, within half a mile, in one go or in two: everybody already on the road is in a lane that
// goes on, and there is nothing to know. A lane that merges goes on too.
inline bool addedToLeave(const Ctx& c, size_t i, const LaneHint& lanes) {
  if (lanes.use.empty()) return false;
  long on = 0, leaving = 0;
  for (size_t k = 0; k < lanes.use.size(); ++k) {
    if (lanes.use[k]) ++on;
    else if (lanes.arrows[k].rfind("merge_to", 0) != 0) ++leaving;
  }
  if (leaving == 0) return true;
  const size_t until = c.paintedUpTo(i).until;
  for (size_t k = until; k-- > 0 && c.d[until] - c.d[k + 1] < 800.0;) {
    const Tags& t = *c.piece[k];
    // Joined here, or turned on to this road: in any lane at all.
    if (isLink(t) || isRoundabout(t)) return false;
    int had = laneCount(t);
    // Of a two-way road the map has the lanes of both directions together: two of them are one each way, more could be anything.
    if (!isOneway(t)) had = had == 2 ? 1 : 0;
    if (had > 0 && had <= on) return true;
    if (k > 0 && std::fabs(norm180(c.outBearing(k) - c.inBearing(k))) > 45.0) return false;
  }
  return false;
}

// Lanes for junction i, back along the road to where each of them begins, so that a driver on three lanes is shown three.
// `side`: where lanes open, -1 left, 1 right. For a road that divides, the side the route takes: the lanes lit on the way
// there are then right wherever the new one opens.
inline std::vector<LaneStage> laneStages(const Ctx& c, size_t i, const LaneHint& all, int side) {
  const int full = static_cast<int>(all.arrows.size());
  if (full < 2 || side == 0) return {};
  // Painted a little before the junction itself.
  size_t last = i;
  while (last > 1 && lanesOn(*c.piece[last - 1]) != full && c.d[i] - c.d[last - 1] < 100.0) --last;
  if (lanesOn(*c.piece[last - 1]) != full) return {};
  const bool onSlip = isLink(*c.piece[last - 1]);
  std::vector<LaneStage> out{{0.0, all}};
  int now = full;
  for (size_t k = last; k-- > 0 && c.d[i] - c.d[k + 1] < 1700.0;) {
    const int lanes = lanesOn(*c.piece[k]);
    if (lanes == now || (lanes <= 0 && isLink(*c.piece[k]) == onSlip)) continue;
    out.front().fromM = c.d[k + 1];
    // A few metres with another number is a slip in the map.
    if (out.size() > 1 && out[1].fromM - out[0].fromM < 30.0) out.erase(out.begin());
    // The slip road the driver came on by, a lane that ends, or a single lane: no lanes to show before that.
    if (isLink(*c.piece[k]) != onSlip || lanes > now || lanes < 2) return out;
    LaneStage x;
    x.lanes.usual = all.usual;
    const size_t skip = side < 0 ? static_cast<size_t>(full - lanes) : 0;
    bool any = false;
    for (size_t l = skip; l < skip + static_cast<size_t>(lanes); ++l) {
      x.lanes.use.push_back(all.use[l]);
      if (!all.best.empty()) x.lanes.best.push_back(all.best[l]);
      any |= all.use[l];
    }
    // The lane for the exit is not there yet: be in the one beside it.
    if (!any) {
      x.lanes.best.clear();
      (side < 0 ? x.lanes.use.front() : x.lanes.use.back()) = true;
    }
    if (std::none_of(x.lanes.best.begin(), x.lanes.best.end(), [](bool b) { return b; })) x.lanes.best.clear();
    // They all go ahead here: the arrows are painted later.
    for (int l = 0; l < lanes; ++l) {
      x.lanes.arrows.push_back("through");
      x.lanes.follow.push_back(x.lanes.use[static_cast<size_t>(l)] ? "through" : "");
    }
    out.insert(out.begin(), x);
    now = lanes;
  }
  return out;
}

inline void fillRoad(Step& s, const Tags& out) {
  s.road = displayRoad(out);
  s.ref = refOf(out);
  s.refStyle = styleOf(out, s.ref);
}

inline std::string onto(const Tags& out) {
  const std::string n = signedName(out);
  return n.empty() ? "" : " onto " + n;
}

// A slip road off a fast road: the junction number, the signposted places
// (from any piece of the slip road), and the road it leads to, as the driver
// reads them on the signs. Not the road being left: a slip road numbered
// "M61" off the M61 says nothing. Returns " onto ..." when no sign is known.
inline std::string exitDetails(const Ctx& c, Step& s, size_t i, const Tags& in, const JunctionSource* junctions) {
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
  // It comes out on the road it left (a roundabout below): the slip road's own name is what is on the signs.
  if (said.empty() && !nameOf(out).empty() && nameOf(out) != nameOf(in)) {
    s.road = said = nameOf(out);
    s.ref.clear();
    s.refStyle = RefStyle::None;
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

// The lanes of a step that has no arrows on the map (lane_signs.cpp): by the signs over them, by which lane leads into which, and the lane
// that is always right for that side.
LaneHint lanesBySigns(const Ctx& c, const Step& s);
LaneHint lanesByLinks(const Ctx& c, const Step& s);
LaneHint usualLane(const Ctx& c, const Step& s);
// Everything about lanes, once the steps are known: guidance_lanes.cpp, and nowhere else.
void chooseLanes(const Ctx& c, Guidance& g);
// What the road sign at the junction says, where the road itself has no destination on the map.
void signTowards(const Ctx& c, Step& s);

// The steps are found: those that are one to a driver are joined, their lanes chosen, and what is seen on the way added.
// The road itself along the route (guidance_road.cpp).
void roadFacts(const Ctx& c, const TagSource& tags, const Roadside* roadside, Guidance& g);
void finish(const Ctx& c, Guidance& g, LatLon destination);

}  // namespace dm::guide
