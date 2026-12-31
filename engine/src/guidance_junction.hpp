#pragma once
// One place on the route where it meets another road. Its parts are in guidance_junctions.cpp and guidance_roundabouts.cpp.

#include <utility>

#include "guidance_ctx.hpp"

namespace dm::guide {

struct Junction {
  Junction(Ctx& ctx, Guidance& guidance, const TagSource& tags, const JunctionSource* source, size_t point);
  // Adds the step or the lanes to the guidance, if there is something to say. The last point of the route that belongs to it: further on
  // than where it began for a roundabout and a staggered crossroads.
  size_t look();

 private:
  // Each looks for one kind of junction. True: it was one, and that is all.
  bool roundabout();
  bool offTheRoundabout();
  bool miniRoundabout();
  bool joiningMotorway();
  bool noOtherWay();
  bool onlyBack() const;
  bool leavingFastRoad();
  bool straightOver();
  bool longCurve();
  bool followingTheRoad();
  bool fork();
  void ordinary();

  void otherWays();
  void weigh();
  bool between(double ours) const;
  void pass(const LaneHint& lanes);
  void stay(LaneHint lanes, bool exitLeft);

  Ctx& c;
  Guidance& g;
  const Route& route;
  const JunctionSource* junctions;
  const size_t n;         // points of the route
  size_t i;               // the point it is at; moves on past a roundabout
  const size_t at;        // where it began
  const Tags &in, &out;   // the road before and after
  const int choices;      // legal ways on
  const double inB;       // the bearing it is met on
  const double takenRel;  // our way against that, in degrees: left is less than 0
  const double turn;      // the same, measured over the whole bend
  const Tags* nodeTags;
  Step s;
  // From otherWays():
  std::vector<std::pair<double, const Tags*>> others;  // the other ways out, relative to the way the car is heading
  double takenFirst = 0.0;                             // the first yards of ours
  // From weigh():
  bool sameRoad = false;     // by name or number
  double round = 0.0;        // the corner measured where it is done, some way on
  bool leaves = false;       // the road goes on without us
  bool straightest = false;  // none is straighter than ours
  bool overMinor = false;    // the others are slip roads and service roads
};

}  // namespace dm::guide
