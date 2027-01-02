#pragma once
// Offline route planning on DriveMate's UK routing core (uk.dmcore, built by
// Drivemate-map/tools/routing_core/build_core.cpp).
//
// The core is a contraction hierarchy over road segments. A search visits a
// few thousand states whatever the distance. A state is one direction of one
// segment between junctions, so turn bans and the no-U-turn rule hold exactly;
// a ban that runs through connecting roads is followed in "copy" states. The
// file is memory-mapped, so only the pages a search touches are read.
//
// File (little endian): "DMCORE03" or "DMCORE04", then 9 int32 counts
// (segments, points, ways, up arcs, down arcs, grid cells, grid entries,
// cell size, copies). Format 4 then has the base lat, base lon and a flags
// int. Then, in order:
//   segment table, (segments + 1) x 20 bytes: first point, way, search ms,
//     real ms, flags (bit 0/1: open forward/back, bit 2: stored against the
//     way's order (format 4), bits 8+: avoid flags);
//   points: 16 bytes (lat e6, lon e6, node id) or 12 bytes in format 4
//     (24-bit lat and lon offsets from the base, 48-bit node id);
//   way ids (int64); copy states' base state (int32);
//   strongly connected part of each state (int32), part count, part sizes;
//   up arcs: first-arc index per state (states + 1), then arcs;
//   down arcs: the same;
//     arc = target, ms, middle state, flags: 16 bytes, or 12 in format 4
//     where (middle + 1) is the low 25 bits and the flags the top 7;
//   moves: first index per state (states + 1), then (target, ms) pairs;
//   grid: cell keys (int64, y << 32 | x), first entry per cell, segments.
// states = segments * 2 + copies. This is a port of the previous app's
// DmCoreEngine.java; the results are checked against it.

#include <cmath>
#include <cstdint>
#include <functional>
#include <memory>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include "dm/geo.hpp"
#include "dm/timed_roads.hpp"

namespace dm {

class RoutingError : public std::runtime_error {
 public:
  using std::runtime_error::runtime_error;
};

// Something live on a road, from an online provider: its line (in the direction
// of travel), and what it costs or that the road is shut.
struct LiveLine {
  std::vector<LatLon> points;
  double delayS = 0.0;
  bool closed = false;
};

// Live trouble on the core's own roads: what each road and direction costs more
// than usual. Made by RoutingCore::liveRoads, and only good for that core.
struct LiveRoads {
  std::unordered_map<int32_t, int32_t> extraMs;
  std::unordered_set<int32_t> closed;
  // What this vehicle's rules add (road_rules.hpp): counted in the choice of the way, never told as a delay.
  std::unordered_map<int32_t, int32_t> ruleMs;
  // Closed, or not for this vehicle, among the roads that are open only at times (timed_roads.hpp).
  std::unordered_set<int64_t> shutWays;
  const void* core = nullptr;
  bool empty() const { return extraMs.empty() && ruleMs.empty(); }
};

struct EnergyModel;
class Terrain;

// What the way is chosen for. The hierarchy in the map knows only times: the other two are searched road by road, among the ways that do
// not take unreasonably longer than the quickest.
// Scenic: quieter, winding and hilly roads count as shorter than they are, and motorways, fast roads and town streets as longer.
enum class RouteGoal { Quickest, Shortest, LeastFuel, Scenic };

struct RouteOptions {
  bool avoidMotorways = false;
  bool avoidTolls = false;
  bool avoidFerries = false;
  bool avoidUnpaved = false;
  double headingDeg = std::nan("");  // the way the car points: the route sets off that way if it can
  int wanted = 1;                    // the best route plus up to wanted-1 clearly different ones
  // Live trouble to allow for: the first route is then the quickest with it. A closed
  // road is only used when there is no other way.
  std::shared_ptr<const LiveRoads> live;
  int liveEffort = 1'500'000;       // roads to look at for a way round before settling for the usual one
  RouteGoal goal = RouteGoal::Quickest;
  // For the least fuel: the vehicle, and how high the ground is (null: as if it were flat).
  std::shared_ptr<const EnergyModel> energy;
  std::shared_ptr<const Terrain> terrain;
  // When the trip sets off (UTC seconds). 0: not known, and then a road that is shut at times counts as shut.
  int64_t departUtcS = 0;
};

struct RouteExit {
  int64_t way = 0;
  double bearingDeg = 0.0;  // over its first 25 m
  bool accessOnly = false;  // private or for access only: a driver sees it, but it is no way through
};

struct Route {
  std::vector<LatLon> points;
  std::vector<int64_t> nodeIds;           // one per point
  std::vector<int64_t> ways;              // one per piece between points (points - 1)
  std::vector<double> elapsedS;           // time from the start at each point
  // Other ways out at a junction, keyed by the index of the junction's point.
  std::unordered_map<int, std::vector<RouteExit>> exits;
  // Ways out that are there but banned for a car coming the way this route does (it had a slip road for them).
  // Not a choice, but at a roundabout a driver sees them and counts them.
  std::unordered_map<int, std::vector<RouteExit>> barred;
  // The same for a turn that is banned at that very place, and for a road that is shut at times. Only for counting the exits of a
  // roundabout: nothing else is said or shown about them.
  std::unordered_map<int, std::vector<RouteExit>> seen;
  // Points where another road goes straight across this one (through the middle of a roundabout).
  std::unordered_set<int> crossed;
  // Legal moves at each junction point, the one taken included.
  std::unordered_map<int, int> choices;
  double metres = 0.0;
  double seconds = 0.0;
  int settled = 0;
  double startShortM = 0.0;  // how far the route starts and stops from the places asked for
  double endShortM = 0.0;
  double liveDelayS = 0.0;   // from RouteOptions::live, not in `seconds`
  bool closed = false;       // it uses a road that is closed now
  RouteGoal goal = RouteGoal::Quickest;  // what it was chosen for
  std::vector<TimedStretch> timed;  // where it goes over roads that are open only at times
};

// Joins two legs into one route: a ends where b starts (the stop). The shared
// point is kept once. Exits and choices of b move by the join offset; the join
// point's own exits and choices are merged. Times and distances add up.
Route joinRoutes(const Route& a, const Route& b);

class RoutingCore {
 public:
  // Opens and maps the file. Throws RoutingError if it is missing or damaged.
  static std::unique_ptr<RoutingCore> open(const std::string& path);
  ~RoutingCore();
  RoutingCore(const RoutingCore&) = delete;
  RoutingCore& operator=(const RoutingCore&) = delete;

