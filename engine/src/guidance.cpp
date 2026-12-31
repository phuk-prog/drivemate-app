// Turns a route into directions: the road's facts (guidance_road.cpp), then each junction (guidance_junction.hpp), then the finish.
#include "guidance_junction.hpp"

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
  roadFacts(c, tags, roadside, g);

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

  for (size_t i = 1; i + 1 < n; ++i) i = Junction(c, g, tags, junctions, i).look();

  finish(c, g, destination);
  return g;
}

}  // namespace dm
