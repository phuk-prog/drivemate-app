// Lanes where no arrows are on the map: from what the signs over them say, from the map's record of which lane leads into which, and last
// from the rule every driver knows, that a way out on the left is left by the left lane.
#include "guidance_ctx.hpp"

#include <set>

namespace dm::guide {
namespace {

// "Birmingham (M6)" and "(M6)" are one place each, whatever the brackets: letters and digits only.
std::string plainPlace(const std::string& s) {
  std::string out;
  for (const char ch : s)
    if (std::isalnum(static_cast<unsigned char>(ch))) out += static_cast<char>(std::toupper(static_cast<unsigned char>(ch)));
  return out;
}

void addPlaces(const std::string& text, std::set<std::string>* to) {
  std::string part;
  const auto done = [&] {
    if (const std::string p = plainPlace(part); p.size() > 1 && p != "NONE") to->insert(p);
    part.clear();
  };
  for (const char ch : text)
    if (ch == ';' || ch == ',') done();
    else part += ch;
  done();
}

// Everything that is signed for a road, with its own number and name.
std::set<std::string> placesOf(const Ctx& c, int64_t from, int64_t way) {
  std::set<std::string> out;
  const Tags& t = c.wayTags(way);
  for (const char* key : {"destination", "destination:ref", "destination:ref:to", "destination:to", "destination:street", "ref", "name"}) addPlaces(t.get(key), &out);
  if (c.roadside)
    if (const auto* s = c.roadside->signFor(from, way)) addPlaces(s->ref, &out), addPlaces(s->places, &out);
  return out;
}

bool any(const std::set<std::string>& a, const std::set<std::string>& b) {
  return std::any_of(a.begin(), a.end(), [&](const std::string& x) { return b.count(x) > 0; });
}

// The arrow that a lane for this step has at least.
std::string arrowOf(const Step& s) {
  switch (s.type) {
    case Maneuver::ExitLeft: case Maneuver::KeepLeft: case Maneuver::SlightLeft: return "slight_left";
    case Maneuver::ExitRight: case Maneuver::KeepRight: case Maneuver::SlightRight: return "slight_right";
    case Maneuver::Left: case Maneuver::SharpLeft: return "left";
    case Maneuver::Right: case Maneuver::SharpRight: return "right";
    case Maneuver::Roundabout: return s.turnDeg < -45.0 ? "left" : s.turnDeg > 45.0 ? "right" : "through";
    default: return "through";
  }
}

// Not lanes at all when none or all of them will do.
LaneHint chosen(const std::vector<bool>& use, const std::string& arrow, const std::vector<std::string>& others) {
  LaneHint h;
  const auto n = std::count(use.begin(), use.end(), true);
  if (n == 0 || n == static_cast<long>(use.size())) return h;
  for (size_t k = 0; k < use.size(); ++k) {
    h.arrows.push_back(use[k] ? arrow : others[k]);
    h.use.push_back(use[k]);
    h.follow.push_back(use[k] ? arrow : "");
  }
  return h;
}

}  // namespace

LaneHint lanesBySigns(const Ctx& c, const Step& s) {
  if (s.point < 1) return {};
  const size_t i = static_cast<size_t>(s.point);
  // The last signs before the junction, over the very lanes that reach it.
  size_t k = i;
  std::vector<std::string> refs, places;
  const int lanes = laneCount(*c.piece[i - 1]);
  while (k-- > 0 && c.d[i] - c.d[k + 1] < 200.0) {
    const Tags& t = *c.piece[k];
    if (!isOneway(t) || laneCount(t) != lanes || (k + 1 < i && c.choicesAt(k + 1) > 1)) return {};
    places = Ctx::byLane(t.get("destination:lanes")), refs = Ctx::byLane(t.get("destination:ref:lanes"));
    if (places.size() > 1 || refs.size() > 1) break;
  }
  const size_t n = std::max(places.size(), refs.size());
  if (n < 2 || static_cast<int>(n) != lanes || (places.size() > 1 && refs.size() > 1 && places.size() != refs.size())) return {};
  const std::vector<bool> bus = c.busLanes(k, lanes);
  if (std::find(bus.begin(), bus.end(), true) != bus.end()) return {};
  // Our way out, with what is signed along the slip road and the road it comes to.
  const bool ring = s.type == Maneuver::Roundabout;
  size_t out = i;
  if (ring)
    while (out < c.piece.size() && isRoundabout(*c.piece[out])) ++out;
  if (out >= c.piece.size()) return {};
  std::set<std::string> ours = placesOf(c, c.r.ways[i - 1], c.r.ways[out]), theirs;
  for (size_t q = out + 1; q < c.piece.size() && c.d[q] - c.d[out] < 1500.0; ++q) {
    if (isRoundabout(*c.piece[q])) break;
    const std::set<std::string> more = placesOf(c, c.r.ways[q - 1], c.r.ways[q]);
    ours.insert(more.begin(), more.end());
    if (!isLink(*c.piece[q])) break;
  }
  for (size_t q = i; q <= (ring ? out : i); ++q)
    for (const RouteExit& e : c.exitsAt(q)) {
      const Tags& t = c.wayTags(e.way);
      if (isRoundabout(t) || ignorable(t)) continue;
      const std::set<std::string> more = placesOf(c, c.r.ways[i - 1], e.way);
      theirs.insert(more.begin(), more.end());
    }
  // Only what tells the two apart.
  std::set<std::string> onlyOurs, onlyTheirs;
  for (const auto& p : ours)
    if (!theirs.count(p)) onlyOurs.insert(p);
  for (const auto& p : theirs)
    if (!ours.count(p)) onlyTheirs.insert(p);
  std::vector<bool> use;
  std::vector<std::string> arrows;
  const std::string mine = arrowOf(s);
  for (size_t l = 0; l < n; ++l) {
    std::set<std::string> said;
    if (l < places.size()) addPlaces(places[l], &said);
    if (l < refs.size()) addPlaces(refs[l], &said);
    if (said.empty()) return {};  // a lane without a sign could lead anywhere
    use.push_back(any(said, onlyOurs));
    arrows.push_back("through");
  }
  LaneHint h = chosen(use, mine, arrows);
  if (h.use.empty()) return {};
  // In one block, and on the side it leaves by: signs that come out otherwise are about something else.
  const auto first = std::find(use.begin(), use.end(), true), end = std::find(first, use.end(), false);
  if (std::find(end, use.end(), true) != use.end()) return {};
  if (mine.find("left") != std::string::npos && !use.front()) return {};
  if (mine.find("right") != std::string::npos && !use.back()) return {};
  // At a roundabout the lane signed for a road is one of those for it; the 1st exit is always left by the outer one.
  if (ring && s.roundaboutExit == 1 && !use.front()) return {};
  // The lanes beside them must be signed for the other way, by a name of its own where it has one. (At a roundabout the other names are often not on the map.)
  if (!ring)
    for (size_t l = 0; l < n; ++l) {
      std::set<std::string> said;
      if (l < places.size()) addPlaces(places[l], &said);
      if (l < refs.size()) addPlaces(refs[l], &said);
      if (!use[l] && any(said, ours) && !any(said, theirs)) return {};
    }
  return h;
}

LaneHint lanesByLinks(const Ctx& c, const Step& s) {
  if (!c.roadside || s.point < 1 || s.type == Maneuver::Roundabout) return {};  // which lanes go on to it says nothing of the way out
  const size_t i = static_cast<size_t>(s.point);
  const int64_t from = c.r.ways[i - 1];
  const Roadside::Link* link = nullptr;
  for (size_t q = i; q < c.piece.size() && c.d[q] - c.d[i] < 60.0 && !link; ++q) link = c.roadside->link(from, c.r.ways[q]);
  if (!link || !isOneway(*c.piece[i - 1]) || laneCount(*c.piece[i - 1]) != link->count) return {};
  std::vector<bool> use(static_cast<size_t>(link->count), false);
  for (const int l : link->lanes)
    if (l >= 1 && l <= link->count) use[static_cast<size_t>(l) - 1] = true;
  return chosen(use, arrowOf(s), std::vector<std::string>(use.size(), "through"));
}

LaneHint usualLane(const Ctx& c, const Step& s) {
  if (s.point < 1) return {};
  const size_t i = static_cast<size_t>(s.point);
  const Tags& in = *c.piece[i - 1];
  int n = laneCount(in);
  // The last metres of a slip road are often without a number on the map: then as many as just before them, where nothing joins or leaves.
  if (n == 0 && isOneway(in) && highway(in).ends_with("_link"))
    for (size_t k = i - 1; k-- > 0 && n == 0 && c.d[i] - c.d[k + 1] < 150.0 && c.choicesAt(k + 1) <= 1 && highway(*c.piece[k]) == highway(in);) n = laneCount(*c.piece[k]);
  if (n < 2 || n > 6 || !isOneway(in) || isRoundabout(in) || !c.lanesUpTo(i).empty()) return {};
  const std::vector<bool> bus = c.busLanes(i - 1, n);
  if (std::find(bus.begin(), bus.end(), true) != bus.end()) return {};
  int side = 0;
  switch (s.type) {
    case Maneuver::ExitLeft: case Maneuver::KeepLeft: case Maneuver::Left: case Maneuver::SharpLeft: side = -1; break;
    case Maneuver::ExitRight: case Maneuver::KeepRight: case Maneuver::Right: case Maneuver::SharpRight: side = 1; break;
    // Highway Code, rule 186: the 1st exit to the left from the left lane, any exit to the right or all the way round from the right one.
    // Straight ahead goes by the signs, which the map does not have.
    case Maneuver::Roundabout: side = s.roundaboutExit == 1 && s.turnDeg < -30.0 ? -1 : s.roundaboutExit > 1 && s.turnDeg > 45.0 ? 1 : 0; break;
    default: break;
  }
  if (side == 0) return {};
  std::vector<bool> use(static_cast<size_t>(n), false);
  use[side < 0 ? 0 : static_cast<size_t>(n) - 1] = true;
  LaneHint h = chosen(use, arrowOf(s), std::vector<std::string>(static_cast<size_t>(n), "none"));
  h.usual = true;
  return h;
}

void signTowards(const Ctx& c, Step& s) {
  if (!c.roadside || s.point < 1 || !s.towards.empty()) return;
  const size_t i = static_cast<size_t>(s.point);
  size_t out = i;
  if (s.type == Maneuver::Roundabout)
    while (out < c.piece.size() && isRoundabout(*c.piece[out])) ++out;
  const Roadside::Sign* sign = nullptr;
  for (size_t q = out; q < c.piece.size() && c.d[q] - c.d[out] < 60.0 && !sign; ++q) sign = c.roadside->signFor(c.r.ways[i - 1], c.r.ways[q]);
  if (!sign) return;
  s.towards = sign->ref.empty() ? sign->places : sign->places.empty() ? sign->ref : sign->ref + " " + sign->places;
}

}  // namespace dm::guide
