#pragma once
// Whether the car is going the wrong way along a one-way road.
//
// It is said only when it is sure: right on a road that is one-way against the car, no road near that goes the car's way, and so for
// some seconds and some way. A wrong alarm on a motorway would be a danger of its own.

#include "dm/gps_filter.hpp"
#include "dm/routing_core.hpp"

namespace dm {

class WrongWay {
 public:
  // One position as the receiver gave it. True while the car is taken to go the wrong way.
  bool update(const RoutingCore& core, const GpsEstimate& est);
  // Whether to say it now: at once, and again now and then while it lasts.
  bool toSay(double t);

  static constexpr const char* kSaid = "Warning. You may be going the wrong way on a one-way road";

 private:
  static bool against(const RoutingCore& core, LatLon p, double headingDeg);
  bool on_ = false;
  double lookedT_ = -1e9, sinceT_ = -1.0, saidT_ = -1e9;
  LatLon since_;
  int clear_ = 0;
};

}  // namespace dm
