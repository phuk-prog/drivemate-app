#pragma once
// Speed limits and lanes from an online provider (TomTom, with the driver's own
// key), shown in place of the map's, and the places where the two differ.
//
// A difference has what each of the two says, for the driver to say which is right
// after the drive (the owner's wish, 26 Dec 2026). What the provider says is only
// for that question: it goes once it is answered, and only the driver's answer stays.

#include <string>
#include <vector>

#include "dm/geo.hpp"
#include "dm/guidance.hpp"
#include "dm/routing_core.hpp"

namespace dm {

// The UK limit for a provider's km/h (48 is 30 mph); 0 when it is not one.
int ukLimitMph(double kmh);

// A lane's arrows in our words for the provider's ("SLIGHT_RIGHT" is "slight_right"); "" if unknown.
std::string laneArrow(const std::string& providerDirection);

struct LimitStretch {
  double fromM = 0, toM = 0;  // along our route
  int mph = 0;
};
struct LaneStretch {
  double fromM = 0, toM = 0;  // the last stretch before the junction
  LaneHint lanes;
};

// Something else a provider says of a stretch of our route.
struct FactStretch {
  double fromM = 0, toM = 0;
  // Covered: it has answered for this stretch, so what it does not mention is not there. Number: a road number, in `value`.
  enum class Kind { Covered, Toll, Unpaved, Number } kind = Kind::Covered;
  std::string value;
};

struct Difference {
  enum class Kind { Limit, Lanes, Toll, Unpaved, Number } kind = Kind::Limit;
  double fromM = 0, toM = 0;     // along the route it was found on
  std::vector<LatLon> points;    // the road, the way it was driven
  double headingDeg = 0;
  std::string road;              // name or number
  int64_t way = 0;               // the OpenStreetMap road in the middle of it
  bool oneWay = false;
  int mapMph = 0;                // what our map says; 0: nothing
  std::string mapLanes;          // the same, "left|through"; "": nothing
  int theirMph = 0;              // what the provider says
  std::string theirLanes;
  std::string mapSays, theirSays;  // the kinds from Toll on, in words
  // How much it matters: 0 the limits differ, 1 the lanes differ, 2 our map has no limit, 3 no lanes.
  int rank = 0;
};

// What the driver said they saw, on this phone only until it is sent.
struct Answer {
  Difference::Kind kind = Difference::Kind::Limit;
  std::vector<LatLon> points;
  bool bothWays = false;
  int mph = 0;
  std::string lanes;
};

// The stretch of the route with one limit on one road that `alongM` is on, no more than 3 km each way.
Difference limitStretch(const Route& route, const Guidance& g, double alongM);

// Puts the driver's own answers onto a route's guidance. They come before the map and the provider.
void useAnswers(const Route& route, Guidance& g, const std::vector<Answer>& answers);

// Puts the provider's limits and lanes onto a route's guidance, except where the
// driver has answered, and returns where our map said something else.
std::vector<Difference> useProvider(const Route& route, Guidance& g, const std::vector<LimitStretch>& limits,
                                    const std::vector<LaneStretch>& lanes);

// Where a provider and our map disagree about tolls, unpaved roads and road numbers. Changes nothing in the guidance. `toll`, `unpaved` and
// `numbers`: whether it was asked about them, and answered.
std::vector<Difference> roadDifferences(const Route& route, const Guidance& g, const RoutingCore& core, const std::vector<FactStretch>& facts,
                                        bool toll, bool unpaved, bool numbers);

}  // namespace dm
