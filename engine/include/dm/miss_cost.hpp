#pragma once
// "Miss it: +2 min": what a missed turn costs. The way on is planned from just before the turn with the road to take shut, as a driver who
// goes past it would find it, and its time is set against the route's.

#include <memory>
#include <optional>
#include <vector>

#include "dm/geo.hpp"
#include "dm/routing_core.hpp"

namespace dm {

struct MissAsk {
  LatLon from;               // on the route, just before the turn
  double headingDeg = 0.0;   // the way the car goes there
  std::vector<LatLon> taken; // the first metres of the road to take
  int64_t takenNode = 0;     // the first point of it
  LatLon to;
  double restS = 0.0;        // by the route, from `from` to `to`
  RouteOptions options;
  std::shared_ptr<const LiveRoads> live;
};

// Seconds, 0 or more; nothing when there is no other way or it cannot be told. As long as finding a route: not where something waits for it.
std::optional<double> missCostS(const RoutingCore& core, const MissAsk& ask);

}  // namespace dm
