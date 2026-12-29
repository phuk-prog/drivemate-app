#pragma once
// Whether the car is going the wrong way along a one-way road.
//
// It is said only when it is sure. Where no road near goes the car's way, a few seconds right on a road that is one-way against it are
// enough. On a dual carriageway or a motorway the proper side is only a few car's lengths away, and a phone's GPS can slide that far: there
// the car must be plainly nearer to the wrong side for longer, and must not have been on the proper side since it last turned off a road. How it came there must have been seen, too.
// Nobody changes carriageways without a turn; a sliding GPS does. A wrong alarm on a motorway would be a danger of its own.

#include <deque>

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
  // How far the nearest road is that may only be driven the other way, and the nearest that goes the car's way.
  struct Look {
    double wrong = 1e9, right = 1e9;
    double oneWay = 1e9;    // of those that go its way, the nearest that is one-way
    bool crossing = false;  // another road goes across just here: a junction or a bridge, which says nothing
  };
  static Look look(const RoutingCore& core, LatLon p, double headingDeg);
  void forget();

  bool on_ = false;
  double lookedT_ = -1e9, saidT_ = -1e9;
  int clear_ = 0;
  // Nearer to the wrong side, since when and where, and how plainly.
  double sinceT_ = -1.0, wrongSum_ = 0.0, rightSum_ = 0.0;
  LatLon since_;
  int looks_ = 0;
  bool alone_ = true;  // no road near that goes the car's way, all this while
  // Properly along a one-way road or carriageway, and it has not turned off since.
  bool proper_ = false;
  bool entered_ = false;  // how it came on to this road has been seen: a turn, or another road before it
  int otherLooks_ = 0;
  int properLooks_ = 0, noneLooks_ = 0;
  std::deque<std::pair<double, double>> headings_;  // the last seconds: time, direction
};

}  // namespace dm
