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

#include "dm/bends.hpp"
#include "dm/geo.hpp"
#include "dm/roadside.hpp"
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
  std::vector<std::string> follow;  // per lane: the arrow to follow, of those painted there ("" when not to use)
  std::vector<bool> best;           // of those to use, the ones that suit the turn after this; empty: any
  bool usual = false;                // nobody knows what is painted: the lane that is always right for that side. Shown, never said
};

// The lanes that are on the road from here on: three, and a fourth only from where it opens for the exit.
struct LaneStage {
  double fromM = 0.0;  // distance from the route start
  LaneHint lanes;
};

// A road on the side a turn goes to, passed on the way to it (turn_count.hpp).
struct Opening {
  double atM = 0.0;
  bool sure = false;  // everybody would count it
};

// The lanes of a roundabout from the way in to the way out (ring_plan.cpp).
struct RingPlan {
  bool known = false;       // every place on the way has its paint, and one lane leads all the way out
  int inLane = 0, outLane = 0, most = 0;  // from the left: the lane to come in by, the one to leave by; and the most lanes there are
  bool leaveKnown = false;  // only the lanes at the way out itself, which need no plan
  LaneHint leaveLanes;
};

struct Step {
  Maneuver type = Maneuver::Continue;
  int point = 0;            // index of the route point where it happens
  double atM = 0.0;         // distance from the route start
  double turnDeg = 0.0;     // overall turn, positive = right
  int roundaboutExit = 0;   // 1-based; 0 when not a roundabout or not trusted
  std::vector<double> roundaboutExitsAtM;  // where each exit is passed, for the exit counter
  double leaveAtM = 0.0;    // where a roundabout or slip road is left
  // A way off a fast road: where its lane opens, which is what the signs and the countdown markers beside the road count to. The roads
  // themselves part later, at atM. The same as atM where the map does not know, or where a lane that was there all along leaves.
  double laneAtM = -1.0;    // -1: not a way off a fast road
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
  std::vector<LaneStage> stages;  // fast roads: the lanes as they open on the way there, the last being `lanes`; else empty
  RingPlan ring;
  bool lanesAnswered = false;  // the driver has said what is painted here
  bool atLights = false;    // a turn at traffic lights, and they are the first the driver meets there
  std::string landmark;     // passed just before the turn, and nobody can mistake it: "traffic lights", "petrol station"; never a name; "" for none
  double landmarkOffM = std::nan("");  // how far to the right of the route it is (left: below 0): its building stands out on the map; NaN: it is on the road
  double landmarkAtM = 0.0;  // where; it is said only while it is still to come
  std::vector<Opening> openings;  // before it, in order; for a slip road the exits before it
  bool countable = false;   // those are all there are, so they can be counted aloud
  std::vector<double> branches;  // chosen departure first, then alternatives, relative to approach
  bool destinationOnLeft = false;  // Arrive only
  bool destinationSideKnown = false;
  std::string text;         // the instruction as shown and spoken, e.g. "Turn left onto Bedminster Parade"
};

// What a journey time allows for (trip_time.hpp).
struct TripConditions {
  double busyness = 1.0;  // the usual delay for the time of day, against the all-day average
  double pace = 1.0;      // this driver's own times against ours, learned on the phone
  // The minute of the week at the start of the route (Monday 00:00 is 0), or below 0: then `busyness` holds all the way. A long drive
  // that sets off in the rush hour is out of it after a while, and one that sets off before it gets into it.
  double minute = -1.0;
  bool operator==(const TripConditions&) const = default;
};

// How big a road is, for how fast people drive on it.
enum class RoadKind { Minor, Main, ARoad };

// Per piece of the route (between point i and i+1): what the driver is on.
struct RoadPiece {
  std::string name, ref;
  RefStyle refStyle = RefStyle::None;
  int speedLimitMph = 0;
  int advisedMph = 0;  // a speed that is only advised (an advisory 20 zone, a tight slip road): never the limit
  bool motorway = false;
  bool averageZone = false;
  RoadKind kind = RoadKind::Minor;
  bool dual = false;  // a one-way carriageway of a fast road
  bool oneWay = false;
  bool answered = false;  // the driver has said what the limit is here (provider.hpp)
};

// A stretch before a junction whose lanes are all known, to draw them on the road (map/lane_deck.hpp): one-way, with as many lanes as there
// are arrows, and the same paint all along. Anywhere else a drawing would claim more than the map knows.
struct LaneDeck {
  double fromM = 0.0, toM = 0.0;
  LaneHint lanes;
  bool twoWay = false;  // other traffic comes on its right: only the driver's own lanes are here
};

// A junction the route goes straight through, where some lanes do not: no instruction (there is nothing to do but
// keep to the road), only the lanes on the screen. `say`: the lane people drive in leaves the road there.
struct LanePass {
  double atM = 0.0;
  int point = 0;
  LaneHint lanes;
  std::vector<LaneStage> stages;  // as on Step
  int side = 0;                   // the lanes that leave are on the left (-1) or the right (1)
  bool say = false;
  double fromM = 0.0;  // not on the screen before here: the lanes that leave have only just begun
  std::string road;  // the road carried on along: "the A34", "Coronation Road" or ""
  int ring = 0;      // on a roundabout, at one of its ways out: 1 stay on it, 2 leave here
};

// The lanes to show at `alongM`: those of the stage it is in, all of them when there are no stages, and null before the
// first: the road has other lanes there.
inline const LaneHint* lanesAt(const LaneHint& all, const std::vector<LaneStage>& stages, double alongM) {
  if (stages.empty()) return &all;
  const LaneHint* now = nullptr;
  for (const LaneStage& x : stages)
    if (x.fromM <= alongM) now = &x.lanes;
  return now;
}

