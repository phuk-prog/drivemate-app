#pragma once
// A route in a line, for the route preview: the main roads it takes ("via
// M5, A38"), and how much is motorway, toll or ferry.

#include <string>
#include <vector>

#include "dm/guidance.hpp"
#include "dm/road_rules.hpp"
#include "dm/routing_core.hpp"
#include "dm/way_tags.hpp"

namespace dm {

struct RouteSummary {
  double metres = 0, seconds = 0;
  double quietSeconds = 0;  // on clear roads, for adding a live traffic delay to
  std::vector<std::string> via;  // up to 2 road numbers (or names), in driving order
  std::string firstAction;  // immediate turn to show before the driver starts
  double motorwayM = 0;
  bool toll = false, ferry = false;
  int cameras = 0;  // speed cameras and average-speed sections on it, as a drive warns of them
  int lights = 0;   // junctions and crossings with traffic lights
  int humps = 0;    // speed humps, cushions and tables
  int hard = 0;     // right turns on to or off a main road without traffic lights, and turning round
};

RouteSummary summarizeRoute(const Route& r, const TagSource& tags, const TripConditions& conditions = {}, const Vehicle& vehicle = {}, const Roadside* roadside = nullptr);

}  // namespace dm
