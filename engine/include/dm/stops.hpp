#pragma once
// The quickest order to make a list of stops in, by our own roads and times (not by straight lines: a river counts).

#include <vector>

#include "dm/routing_core.hpp"

namespace dm {

// The place of each stop in the new order (indices into `stops`). The start and the end stay where they are. Never longer than the
// order given: when nothing better is found that one comes back. For 50 stops some thousand short routes are planned.
struct StopOrder {
  std::vector<int> order;
  double wasS = 0.0, nowS = 0.0;  // driving time in the order given, and in this one
};
StopOrder bestOrder(const RoutingCore& core, LatLon from, const std::vector<LatLon>& stops, LatLon to, const RouteOptions& options);

}  // namespace dm
