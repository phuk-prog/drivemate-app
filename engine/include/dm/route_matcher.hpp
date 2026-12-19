#pragma once
// Route matcher: places the car on the planned route, carries it along the
// route through tunnels, and decides, quickly but without false alarms, when
// the driver has left the route.

#include <vector>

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
};

struct RouteMatcherConfig {
  double turnOffMinM = 20.0;     // off route if this far away and heading the wrong way...
  double turnOffAccFactor = 1.5; // ...scaled up for poor accuracy
  double turnOffHeadingDeg = 35.0;
  int turnOffFixes = 2;          // for this many fixes in a row
  double driftOffMinM = 35.0;    // off route if this far away whatever the heading...
  double driftOffAccFactor = 2.5;
  int driftOffFixes = 3;         // for this many fixes in a row
  double steadyOffMinM = 15.0;   // off route if steadily this far away (a slip road alongside)...
  double steadyOffAccFactor = 3.0;
  int steadyOffFixes = 5;        // for this many fixes in a row
  double headingMinSpeed = 3.0;  // m/s; below this heading means little
};

class RouteMatcher {
 public:
  explicit RouteMatcher(const RouteLine& route, RouteMatcherConfig cfg = {});

  RouteMatch update(const GpsEstimate& est);
  const RouteMatch& last() const { return last_; }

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
  bool started_ = false;
  int turnCount_ = 0;
  int driftCount_ = 0;
  int steadyCount_ = 0;
  double avgSpeed_ = 0.0;  // smoothed over ~8 s, used to coast through tunnels
};

}  // namespace dm
