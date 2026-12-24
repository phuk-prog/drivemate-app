#pragma once
// Follows the car smoothly between GPS updates (which come about once a
// second): every frame it moves the car on along the route at its speed, and
// eases the view's position, heading and zoom, so the map glides instead of
// jumping.

#include <cmath>
#include <vector>

#include "dm/geo.hpp"

namespace dm::map {

struct FollowInput {
  double t = 0;           // seconds (the same clock as frames)
  LatLon pos;             // the car (on the route when onRoute)
  double speedMps = 0;
  double headingDeg = 0;  // direction of travel
  bool onRoute = false;   // pos is the car's place on the route...
  double alongM = 0;      // ...this far along it
  double nextTurnAtM = -1;  // where the next turn is along the route, or -1
  double nextTurnEndM = -1; // where it is finished (a roundabout's exit), or -1 = the same place
  bool closeUp = false;     // a slip-road exit or fork on a fast road: zoom in further, like a junction view
};

struct FollowPose {
  bool valid = false;
  LatLon pos;
  double headingDeg = 0;  // the car's
  double bearingDeg = 0;  // the view's (heading-up)
  double zoom = 17;
  double pitchDeg = 25;
  double alongM = 0;      // route progress, for greying the part driven
  double toTurnM = -1;    // to the next turn, or -1
  double turnLengthM = 0; // from the turn's start to its end (round a roundabout)
};

struct FollowConfig {
  double maxPredictS = 3.5;  // move on at most this long past the last update (a fix can be a second or two old when it comes)
  double posTimeS = 0.18;    // easing time constants
  double holdM = 12;         // drawn ahead of the car by no more than this: wait there, do not run backwards
  double headingTimeS = 0.45;
  double zoomTimeS = 1.2;    // zoom easing when cruising (1.2 s in and out, see plan section 13)
  double turnTimeS = 1.2;    // zoom and tilt easing into and out of a junction
  double snapM = 250;        // jump straight there when further than this (a new fix after a tunnel)
  double turnZoomM = 300;    // start zooming in this far before a turn...
  double turnZoomMax = 1.5;  // ...by up to this many zoom levels at the turn
  double closeUpZoomMax = 1.6;  // at a fast-road exit
  double pitchDeg = 25;
  double junctionPitchDeg = 35;  // tilt up at a junction, so the turn and the car are both visible
};

// Zoom for a speed: close in town, further out on fast roads.
double zoomForSpeed(double speedMps);

class FollowCamera {
 public:
  explicit FollowCamera(FollowConfig cfg = {}) : cfg_(cfg) {}

  void setRoute(const std::vector<LatLon>& points);
  // The route between two distances along it (for the turn arrow).
  std::vector<LatLon> routeSlice(double fromM, double toM) const;
  void update(const FollowInput& in);
  FollowPose frame(double t);
  // Freezes zoom at this level (the driver pinched), or NaN for automatic.
  void setZoomOverride(double zoom) { zoomOverride_ = zoom; }
  // Tilt of the view (eased): the driving tilts above, or flat and steady for
  // looking around.
  void setBrowse(bool on) {
    cfg_.pitchDeg = on ? 20.0 : FollowConfig{}.pitchDeg;
    cfg_.junctionPitchDeg = on ? 20.0 : FollowConfig{}.junctionPitchDeg;
  }

 private:
  LatLon routeAt(double alongM, double* headingDeg) const;

  FollowConfig cfg_;
  std::vector<LatLon> route_;
  std::vector<double> cum_;
  bool have_ = false;
  FollowInput in_;
  FollowPose pose_;
  double lastT_ = 0;
  bool fresh_ = false;     // an update came since the last frame
  bool newRoute_ = false;  // the distances are along another route now
  bool wasOnRoute_ = false;
  double offLat_ = 0, offLon_ = 0, offAlong_ = 0;
  double zoomOverride_ = std::nan("");
};

}  // namespace dm::map
