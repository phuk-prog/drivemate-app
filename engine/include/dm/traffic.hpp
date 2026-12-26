#pragma once
// Live traffic from an online provider, laid onto DriveMate's own route.
// The provider is asked for traffic along our route (its geometry follows
// ours closely but its points differ); each slow piece it reports, between
// two of its points, becomes a stretch of our route in metres.

#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

#include "dm/geo.hpp"
#include "dm/routing_core.hpp"

namespace dm {

struct TrafficPiece {
  int startPoint = 0, endPoint = 0;  // indexes into the provider's points
  int level = 1;                     // 1 slow (amber), 2 stopped (dark red), 3 closed (striped)
  double delayS = 0.0;               // what it costs a driver, when the provider says
};

struct TrafficStretch {
  double fromM = 0, toM = 0;  // along our route
  int level = 1;
  double delayS = 0.0;
};

// The provider's slow pieces on our route. Points further than `maxOffM` from
// our route are dropped (the provider went another way there).
std::vector<TrafficStretch> layTraffic(const std::vector<LatLon>& ourRoute, const std::vector<LatLon>& theirPoints,
                                       const std::vector<TrafficPiece>& pieces, double maxOffM = 60);

// Live delays on a route: each queue where it is, and the rest (busy roads in general) spread over
// the road from `restFromM` on. What is behind the car no longer counts.
struct RouteDelays {
  std::vector<TrafficStretch> queues;
  double restS = 0.0, restFromM = 0.0;
  double aheadS(double alongM, double lengthM) const;
};
// `totalS`: the whole delay the provider gives. What its pieces do not explain is the rest.
RouteDelays layDelays(const std::vector<LatLon>& ourRoute, const std::vector<LatLon>& theirPoints,
                      const std::vector<TrafficPiece>& pieces, double totalS, double alongM);

// UK-style level from a provider's figures: closures closed, major
// delays stopped, the rest slow. `magnitude`: 0 unknown .. 4 indefinite (TomTom's scale).
int trafficLevel(int magnitude, double speedKmh, bool closed);

// ---- Traffic on every road around the car (the provider's vector flow tiles) ----

struct FlowLine {
  std::vector<LatLon> points;  // in the direction of travel
  int level = 1;               // 1 slow, 2 stopped, 3 closed
  bool oneSide = false;        // only this direction of a two-way road
};

// 0 when there is no problem to show. `relative`: speed now over the speed on a clear road.
int flowLevel(double relative, bool closed);

// The slow, stopped and closed roads in one tile. Free-moving roads are left
// out: a road is only coloured when something is wrong. Throws when damaged.
std::vector<FlowLine> readFlowTile(std::string bytes, int z, int x, int y);

struct TileId {
  int z = 0, x = 0, y = 0;
};
// The tiles to have for a car at `at`: about 2 to 4 miles each way.
std::vector<TileId> flowTilesAround(LatLon at);

// ---- Lines from a provider matched to our route ----

// Finds which part of the route a provider's line runs along, going the same
// way: the other carriageway, a bridge over the road and side roads do not count.
class LineOnRoute {
 public:
  explicit LineOnRoute(const std::vector<LatLon>& route);
  // Metres along the route, or false. One point: its place on the route.
  bool lay(const std::vector<LatLon>& line, double* fromM, double* toM, double maxOffM = 15.0) const;
  // How much of a line is not on the route: how different another route is.
  double offRouteM(const std::vector<LatLon>& line, double maxOffM = 15.0) const;

 private:
  struct Hit {
    double along = 0, off = 0;
  };
  bool nearest(LatLon p, double bearing, double expect, double maxOffM, Hit* out) const;
  std::vector<LatLon> route_;
  std::vector<double> cum_;
  std::unordered_map<int64_t, std::vector<int>> cells_;
};

// ---- What is causing it ----

// Most serious first: the order they are kept in when several overlap.
enum class IncidentKind { None, Closed, Crash, BrokenDown, LaneClosed, Flood, Ice, Danger, Fog, Roadworks, Queue };

// TomTom's iconCategory; None for what a driver does not need to hear about (rain, wind, unknown).
IncidentKind incidentKind(int category);

struct Incident {
  std::vector<LatLon> points;
  int category = 0;
  double delayS = 0;
};

struct RouteIncident {
  double fromM = 0, toM = 0;  // where the driver meets it (the back of its queue) and where it ends
  IncidentKind kind = IncidentKind::None;
  bool queue = false;  // there is a queue for it
  double delayS = 0;
};

// What an incident means for choosing a route: how long it holds a car up, or that
// the road is shut. Nothing for one that costs no time.
std::vector<LiveLine> liveLines(const std::vector<Incident>& incidents);

// The areas to ask a provider about for a trip: its road with 3 miles either side, in
// pieces small enough to ask for (up to 8, the start first).
struct Box {
  double south = 90, west = 180, north = -90, east = -180;
};
std::vector<Box> tripBoxes(const std::vector<LatLon>& route);

// The incidents on our route that are worth a warning, in the order they are
// met. A queue that leads to a crash (or closure, roadworks...) becomes one
// warning with its reason; roadworks and queues with little delay are dropped.
std::vector<RouteIncident> layIncidents(const std::vector<LatLon>& route, const std::vector<Incident>& incidents);

// "Crash", "Queue: crash", "Road closed", "Queue".
std::string incidentTitle(const RouteIncident& i);
// "Queue in 1 mile, because of a crash, about 5 minutes delay".
std::string incidentSpoken(const RouteIncident& i, double inM);

}  // namespace dm
