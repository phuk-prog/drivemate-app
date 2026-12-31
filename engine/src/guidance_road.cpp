// What the map says of the road along the route: names, limits, cameras, lights, crossings, humps.
#include "guidance_ctx.hpp"

namespace dm::guide {

namespace {

// Each stretch: its name, number, limit and kind.
void pieces(const Ctx& c, Guidance& g) {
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
}

// A few metres of road without a limit, or with another (a crossing carriageway's), between two stretches with the
// same one: a gap in the map, not a change of limit.
void mendLimits(const Ctx& c, Guidance& g) {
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
}

// Cameras, lights, crossings and humps that are points of the road itself.
void onTheRoad(const Ctx& c, const TagSource& tags, Guidance& g) {
  const Route& route = c.r;
  const size_t n = route.points.size();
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
}

// Those from the lists of things beside the road.
void besideTheRoad(const Ctx& c, const Roadside* roadside, Guidance& g) {
  const Route& route = c.r;
  const size_t n = route.points.size();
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

}  // namespace

void roadFacts(const Ctx& c, const TagSource& tags, const Roadside* roadside, Guidance& g) {
  pieces(c, g);
  mendLimits(c, g);
  onTheRoad(c, tags, g);
  if (roadside) besideTheRoad(c, roadside, g);
}

}  // namespace dm::guide
