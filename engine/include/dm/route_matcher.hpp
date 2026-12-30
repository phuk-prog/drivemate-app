#pragma once
// Route matcher: places the car on the planned route, carries it along the
// route through tunnels, and decides, quickly but without false alarms, when
// the driver has left the route.

#include <vector>

#include "dm/blind_tracker.hpp"
#include "dm/geo.hpp"
#include "dm/gps_filter.hpp"

namespace dm {

// A route's shape as a polyline, with distance along it.
class RouteLine {
 public:
  explicit RouteLine(std::vector<LatLon> points);

  double lengthM() const { return along_.empty() ? 0.0 : along_.back(); }
  size_t segmentCount() const { return pts_.size() < 2 ? 0 : pts_.size() - 1; }
  const std::vector<LatLon>& points() const { return pts_; }
  const std::vector<double>& along() const { return along_; }

  LatLon pointAt(double alongM) const;
  double bearingAt(double alongM) const;
  double segmentBearing(size_t i) const { return bearing_[i]; }

  // First segment whose end is at or past alongM.
  size_t segmentAt(double alongM) const;

 private:
  std::vector<LatLon> pts_;
  std::vector<double> along_;
  std::vector<double> bearing_;
};

struct RouteMatch {
  double t = 0.0;
  double alongM = 0.0;       // progress along the route
  double remainingM = 0.0;
  LatLon snapped;            // the car's place on the route (what the map shows)
  double offsetM = 0.0;      // estimate's distance from the route
  double headingDiffDeg = 0.0;
  bool onRoute = true;
  bool leftRoute = false;    // true once, on the update where the car is judged off route
  bool coasting = false;     // placed by dead reckoning along the route
  const char* why = "";   // what showed that it left
  bool goingBack = false;    // with leftRoute: on its line, but driving back along it
  bool sameWay = false;      // with leftRoute: only to one side of the route, still heading its way
};

struct RouteMatcherConfig {
  double turnOffMinM = 20.0;     // off route if this far away and heading the wrong way...
  double turnOffAccFactor = 1.5; // ...scaled up for poor accuracy
  double turnOffHeadingDeg = 35.0;
  int turnOffFixes = 2;          // for this many fixes in a row
  int backFixes = 4;             // off route after this many fixes driving back along it
  double driftOffMinM = 35.0;    // off route if this far away whatever the heading...
  double driftOffAccFactor = 2.5;
  int driftOffFixes = 3;         // for this many fixes in a row
  double steadyOffMinM = 18.0;   // off route if steadily this far away (a slip road alongside)...
  double steadyOffAccFactor = 3.0;
  int steadyOffFixes = 5;        // for this many fixes in a row
  double poorAccuracyM = 10.0;   // worse than this: three times as many fixes before a turn-off is believed
  double usualSpreadMps = 4.0;   // how far a car's speed may be from "as before, and as the road goes" without GPS
  double sensedDoubt = 2.0;      // and by how many times its doubt a felt speed must differ to count for half
  double headingMinSpeed = 2.0;  // m/s; below this heading means little
};

class RouteMatcher {
 public:
  explicit RouteMatcher(const RouteLine& route, RouteMatcherConfig cfg = {});

  RouteMatch update(const GpsEstimate& est);
  const RouteMatch& last() const { return last_; }

  // The seconds a usual drive takes to each point (one per route point given): without GPS the
  // car is carried on at the speed it had, faster and slower where the road usually is.
  void setTiming(const std::vector<double>& atM, const std::vector<double>& elapsedS);
  // Do not go past this without GPS (metres along the route).
  void holdAt(double alongM) { holdM_ = alongM; }
  // The last update judged the car off the route; the caller knows better (nothing else it could be on).
  // A new route made while there is no GPS: the car's place is still the guess it has been since `sinceT`.
  void startBlind(double sinceT) { blindFrom_ = sinceT; }
  RouteMatch stay();
  // How long there has been no GPS, seconds; 0 with it.
  double blindS() const { return last_.coasting ? last_.t - blindSince_ : 0.0; }

 private:
  struct Candidate {
    size_t seg = 0;
    double alongM = 0.0;
    double offsetM = 0.0;
    double headingDiff = 0.0;
    double cost = 1e300;
    LatLon point;
  };
  Candidate best(const GpsEstimate& est, double fromM, double toM, double predictedM) const;

  const RouteLine& route_;
  RouteMatcherConfig cfg_;
  RouteMatch last_;
  double blindFrom_ = -1.0;
  bool started_ = false;
  int turnCount_ = 0;
  int driftCount_ = 0;
  int backCount_ = 0;
  double backFromM_ = 0.0;
  int steadyCount_ = 0;
  Candidate cand_;
  double timeAt(double alongM) const;
  double placeAt(double elapsedS) const;
  std::vector<double> timeM_, timeS_;
  double holdM_ = 1e18;
  double blindSince_ = 0.0, blindFromM_ = 0.0, blindAccuracyM_ = 5.0, blindRate_ = 1.0;
  double sensed_ = kNoValue;  // the speed the phone felt at the last update without GPS
  BlindTracker blind_;      // by the bends the phone felt, where it can feel them
  int regained_ = 0;        // fixes since the GPS came back
  double nowSpeed_ = 0.0;  // the same over 2 s
  double avgSpeed_ = 0.0;  // smoothed over ~8 s, used to coast through tunnels
};

}  // namespace dm