  int format() const { return format_; }
  int segmentCount() const { return segmentCount_; }

  // The best route first, then alternatives. Throws RoutingError if there is no route.
  std::vector<Route> routes(LatLon from, LatLon to, const RouteOptions& options) const;

  // The roads that are open only at times, for trips that say when they set off. Before the core is used, or not at all.
  void setTimed(std::shared_ptr<const TimedRoads> timed);
  const TimedRoads* timed() const;
  // Whether every such road of `route` still to come is open for sure, as the car gets there: `elapsedS` is the time at each
  // point, `fromPoint` where the car is, `nowUtcS` what time it is there. `lateS`: this much later, too.
  bool timedOpen(const Route& route, const std::vector<double>& elapsedS, int fromPoint, int64_t nowUtcS, double lateS = 0.0) const;

  std::shared_ptr<const LiveRoads> liveRoads(const std::vector<LiveLine>& lines) const;

  // For tests: the live search against a plain one with the same delays, in search ms; -1 = none.
  struct LiveCheck {
    int64_t quick = -1, plain = -1, usual = -1;  // usual: the ordinary route with the delays on it
    int settled = 0;
  };
  LiveCheck checkLive(LatLon from, LatLon to, const RouteOptions& options) const;

  // For tests: a trip with the roads that are open only at times, against a plain search that has them too; driving seconds, -1 = none.
  struct TimedCheck {
    double usualS = -1, quickS = -1, plainS = -1;  // usual: without them
    int through = 0;
  };
  TimedCheck checkTimed(LatLon from, LatLon to, const RouteOptions& options) const;

  // For tests: {hierarchy answer, plain search of every move, cost of the
  // unpacked states, steps that are not legal moves}, in search ms; -1 = none.
  struct Check {
    int64_t hierarchy = -1, plain = -1, unpacked = -1, wrong = 0;
  };
  Check check(LatLon from, LatLon to, const RouteOptions& options) const;

  // The nearest road a car could be driving along at `p`, heading `headingDeg`
  // (within 30 degrees, legal in that direction), no further than `maxM`.
  struct NearRoad {
    int64_t way = 0;
    double distanceM = 0.0;
  };
  bool nearestRoad(LatLon p, double headingDeg, double maxM, NearRoad* out) const;

  // One way along a piece of road (piece * 2, or + 1 against the way it is drawn), and the place on it nearest to a point.
  struct OnPiece {
    int32_t state = -1;
    LatLon foot;
    double bearingDeg = 0.0, distanceM = 1e9;
    double fromStartM = 0.0, lengthM = 0.0;
  };
  OnPiece onPiece(int32_t state, LatLon p) const;
  std::vector<OnPiece> roadsAt(LatLon p, double maxM) const;           // each way a car may drive, within maxM
  void leadsTo(int32_t state, std::vector<int32_t>& next) const;       // by legal moves; not turning round on the spot

  // For tests: a road point on a big connected network, picked from segment i.
  bool roadPoint(int64_t segment, LatLon* out) const;

  // One segment's way id, avoid flags and points (for building the search index).
  struct SegmentInfo {
    int64_t way = 0;
    int avoid = 0;
    bool connected = false;  // on the big connected network (drivable to from most of the UK)
    std::vector<LatLon> points;
    // Which ways it may be driven: from the first point to the last, and back. The points are as they were drawn, and a
    // one-way road can be drawn against its traffic.
    bool along = false, back = false;
  };
  bool segment(int32_t i, SegmentInfo* out) const;

  // For the rules beside the map. A piece of road is a segment; its directions are piece * 2 (as drawn) and piece * 2 + 1.
  int32_t pieces() const { return segmentCount_; }
  uint64_t stamp() const;        // differs between editions of the map
  const void* identity() const;  // as in LiveRoads::core
  // Every piece of the ways asked for (sorted). Goes through the whole map: once, and then keep it.
  void piecesOf(const std::vector<int64_t>& ways, const std::function<void(int32_t piece, int64_t way)>& found) const;
  std::vector<int32_t> piecesNear(const std::vector<LatLon>& line) const;  // in the cells the line goes through
  std::vector<int32_t> piecesIn(double south, double west, double north, double east) const;  // with a point in or near it
  std::pair<LatLon, LatLon> endsOf(int32_t piece) const;
  std::pair<int32_t, LatLon> pieceInfo(int32_t piece) const;  // its driving time in ms, and where it starts

 private:
  struct Impl;
  explicit RoutingCore(std::unique_ptr<Impl> impl);
  std::unique_ptr<Impl> impl_;
  int format_ = 0;
  int segmentCount_ = 0;
};

}  // namespace dm
