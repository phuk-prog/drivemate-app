#pragma once
// The whole drive on one upright line at the edge of the screen: the start at the bottom, the destination at the top, the car in
// between, and what is still to come. Kept apart enough to be drawn as small pictures, in the order they come.

#include <vector>

#include "dm/traffic.hpp"

namespace dm {

struct RailMark {
  enum Kind { Camera = 1, Delay = 2 };
  Kind kind = Camera;
  double at = 0.0;      // where its picture goes, 0 the start to 1 the destination: moved a little where two would touch
  double fromAt = 0.0;  // where it really is
  double toAt = 0.0;    // a delay: where it ends
  int minutes = 0;      // a delay
  int count = 1;        // cameras in one place
};

struct Rail {
  double car = 0.0;
  std::vector<RailMark> marks;  // in the order they come
};

// `gap`: how far apart two pictures must be, as a share of the line. `delays`: live traffic, null when there is none; only queues that
// cost a minute or more. Those behind the car are gone. Where there is no room for all, the ones furthest off are left out.
Rail routeRail(double lengthM, double alongM, const std::vector<double>& camerasAtM, const RouteDelays* delays, double gap);

}  // namespace dm
