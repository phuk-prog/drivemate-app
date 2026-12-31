#include "dm/provider.hpp"

#include <algorithm>
#include <functional>
#include <unordered_map>
#include <cctype>
#include <cmath>

#include "dm/traffic.hpp"
#include "dm/uk_distance.hpp"

namespace dm {
namespace {

// -1 left, 0 straight, +1 right: which lanes a step wants.
int laneDir(const Step& s) {
  switch (s.type) {
    case Maneuver::Left: case Maneuver::SlightLeft: case Maneuver::SharpLeft: case Maneuver::KeepLeft: case Maneuver::ExitLeft:
    case Maneuver::UTurn: return s.type == Maneuver::UTurn ? 1 : -1;
    case Maneuver::Right: case Maneuver::SlightRight: case Maneuver::SharpRight: case Maneuver::KeepRight: case Maneuver::ExitRight:
      return 1;
    case Maneuver::Roundabout: case Maneuver::MiniRoundabout:
      return s.roundaboutExit == 1 ? -1 : s.turnDeg > 60.0 ? 1 : 0;
    default: return 0;
  }
}

std::string join(const std::vector<std::string>& v) {
  std::string s;
  for (size_t i = 0; i < v.size(); ++i) s += (i ? "|" : "") + v[i];
  return s;
}

// The same lanes for a driver: a slight right arrow and a right arrow are one marking to argue about.
std::string plainLanes(const std::vector<std::string>& lanes) {
  std::vector<std::string> out;
  for (const std::string& lane : lanes) {
    std::vector<std::string> arrows;
    for (size_t at = 0; at <= lane.size();) {
      const size_t end = std::min(lane.find(';', at), lane.size());
      std::string a = lane.substr(at, end - at);
      for (const char* p : {"slight_", "sharp_"})
        if (a.rfind(p, 0) == 0) a = a.substr(std::string(p).size());
      arrows.push_back(a);
      at = end + 1;
    }
    std::sort(arrows.begin(), arrows.end());
    arrows.erase(std::unique(arrows.begin(), arrows.end()), arrows.end());
    std::string s;
    for (const auto& a : arrows) s += (s.empty() ? "" : ";") + a;
    out.push_back(s);
  }
  return join(out);
}

// Whether a road leaves the route from `fromM` to just before `toM`, or could be taken for leaving it there.
bool junctionBetween(const Route& route, const Guidance& g, double fromM, double toM) {
  const auto in = [&](const auto& ways) {
    return std::any_of(ways.begin(), ways.end(), [&](const auto& at) {
      const double m = at.first >= 0 && static_cast<size_t>(at.first) < g.pointAtM.size() ? g.pointAtM[static_cast<size_t>(at.first)] : -1.0;
      return !at.second.empty() && m > fromM && m < toM;
    });
  };
  return in(route.exits) || in(route.barred);
}

bool fork(const Step& s) {
  return s.type == Maneuver::ExitLeft || s.type == Maneuver::ExitRight || s.type == Maneuver::KeepLeft || s.type == Maneuver::KeepRight;
}

// The provider's lanes for a step, with the ones to use by its arrows. It follows a road of its own near ours: where that road stays on and
// ours leaves, or parts from it a little sooner or later, the lanes it says to follow are the wrong ones, and its arrows are still what is
// painted. Empty when they cannot be for this step.
LaneHint byArrows(const LaneHint& h, const Step& s) {
  const bool exit = s.type == Maneuver::ExitLeft || s.type == Maneuver::ExitRight, turn = s.type == Maneuver::Left || s.type == Maneuver::Right || s.type == Maneuver::SharpLeft || s.type == Maneuver::SharpRight;
  if (!exit && !turn && !(fork(s) && s.branches.size() < 3)) return h;
  const int dir = laneDir(s);
  const char* side = dir < 0 ? "left" : "right";
  const auto there = [&](const std::string& a) { return a.find(side) != std::string::npos; };
  bool lit = false, unlit = false;
  for (size_t k = 0; k < h.use.size(); ++k) {
    const std::string& way = h.use[k] && k < h.follow.size() && !h.follow[k].empty() ? h.follow[k] : h.arrows[k];
    if (h.use[k]) lit |= there(way);
    unlit |= there(h.arrows[k]);
  }
  if (lit) return h;
  if (unlit) return lanesFor(join(h.arrows), dir);
  // No arrow says anything of it. A way out is always on its own side of the road.
  return exit && !(dir < 0 ? h.use.front() : h.use.back()) ? LaneHint{} : h;
}

// How many lanes are lit from the outside of the road inwards, on the side of a way off. (Nobody else drives in a bus lane.)
int litFromOutside(const LaneHint& h, bool left) {
  const int n = static_cast<int>(h.use.size());
  int lit = 0;
  for (int k = 0; k < n; ++k) {
    const size_t at = static_cast<size_t>(left ? k : n - 1 - k);
    if (at < h.arrows.size() && h.arrows[at] == "bus" && lit == 0) continue;
    if (!h.use[at]) break;
    ++lit;
  }
  return lit;
}

// Whoever says it: a way off is left for from the outermost lane. Lanes that leave it dark are not about this one, and ours stay.
LaneHint fitted(const LaneHint& h, const Step& s) {
  LaneHint x = byArrows(h, s);
  const bool left = s.type == Maneuver::ExitLeft;
  if ((left || s.type == Maneuver::ExitRight) && !x.use.empty() && litFromOutside(x, left) == 0) return {};
  return x;
}

// Another's lanes in the place of ours, from where its stretch begins; before that the road has the lanes that it had.
void restage(std::vector<LaneStage>& stages, const LaneHint& h, double fromM) {
  if (stages.empty()) return;
  const double first = stages.front().fromM;
  std::erase_if(stages, [&](const LaneStage& x) { return x.fromM >= fromM - 1.0 || x.lanes.arrows.size() > h.arrows.size(); });
  stages.push_back({stages.empty() ? first : fromM, h});
}

size_t pieceAt(const Guidance& g, double m) {
  const auto it = std::upper_bound(g.pointAtM.begin(), g.pointAtM.end(), m);
  const auto i = static_cast<std::ptrdiff_t>(it - g.pointAtM.begin()) - 1;
  return static_cast<size_t>(std::clamp<std::ptrdiff_t>(i, 0, static_cast<std::ptrdiff_t>(g.pieces.size()) - 1));
}

LatLon pointAt(const Route& r, const Guidance& g, double m) {
  const size_t i = pieceAt(g, m);
  const double len = g.pointAtM[i + 1] - g.pointAtM[i];
  const double f = len > 0 ? std::clamp((m - g.pointAtM[i]) / len, 0.0, 1.0) : 0.0;
  return {r.points[i].lat + (r.points[i + 1].lat - r.points[i].lat) * f, r.points[i].lon + (r.points[i + 1].lon - r.points[i].lon) * f};
}

Difference place(const Route& r, const Guidance& g, double from, double to) {
  Difference d;
  d.fromM = from;
  d.toM = to;
  d.points.push_back(pointAt(r, g, from));
  for (size_t i = 0; i < g.pointAtM.size(); ++i)
    if (g.pointAtM[i] > from + 0.5 && g.pointAtM[i] < to - 0.5) d.points.push_back(r.points[i]);
  d.points.push_back(pointAt(r, g, to));
  const size_t k = pieceAt(g, (from + to) / 2);
  d.headingDeg = bearingDeg(r.points[k], r.points[k + 1]);
  d.road = g.pieces[k].name.empty() ? g.pieces[k].ref : g.pieces[k].name;
  d.way = r.ways[k];
  d.oneWay = g.pieces[k].oneWay;
  return d;
}

}  // namespace

int ukLimitMph(double kmh) {
  if (!(kmh > 0)) return 0;
  const double mph = kmh / 1.609344;
  const long near = std::lround(mph / 5.0) * 5;
  // 30 mph comes as 48 km/h (29.8 mph), sometimes as a round 50 (31.1).
  return near >= 5 && near <= 70 && std::fabs(mph - static_cast<double>(near)) <= 1.3 ? static_cast<int>(near) : 0;
}

std::string laneArrow(const std::string& d) {
  if (d == "STRAIGHT") return "through";
  if (d == "LEFT_U_TURN" || d == "RIGHT_U_TURN") return "reverse";
  for (const char* k : {"LEFT", "SLIGHT_LEFT", "SHARP_LEFT", "RIGHT", "SLIGHT_RIGHT", "SHARP_RIGHT"})
    if (d == k) {
      std::string s = d;
      for (char& c : s) c = c == '_' ? '_' : static_cast<char>(c - 'A' + 'a');
      return s;
    }
  return "";
}

Difference limitStretch(const Route& route, const Guidance& g, double alongM) {
  const size_t here = pieceAt(g, alongM);
  auto same = [&](size_t i) {
    const RoadPiece &a = g.pieces[here], &b = g.pieces[i];
    return a.speedLimitMph == b.speedLimitMph && a.name == b.name && a.ref == b.ref && std::fabs(g.pointAtM[i] - alongM) < 3000.0;
  };
  size_t first = here, last = here;
  while (first > 0 && same(first - 1)) --first;
  while (last + 1 < g.pieces.size() && same(last + 1)) ++last;
  Difference d = place(route, g, g.pointAtM[first], g.pointAtM[last + 1]);
  d.mapMph = g.pieces[here].speedLimitMph;
  return d;
}

void useAnswers(const Route& route, Guidance& g, const std::vector<Answer>& answers) {
  if (answers.empty() || route.points.size() < 2) return;
  const LineOnRoute on(route.points);
  for (const Answer& a : answers) {
    for (const bool back : {false, true}) {
      if (back && (!a.bothWays || a.kind == Difference::Kind::Lanes)) continue;
      auto line = a.points;
      if (back) std::reverse(line.begin(), line.end());
      double from = 0, to = 0;
      if (!on.lay(line, &from, &to)) continue;
      if (a.kind == Difference::Kind::Limit) {
        for (size_t i = 0; i < g.pieces.size(); ++i) {
          const double mid = (g.pointAtM[i] + g.pointAtM[i + 1]) / 2;
          if (mid < from || mid > to) continue;
          g.pieces[i].speedLimitMph = a.mph;
          g.pieces[i].answered = true;
        }
      } else {
        for (Step& s : g.steps) {
          if (s.type == Maneuver::Arrive || s.atM < to - 15.0 || s.atM > to + 15.0) continue;
          s.lanes = lanesFor(a.lanes, laneDir(s));
          s.lanesAnswered = true;
        }
      }
    }
  }
}

std::vector<Difference> useProvider(const Route& route, Guidance& g, const std::vector<LimitStretch>& limits,
                                    const std::vector<LaneStretch>& lanes) {
  std::vector<Difference> out;
  if (route.points.size() < 2 || g.pieces.empty()) return out;

  // Limits: piece by piece. Neighbouring pieces that differ the same way are one difference.
  auto sorted = limits;
  std::sort(sorted.begin(), sorted.end(), [](const auto& a, const auto& b) { return a.fromM < b.fromM; });
  double from = 0, to = -1;
  int ours = 0, theirs = 0;
  int64_t way = 0;
  auto finish = [&] {
    // The two maps rarely change a limit at the very same spot: a short one is just that.
    const double least = ours > 0 ? 150.0 : 400.0;
    if (theirs > 0 && to - from >= least) {
      Difference d = place(route, g, from + 20.0, to - 20.0);
      d.mapMph = ours;
      d.theirMph = theirs;
      d.rank = ours > 0 ? 0 : 2;
      out.push_back(std::move(d));
    }
    theirs = 0;
  };
  size_t k = 0;
  for (size_t i = 0; i < g.pieces.size(); ++i) {
    const double mid = (g.pointAtM[i] + g.pointAtM[i + 1]) / 2;
    while (k < sorted.size() && sorted[k].toM < mid) ++k;
    const int now = k < sorted.size() && sorted[k].fromM <= mid ? sorted[k].mph : 0;
    RoadPiece& p = g.pieces[i];
    const bool differs = now > 0 && !p.answered && now != p.speedLimitMph;
    const std::string& name = p.name.empty() ? p.ref : p.name;
    const bool same = differs && theirs == now && ours == p.speedLimitMph &&
                      (route.ways[i] == way || name == (g.pieces[i - 1].name.empty() ? g.pieces[i - 1].ref : g.pieces[i - 1].name));
    if (!same) finish();
    if (differs) {
      if (!same) {
        from = g.pointAtM[i];
        ours = p.speedLimitMph;
        theirs = now;
      }
      way = route.ways[i];
      to = g.pointAtM[i + 1];
    }
  }
  finish();
  // Only now, so a difference is measured against the map as it was.
  k = 0;
  for (size_t i = 0; i < g.pieces.size(); ++i) {
    const double mid = (g.pointAtM[i] + g.pointAtM[i + 1]) / 2;
    while (k < sorted.size() && sorted[k].toM < mid) ++k;
    if (k < sorted.size() && sorted[k].fromM <= mid && sorted[k].mph > 0 && !g.pieces[i].answered) g.pieces[i].speedLimitMph = sorted[k].mph;
  }

  // Lanes: the provider's last stretch before each step.
  const auto belongs = [&](const LaneStretch& l, const Step& s) {
    return fork(s) && l.toM < s.atM && s.atM - l.toM < 600.0 && !junctionBetween(route, g, l.toM - 60.0, s.atM - 5.0);
  };
  for (Step& s : g.steps) {
    if (s.type == Maneuver::Depart || s.type == Maneuver::Arrive || s.lanesAnswered) continue;
    const LaneStretch* best = nullptr;
    for (const auto& l : lanes)
      if (l.toM > s.atM - 60.0 && l.toM < s.atM + 25.0 && (!best || std::fabs(l.toM - s.atM) < std::fabs(best->toM - s.atM))) best = &l;
    // On a fast road it often ends its lanes where the paint parts, well before the roads do on our map. With no other road between, they are for this.
    if (!best && fork(s))
      for (const auto& l : lanes)
        if (belongs(l, s) && (!best || l.toM > best->toM)) best = &l;
    if (!best) continue;
    const LaneHint h = fitted(best->lanes, s);
    if (h.use.empty()) continue;
    const auto wanted = std::count(h.use.begin(), h.use.end(), true);
    // As with our own: an unmarked lane, or no lane to choose, shows nothing.
    if (h.arrows.size() < 2 || h.use.size() != h.arrows.size() || wanted == 0 || wanted == static_cast<std::ptrdiff_t>(h.use.size()) ||
        std::any_of(h.arrows.begin(), h.arrows.end(), [](const std::string& a) { return a.empty(); }))
      continue;
    const std::vector<std::string> mapped = s.lanes.usual ? std::vector<std::string>{} : s.lanes.arrows;  // a rule is not what the map says
    if (plainLanes(mapped) != plainLanes(h.arrows)) {
      Difference d = place(route, g, std::max(0.0, s.atM - 60.0), s.atM);
      d.kind = Difference::Kind::Lanes;
      d.mapLanes = join(mapped);
      d.theirLanes = join(h.arrows);
      d.rank = mapped.empty() ? 3 : 1;
      out.push_back(std::move(d));
    }
    // Both know the lanes of a way off, and one of them has more of them leading there: the ones that both have are the ones to be in.
    const bool left = s.type == Maneuver::ExitLeft;
    int sure = 0;
    if ((left || s.type == Maneuver::ExitRight) && !mapped.empty()) sure = std::min(litFromOutside(s.lanes, left), litFromOutside(h, left));
    s.lanes = h;
    if (sure > 0 && sure < litFromOutside(h, left)) {
      const size_t n = s.lanes.use.size();
      s.lanes.best.assign(n, false);
      for (size_t k = 0, more = static_cast<size_t>(sure); k < n && more > 0; ++k)
        if (const size_t at = left ? k : n - 1 - k; s.lanes.use[at]) s.lanes.best[at] = true, --more;
    }
    if (s.lanes.follow.size() != h.arrows.size()) followArrows(s.lanes, s.turnDeg);
    restage(s.stages, s.lanes, best->fromM);
  }
  // Its lanes on the roundabouts themselves, at the ways out: what stays on it and what leaves, as with our own.
  for (const Step& s : g.steps) {
    if (s.type != Maneuver::Roundabout || s.leaveAtM - s.atM < 20.0) continue;
    for (const auto& l : lanes) {
      if (l.toM <= s.atM + 10.0 || l.toM > s.leaveAtM + 15.0) continue;
      const bool leaving = std::fabs(l.toM - s.leaveAtM) <= 15.0;
      double at = s.leaveAtM;
      if (!leaving) {
        const auto near = std::min_element(s.roundaboutExitsAtM.begin(), s.roundaboutExitsAtM.end(), [&](double a, double b) { return std::fabs(a - l.toM) < std::fabs(b - l.toM); });
        if (near == s.roundaboutExitsAtM.end() || std::fabs(*near - l.toM) > 15.0) continue;
        at = *near;
      }
      const auto& use = l.lanes.use;
      if (use.size() < 2 || l.lanes.arrows.size() != use.size()) continue;
      // The way out is on the left: those that leave are the left ones, with no exception.
      const auto split = std::find(use.begin(), use.end(), !leaving);
      if (split == use.begin() || split == use.end() || std::find(split, use.end(), leaving) != use.end()) continue;
      if (std::any_of(g.passes.begin(), g.passes.end(), [&](const LanePass& p) { return p.ring > 0 && std::fabs(p.atM - at) < 12.0; })) continue;  // ours is there
      LanePass r;
      r.lanes = l.lanes;
      if (r.lanes.follow.size() != use.size()) followArrows(r.lanes, leaving ? -45.0 : 0.0);
      r.atM = at;
      r.point = static_cast<int>(pieceAt(g, at)) + 1;
      r.ring = leaving ? 2 : 1;
      r.fromM = std::max(s.atM + 1.0, at - 150.0);
      g.passes.insert(std::upper_bound(g.passes.begin(), g.passes.end(), r, [](const LanePass& a, const LanePass& b) { return a.atM < b.atM; }), r);
    }
  }
  // Its lanes at junctions the route only goes through.
  for (const auto& l : lanes) {
    const LaneHint& h = l.lanes;
    const auto wanted = std::count(h.use.begin(), h.use.end(), true);
    if (h.arrows.size() < 2 || h.use.size() != h.arrows.size() || wanted == 0 || wanted == static_cast<std::ptrdiff_t>(h.use.size()) ||
        std::any_of(h.arrows.begin(), h.arrows.end(), [](const std::string& a) { return a.empty(); }) ||
        std::any_of(g.steps.begin(), g.steps.end(), [&](const Step& s) { return std::fabs(s.atM - l.toM) < 100.0 || belongs(l, s) || (s.type == Maneuver::Roundabout && l.toM > s.atM && l.toM < s.leaveAtM + 20.0); }))
      continue;
    LanePass p;
    p.atM = l.toM;
    p.point = static_cast<int>(pieceAt(g, l.toM));
    const auto known = std::find_if(g.passes.begin(), g.passes.end(), [&](const LanePass& x) { return std::fabs(x.atM - l.toM) < 60.0; });
    if (known != g.passes.end()) p = *known;
    p.lanes = h;
    if (p.lanes.follow.size() != h.arrows.size()) followArrows(p.lanes, 0.0);
    restage(p.stages, p.lanes, l.fromM);
    if (known != g.passes.end()) *known = p;
    else g.passes.insert(std::upper_bound(g.passes.begin(), g.passes.end(), p, [](const LanePass& a, const LanePass& b) { return a.atM < b.atM; }), p);
  }
  // And on the road itself: it says where they begin and end. Only those that are shown at a step or a pass.
  const auto onRoad = [&](const LaneHint& shown, double atM) {
    for (const auto& l : lanes) {
      if (l.lanes.arrows != shown.arrows || l.lanes.use != shown.use || l.toM < atM - 60.0 || l.toM > atM + 25.0) continue;
      LaneDeck d;
      d.toM = std::min(l.toM, atM);
      d.fromM = std::max({0.0, l.fromM, d.toM - 140.0});
      if (d.toM - d.fromM < 24.0) return;
      d.lanes = shown;
      d.twoWay = !g.pieces[pieceAt(g, (d.fromM + d.toM) / 2)].oneWay;
      g.decks.erase(std::remove_if(g.decks.begin(), g.decks.end(), [&](const LaneDeck& x) { return x.toM > d.fromM - 5 && x.fromM < d.toM + 5; }), g.decks.end());
      g.decks.push_back(std::move(d));
      return;
    }
  };
  for (const Step& s : g.steps)
    if (!s.lanes.arrows.empty() && !s.lanesAnswered) onRoad(s.lanes, s.atM);
  for (const LanePass& x : g.passes) onRoad(x.lanes, x.atM);
  std::sort(g.decks.begin(), g.decks.end(), [](const LaneDeck& a, const LaneDeck& b) { return a.toM < b.toM; });
  std::sort(out.begin(), out.end(), [](const auto& a, const auto& b) { return a.toM < b.toM; });
  planRings(g);
  return out;
}

namespace {
// "A62", "M6 Toll" and "A1(M)" as they are on signs, without what the maps write differently; "" when it is no road number.
std::string roadNumber(std::string s) {
  if (const size_t semi = s.find(';'); semi != std::string::npos) s.resize(semi);
  std::string out;
  for (const char c : s) {
    if (c == ' ') continue;
    out += static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
  }
  if (out.size() < 2 || out.size() > 9 || (out[0] != 'A' && out[0] != 'B' && out[0] != 'M') || !std::isdigit(static_cast<unsigned char>(out[1]))) return "";
  return out;
}
}  // namespace

std::vector<Difference> roadDifferences(const Route& route, const Guidance& g, const RoutingCore& core, const std::vector<FactStretch>& facts,
                                        bool toll, bool unpaved, bool numbers) {
  std::vector<Difference> out;
  if (route.points.size() < 2 || g.pieces.empty()) return out;
  std::vector<int64_t> ways = route.ways;
  std::sort(ways.begin(), ways.end());
  ways.erase(std::unique(ways.begin(), ways.end()), ways.end());
  std::unordered_map<int64_t, int> flags;  // as in RoutingCore: 2 toll, 8 unpaved
  core.piecesOf(ways, [&](int32_t piece, int64_t way) {
    RoutingCore::SegmentInfo s;
    if (!flags.count(way) && core.segment(piece, &s)) flags[way] = s.avoid;
  });
  const auto says = [&](FactStretch::Kind k, double m) -> const FactStretch* {
    for (const FactStretch& f : facts)
      if (f.kind == k && f.fromM <= m && m <= f.toM) return &f;
    return nullptr;
  };
  // One kind at a time: neighbouring pieces that differ the same way are one difference.
  const auto look = [&](Difference::Kind kind, double leastM, int rank, const auto& both) {
    double from = 0, to = -1;
    std::string ours, theirs;
    const auto finish = [&] {
      if (to - from >= leastM) {
        Difference d = place(route, g, from + 20.0, to - 20.0);
        d.kind = kind;
        d.mapSays = ours;
        d.theirSays = theirs;
        d.rank = rank;
        out.push_back(std::move(d));
      }
      from = 0, to = -1;
    };
    for (size_t i = 0; i < g.pieces.size(); ++i) {
      const double mid = (g.pointAtM[i] + g.pointAtM[i + 1]) / 2;
      std::string a, b;
      const bool differs = says(FactStretch::Kind::Covered, mid) && both(i, mid, &a, &b) && a != b;
      if (!differs || to < 0 || a != ours || b != theirs) finish();
      if (!differs) continue;
      if (to < 0) from = g.pointAtM[i], ours = a, theirs = b;
      to = g.pointAtM[i + 1];
    }
    finish();
  };
  const auto flag = [&](int bit, FactStretch::Kind k, const char* yes, const char* no) {
    return [&, bit, k, yes, no](size_t i, double mid, std::string* a, std::string* b) {
      const auto f = flags.find(route.ways[i]);
      if (f == flags.end()) return false;
      *a = f->second & bit ? yes : no;
      *b = says(k, mid) ? yes : no;
      return true;
    };
  };
  // Where one of them begins a stretch a little sooner than the other is no news.
  if (toll) look(Difference::Kind::Toll, 200.0, 1, flag(2, FactStretch::Kind::Toll, "Toll road", "No toll"));
  if (unpaved) look(Difference::Kind::Unpaved, 150.0, 2, flag(8, FactStretch::Kind::Unpaved, "Unpaved road", "Paved road"));
  if (numbers)
    look(Difference::Kind::Number, 400.0, 3, [&](size_t i, double mid, std::string* a, std::string* b) {
      const FactStretch* f = says(FactStretch::Kind::Number, mid);
      if (!f) return false;  // it may only have no picture for it
      *a = roadNumber(g.pieces[i].ref);
      *b = roadNumber(f->value);
      if (b->empty()) return false;
      if (a->empty()) *a = "No number";
      return true;
    });
  return out;
}

}  // namespace dm
