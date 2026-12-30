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
  double arriveAtM = -1;    // where the drive ends along the route, or -1
  int limitMph = 0;         // the road's speed limit, 0 when not known: says what kind of road it is, also in a queue
};

// What the camera is doing, one thing at a time. Which wins when several hold: the driver's own hand, then the whole route when it is
// asked for, then the end of the drive, then the next junction, then the open road.
enum class CameraMode {
  Idle,      // looking around on Home
  Preview,   // the routes to choose from
  Overview,  // the whole route, during a drive
  Cruise,    // following the car, with a route or without
  Junction,  // held on the next turn until it is done
  Manual,    // moved by hand
  Arrival,   // the last 150 metres
};
struct FollowPose;

// How the map lies while it follows the car, by the driver's choice: tilted or flat with the way ahead at the top, or flat with north there.
enum class FollowView { Tilted, Flat, North };
CameraMode cameraMode(bool byHand, bool wholeRoute, bool browsing, bool driving, const FollowPose& pose);

struct FollowPose {
  bool valid = false;
  LatLon pos;
  double headingDeg = 0;  // the car's
  double bearingDeg = 0;  // the view's (heading-up)
  double zoom = 17;
  double pitchDeg = 35;
  double alongM = 0;      // route progress, for greying the part driven
  double toTurnM = -1;    // to the next turn, or -1
  double nearTurn = 0;    // 0 on the open road, 1 at the turn
  bool arriving = false;  // the last 150 m
  double turnLengthM = 0; // from the turn's start to its end (round a roundabout)
};

struct FollowConfig {
  double maxPredictS = 3.5;  // move on at most this long past the last update (a fix can be a second or two old when it comes)
  double posTimeS = 0.18;    // easing time constants
  double holdM = 12;         // drawn ahead of the car by no more than this: wait there, do not run backwards
  double headingTimeS = 0.45;
  // Zoom and tilt follow a spring that never overshoots: quick to come in (settled in about 1.5 s), slower to go out (about 3 s).
  double inPerS = 4.0, outPerS = 2.0;
  double outAfterS = 3.0;    // on the open road the view goes out only once it has been wanted this long: a gap in the traffic is not a faster road
  double snapM = 250;        // jump straight there when further than this (a new fix after a tunnel)
  double turnZoomM = 300;    // start zooming in this far before a turn...
  // To try another tilt (pictures): on the open road and at turns. NaN: by speed, as above.
  double pitchDeg = std::nan(""), junctionPitchDeg = std::nan("");
};

// Zoom and tilt for a road at a speed: close and high in town, far ahead and low on fast roads. `limitMph`: 0 not known.
double zoomForSpeed(double speedMps, int limitMph = 0);
double pitchForSpeed(double speedMps, int limitMph = 0);
double closeZoom(double roadMph);  // in the immersive view

class FollowCamera {
 public:
  explicit FollowCamera(FollowConfig cfg = {}) : cfg_(cfg) {}

  // `cum`: as MapView::setRoute.
  void setRoute(const std::vector<LatLon>& points, std::vector<double> cum = {});
  // The route between two distances along it (for the turn arrow).
  std::vector<LatLon> routeSlice(double fromM, double toM) const;
  // One place on it, as the end of a metre's slice there. False when there is no route.
  bool placeOn(double alongM, LatLon* at) const;
  void update(const FollowInput& in);
  FollowPose frame(double t);
  // Freezes zoom at this level (the driver pinched), or NaN for automatic.
  void setZoomOverride(double zoom) { zoomOverride_ = zoom; }
  // Tilt of the view (eased): the driving tilts above, or flat and steady for
  // looking around.
  void setBrowse(bool on) { browse_ = on; }
  // For those whom a swooping map makes ill: one tilt all the way, and half as quick to zoom. Following the car stays as it is.
  void setCalm(bool on) { calm_ = on; }
  void setView(FollowView v) { view_ = v; }
  // Lanes to be seen in space, from here to there along the route: the view goes down low and close behind the car for them. -1: none.
  void setLanes(double fromM, double toM) { lanesFrom_ = fromM, lanesTo_ = toM; }
  // The immersive view: higher up on the open road, to see further the faster it is, and down to the road at a junction. The look is one all the way.
  void setClose(bool on) { close_ = on; }

 private:
  bool close_ = false;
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
  bool browse_ = false;
  bool calm_ = false;
  FollowView view_ = FollowView::Tilted;
  double lanesFrom_ = -1, lanesTo_ = -1;
  double zoomV_ = 0, pitchV_ = 0;  // how fast they are changing
  double cruiseZoom_ = -1, outT_ = -1;  // the open road's zoom as held, and since when a wider one is wanted
};

}  // namespace dm::map