// What stands on the road in the immersive map (map/scene.hpp).
struct RoadProp {
  enum Kind { Signal, Zebra, SignalCrossing } kind = Signal;
  double atM = 0;      // where the driver stops for lights, or the middle of a crossing
  double halfM = 3.2;  // from the middle of the road to its edge: by its lanes, else what is usual
  bool oneWay = false;
};

// A stretch of the route on one kind of road, for the picture of it (map/road_view.hpp).
struct RoadRun {
  double fromM = 0, toM = 0;
  int lanes = 0;  // both ways together on a two-way road; 0: not known
  int cls = 1;    // service road 0, minor 1, tertiary, secondary, primary, trunk, motorway 6
  bool oneWay = false, ring = false, link = false;
  double shiftM = 0;  // the middle of the road is so far to the right of its line on the map (OpenStreetMap's placement)
};

struct Guidance {
  std::vector<Step> steps;            // Depart first, Arrive last
  std::vector<LanePass> passes;       // in order
  std::vector<LaneDeck> decks;         // in driving order
  std::vector<double> pointAtM;       // distance from the start at each route point
  std::vector<RoadPiece> pieces;      // one per piece (points - 1)
  std::vector<double> camerasAtM;     // speed cameras on the route
  std::vector<double> signalsAtM;     // traffic lights on the route (static OSM signals)
  std::vector<double> humpsAtM;       // speed humps, cushions, tables and bumps on the route
  std::vector<double> crossingsAtM;   // pedestrian crossings on the route
  std::vector<Bend> bends;            // away from the junctions of the steps
  std::vector<Roadside::Passed> spots;  // what else to look out for, in order: not the humps, which have a list of their own
  std::vector<RoadProp> props;        // for the picture only
  std::vector<RoadRun> runs;          // the same: all of the route
  std::vector<double> gapsAtM;        // and where it turns, in the middle of a junction
  std::vector<double> averageFromM;   // where average-speed zones start (also in camerasAtM)
};

// "Use the left lane", "Use the right two lanes"; "" when there is nothing to choose.
std::string laneAdvice(const LaneHint& lanes);

// Which lanes of an approach's turn:lanes lead out of the junction at `ours` degrees (0 is straight on, right is
// positive), when the other ways out leave at `others`. Empty when the markings do not say, or any lane will do.
LaneHint lanesTo(const std::string& turnLanes, double ours, std::vector<double> others);

// Of the lanes to use, the outermost ones on that side (-1 left, +1 right): the next turn is that way.
void preferLane(LaneHint& lanes, int side, int howMany);

struct SavedSection {
  LatLon from, to;
  double start = -1, end = -1;
  void match(const Route& route, const Guidance& g);
  bool contains(double along) const { return start >= 0 && along >= start && along < end; }
};

// The average-speed section the car is in: where it starts and ends on the route, and its limit (0: unknown, or not one
// limit all the way).
struct SectionSpan {
  double start = -1, end = -1;
  int limitMph = 0;
};
// Something to see beside the road. `kind`: into the words given with it.
struct Landmark {
  int kind = 0;
  LatLon pos;
};
// "After the traffic lights" or "the level crossing", for a turn that is the first one after them and not at them.
void afterTheLights(const Route& route, Guidance& g);
// Gives each plain turn without those the landmark that the driver passes just before it, where there is one and no doubt which is meant.
void setLandmarks(const Route& route, Guidance& g, const std::vector<Landmark>& all, const std::vector<std::string>& words);

// The lane plan of each roundabout, from the lanes at the steps and passes as they are now.
void planRings(Guidance& g);

// From the road details and the zones: the whole run of road around `alongM`. start < 0: in none.
SectionSpan sectionAt(const Guidance& g, double alongM);
// The limit from `start` to `end`, 0 when it changes or is not known on a part of it.
int steadyLimitMph(const Guidance& g, double start, double end);

// The average since the start of a section. Distance is along the road and time is the GPS's own, so a gap in the signal does
// not spoil it: it is right again with the first fix after. A new route or a jump does, and then it begins anew.
struct SectionAverage {
  double startM = 0, startT = 0, previousM = 0, previousT = 0, zoneM = -1;
  bool active = false;
  bool whole = false;    // measured from the start of the section; else only from where it could begin
  bool waiting = false;  // no signal: the last figure is not up to date
  // The average in mph, 0 while there is none to give. `fix`: the place is from the GPS, not guessed.
  double sample(bool inside, double along, double time, bool fix = true, double zoneStartM = -1);
  void stop() { active = whole = waiting = false; }
};

// Only the first transition within 200 m, never across an unknown section.
int lowerLimitAhead(const Guidance& g, size_t piece, double alongM, double& distanceM, double reachM = 200.0);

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

// Which arrow of each lane to use is followed, when only the lanes are known: the one nearest the turn.
void followArrows(LaneHint& lanes, double turnDeg);

// Where the driver has to be ready for a step: where the lane for it opens, else the step itself.
inline double readyAtM(const Step& s) { return s.laneAtM >= 0.0 ? s.laneAtM : s.atM; }

// An instruction with its lanes: "Use the left lane to turn left onto Mill Road".
std::string withLanes(const std::string& instruction, const std::string& advice);

// How far ahead of a junction its lanes matter: early enough to change lane in traffic, near enough to be about this junction.
double laneRangeM(const RoadPiece& road, int speedLimitMph);

// "1st", "2nd", "3rd", "4th", ...
std::string ordinal(int n);

}  // namespace dm
