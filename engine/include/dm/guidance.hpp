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
  std::string junction;     // motorway junction number at a slip-road exit, e.g. "9"
  // Roundabouts: where the arms meet the ring, as clock bearings (0 = top,
  // clockwise) with the arm the car enters by at 180 (bottom). Every arm the
  // driver passes or takes, in the order met; ringExitDeg is the one taken
  // (-1 when unknown). Lets screens draw the real junction.
  std::vector<double> ringArmsDeg;
  double ringExitDeg = -1.0;
  LaneHint lanes;
  bool lanesAnswered = false;  // the driver has said what is painted here
  bool atLights = false;    // a turn at traffic lights, and they are the first the driver meets there
  std::vector<double> branches;  // chosen departure first, then alternatives, relative to approach
  bool destinationOnLeft = false;  // Arrive only
  bool destinationSideKnown = false;
  std::string text;         // the instruction as shown and spoken, e.g. "Turn left onto Bedminster Parade"
};

// What a journey time allows for (trip_time.hpp).
struct TripConditions {
  double busyness = 1.0;  // the usual delay for the time of day, against the all-day average
  double pace = 1.0;      // this driver's own times against ours, learned on the phone
  bool operator==(const TripConditions&) const = default;
};

// How big a road is, for how fast people drive on it.
enum class RoadKind { Minor, Main, ARoad };

// Per piece of the route (between point i and i+1): what the driver is on.
struct RoadPiece {
  std::string name, ref;
  RefStyle refStyle = RefStyle::None;
  int speedLimitMph = 0;
  bool motorway = false;
  bool averageZone = false;
  RoadKind kind = RoadKind::Minor;
  bool dual = false;  // a one-way carriageway of a fast road
  bool oneWay = false;
  bool answered = false;  // the driver has said what the limit is here (provider.hpp)
};

struct Guidance {
  std::vector<Step> steps;            // Depart first, Arrive last
  std::vector<double> pointAtM;       // distance from the start at each route point
  std::vector<RoadPiece> pieces;      // one per piece (points - 1)
  std::vector<double> camerasAtM;     // speed cameras on the route
  std::vector<double> signalsAtM;     // traffic lights on the route (static OSM signals)
  std::vector<double> humpsAtM;       // speed humps, cushions, tables and bumps on the route
  std::vector<double> crossingsAtM;   // pedestrian crossings on the route
  std::vector<double> averageFromM;   // where average-speed zones start (also in camerasAtM)
};

// Lane numbers run left to right in the UK.
std::string laneAdvice(const LaneHint& lanes);

struct SavedSection {
  LatLon from, to;
  double start = -1, end = -1;
  void match(const Route& route, const Guidance& g);
  bool contains(double along) const { return start >= 0 && along >= start && along < end; }
};

struct SectionAverage {
  double startM = 0, startT = 0, previousM = 0;
  bool active = false;
  double sample(bool valid, double along, double time);
};

// Only the first transition within 200 m, never across an unknown section.
int lowerLimitAhead(const Guidance& g, size_t piece, double alongM, double& distanceM);

// Motorway junction numbers, when the routing core's road details lack them
// (the map packs have them as labels). Returns "" when none is near.
class Roadside;  // speed cameras and zones not in the road details (roadside.hpp)

class JunctionSource {
 public:
  virtual ~JunctionSource() = default;
  virtual std::string junctionNear(LatLon at, double withinM) const = 0;
};

// Builds guidance for `route`. `destination` is where the driver asked to go
// (for "your destination is on the left"). Throws RoutingError if the road
// details do not match the route.
Guidance buildGuidance(const Route& route, const TagSource& tags, LatLon destination,
                       const JunctionSource* junctions = nullptr, const Roadside* roadside = nullptr);

// Which lanes of an approach's turn:lanes lead left (-1), straight on (0) or right (+1).
// Empty when the markings do not say, or every lane is fine anyway.
LaneHint lanesFor(const std::string& turnLanes, int dir);

// "1st", "2nd", "3rd", "4th", ...
std::string ordinal(int n);

}  // namespace dm
