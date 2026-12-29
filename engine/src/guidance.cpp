#include "dm/guidance.hpp"
#include "dm/roadside.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <deque>
#include <map>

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

// A road being turned onto, as its signs have it: "Hibel Road, the A537". The number alone says little where several roads
// one after another carry it. Motorways go by number, and so does a road whose name is a sentence.
std::string signedName(const Tags& t) {
  const std::string shortly = ontoName(t), name = nameOf(t);
  if (shortly.empty() || name.empty() || shortly == name || isMotorway(t) || name.find(refOf(t)) != std::string::npos || name.size() > 28) return shortly;
  return name + ", " + shortly;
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

// As much of a sign as can be taken in by ear: a road and a place, or two of either. "M25(S), M4, Watford (W), Ascot"
// is "the M25 South, Watford West".
std::string signSaid(const std::string& towards) {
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
          if (part.compare(end, std::string(point).size(), point) == 0) end += std::string(point).size();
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

std::string compass(double bearing) {
  static const char* names[] = {"north", "north-east", "east", "south-east", "south", "south-west", "west", "north-west"};
  const int i = static_cast<int>(std::lround(std::fmod(bearing + 360.0, 360.0) / 45.0)) % 8;
  return names[i];
}

// How big a road is, slip roads as the road they serve.
int rank(const Tags& t) {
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
std::string toStay(const Tags& out) {
  const std::string n = ontoName(out);
  return n.empty() ? "" : " to stay on " + n;
}

// How many lanes the road had before the lanes painted up to `until` began; 0 when the map does not say.
int lanesBefore(const Ctx& c, size_t until) {
  if (until == 0) return 0;
  const std::string& painted = c.piece[until - 1]->get("turn:lanes");
  const std::string& wide = c.piece[until - 1]->get("lanes");
  size_t k = until - 1;
  while (k > 0 && c.piece[k]->get("turn:lanes") == painted && c.piece[k]->get("lanes") == wide) --k;
  if (k == 0) return 0;
  return std::atoi(c.piece[k]->get("lanes").c_str());
}

int laneCount(const Tags& t) { return std::atoi(t.get("lanes").c_str()); }

// The lanes of a stretch: as many as have arrows painted, else the number on the map. Where the two differ, the paint was
// looked at lane by lane.
int lanesOn(const Tags& t) {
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
FastLanes fastLanesBefore(const Ctx& c, size_t i) {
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

// Lanes for junction i, back along the road to where each of them begins, so that a driver on three lanes is shown three.
// `side`: where lanes open, -1 left, 1 right. For a road that divides, the side the route takes: the lanes lit on the way
// there are then right wherever the new one opens.
std::vector<LaneStage> laneStages(const Ctx& c, size_t i, const LaneHint& all, int side) {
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

void fillRoad(Step& s, const Tags& out) {
  s.road = displayRoad(out);
  s.ref = refOf(out);
  s.refStyle = styleOf(out, s.ref);
}

std::string onto(const Tags& out) {
  const std::string n = signedName(out);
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

int steadyLimitMph(const Guidance& g, double start, double end) {
  int limit = -1;
  for (size_t i = 0; i < g.pieces.size() && i + 1 < g.pointAtM.size(); ++i) {
    if (g.pointAtM[i + 1] <= start + 1.0 || g.pointAtM[i] >= end - 1.0) continue;
    const int here = g.pieces[i].speedLimitMph;
    if (here <= 0 || (limit > 0 && here != limit)) return 0;
    limit = here;
  }
  return std::max(limit, 0);
}

SectionSpan sectionAt(const Guidance& g, double alongM) {
  const size_t n = std::min(g.pieces.size(), g.pointAtM.size() - (g.pointAtM.empty() ? 0 : 1));
  if (n == 0) return {};
  const auto it = std::upper_bound(g.pointAtM.begin(), g.pointAtM.begin() + static_cast<std::ptrdiff_t>(n), alongM);
  const size_t at = it == g.pointAtM.begin() ? 0 : static_cast<size_t>(it - g.pointAtM.begin()) - 1;
  if (!g.pieces[at].averageZone) return {};
  size_t a = at, b = at;
  // One corridor of several cameras is one section, also when the map leaves a few yards out at a camera.
  const double seam = 60.0;
  for (size_t i = at; i-- > 0 && g.pointAtM[a] - g.pointAtM[i + 1] < seam;) if (g.pieces[i].averageZone) a = i;
  for (size_t i = at + 1; i < n && g.pointAtM[i] - g.pointAtM[b + 1] < seam; ++i) if (g.pieces[i].averageZone) b = i;
  return {g.pointAtM[a], g.pointAtM[b + 1], steadyLimitMph(g, g.pointAtM[a], g.pointAtM[b + 1])};
}

double SectionAverage::sample(bool inside, double along, double time, bool fix, double zoneStartM) {
  if (!inside || !std::isfinite(along) || !std::isfinite(time)) return stop(), 0;
  if (!fix) {  // a guessed place proves nothing: wait for the next fix
    waiting = active;
    return 0;
  }
  const bool jumped = active && (time < previousT || along < previousM - 15 || along - previousM > 60 * (time - previousT) + 150);
  const bool other = active && std::fabs(zoneStartM - zoneM) > 150;
  if (!active || jumped || other) {
    // Joined at its start: at most a couple of seconds past it. A route that begins inside a section does not count.
    whole = !jumped && zoneStartM > 20 && along - zoneStartM < 80;
    active = true;
    startM = along;
    startT = time;
    zoneM = zoneStartM;
  }
  waiting = false;
  previousM = along;
  previousT = time;
  if (time - startT < 3 || along - startM < 15) return 0;
  return (along - startM) / (time - startT) / 0.44704;
}

int lowerLimitAhead(const Guidance& g, size_t piece, double alongM, double& distanceM, double reachM) {
  distanceM = 0;
  const int current = g.pieces.at(piece).speedLimitMph;
  for (size_t i = piece + 1; i < g.pieces.size(); ++i) {
    const double gap = g.pointAtM.at(i) - alongM;
    if (gap > reachM) break;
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
    if (p.say) return;
    // A lane opens for the exit: the lanes of the road first, then with the new one from where it is there. Up for a
    // quarter of a mile, or since it opened.
    if (had.openedM > 0.0) p.fromM = std::min(had.openedM, c.d[i] - 400.0);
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
    const auto need = std::count(next.lanes.use.begin(), next.lanes.use.end(), true);
    preferLane(lanes, towards(next), std::max(1, static_cast<int>(need)));
  };
  const auto within = [&](int point) { return isFast(*c.piece[static_cast<size_t>(std::max(0, point - 1))]) ? 1200.0 : 400.0; };
  for (size_t k = 1; k + 1 < g.steps.size(); ++k) prefer(g.steps[k].lanes, std::max(g.steps[k].atM, g.steps[k].leaveAtM), g.steps[k + 1], within(g.steps[k].point));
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
    r.link = kind.size() > 5 && kind.compare(kind.size() - 5, 5, "_link") == 0;
    const std::string base = r.link ? kind.substr(0, kind.size() - 5) : kind;
    r.cls = base == "motorway" ? 6 : base == "trunk" ? 5 : base == "primary" ? 4 : base == "secondary" ? 3 : base == "tertiary" ? 2 : base == "service" ? 0 : 1;
    if (!g.runs.empty()) {
      RoadRun& last = g.runs.back();
      if (last.lanes == r.lanes && last.cls == r.cls && last.oneWay == r.oneWay && last.ring == r.ring && last.link == r.link) {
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
  afterTheLights(route, g);
  return g;
}

}  // namespace dm
