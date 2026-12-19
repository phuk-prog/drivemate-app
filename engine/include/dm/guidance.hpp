#pragma once
// Turn-by-turn guidance: turns a planned route and the road details into the
// steps a UK driver needs, with UK wording.
//
// Rules (from the driver's side):
//  - Only where there is a real choice. A bend with no other road, or a road
//    that just changes its name, gets no instruction.
//  - Roundabouts: one step, "take the 3rd exit", counted clockwise from the
//    exits a driver can see (legal ways out, including "access only" roads).
//    No separate "exit the roundabout" step.
//  - Motorways and dual carriageways: "take the exit towards ...", "join the M4",
//    "keep left" where the carriageway splits.
//  - Lanes: only where the map knows them for this direction of travel.

#include <string>
#include <vector>

#include "dm/geo.hpp"
#include "dm/routing_core.hpp"
#include "dm/way_tags.hpp"

namespace dm {

enum class Maneuver {
  Depart,
  Continue,
  SlightLeft,
  SlightRight,
  Left,
  Right,
  SharpLeft,
  SharpRight,
  UTurn,
  KeepLeft,
  KeepRight,
  Roundabout,      // see roundaboutExit; 0 = no trusted number, then turnDeg says which way
  MiniRoundabout,  // see turnDeg
  ExitLeft,        // leave a motorway or dual carriageway by a slip road
  ExitRight,
  Join,            // join a motorway
  Arrive,
};

// How a road number is shown: as on UK road signs.
enum class RefStyle { None, Motorway, Primary, Other };  // blue, green, white

struct LaneHint {
  std::vector<std::string> arrows;  // per lane, left to right: "left", "through;right", ...
  std::vector<bool> use;            // the lanes that lead the route's way
};

struct Step {
  Maneuver type = Maneuver::Continue;
  int point = 0;            // index of the route point where it happens
  double atM = 0.0;         // distance from the route start
  double turnDeg = 0.0;     // overall turn, positive = right
  int roundaboutExit = 0;   // 1-based; 0 when not a roundabout or not trusted
  std::vector<double> roundaboutExitsAtM;  // where each exit is passed, for the exit counter
  double leaveAtM = 0.0;    // where a roundabout or slip road is left
  std::string road;         // the road taken: name, or number if it has none
  std::string ref;          // its number, e.g. "A38"
  RefStyle refStyle = RefStyle::None;
  std::string towards;      // signposted destinations, e.g. "A429 Chippenham, Malmesbury"
  LaneHint lanes;
  bool destinationOnLeft = false;  // Arrive only
  bool destinationSideKnown = false;
  std::string text;         // the instruction as shown and spoken, e.g. "Turn left onto Bedminster Parade"
};

// Per piece of the route (between point i and i+1): what the driver is on.
struct RoadPiece {
  std::string name, ref;
  RefStyle refStyle = RefStyle::None;
  int speedLimitMph = 0;
  bool motorway = false;
};

struct Guidance {
  std::vector<Step> steps;            // Depart first, Arrive last
  std::vector<double> pointAtM;       // distance from the start at each route point
  std::vector<RoadPiece> pieces;      // one per piece (points - 1)
  std::vector<double> camerasAtM;     // speed cameras on the route
};

// Builds guidance for `route`. `destination` is where the driver asked to go
// (for "your destination is on the left"). Throws RoutingError if the road
// details do not match the route.
Guidance buildGuidance(const Route& route, const TagSource& tags, LatLon destination);

// "1st", "2nd", "3rd", "4th", ...
std::string ordinal(int n);

}  // namespace dm
