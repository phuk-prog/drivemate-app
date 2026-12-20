#pragma once
// Live traffic from an online provider, laid onto DriveMate's own route.
// The provider is asked for traffic along our route (its geometry follows
// ours closely but its points differ); each slow piece it reports, between
// two of its points, becomes a stretch of our route in metres.

#include <vector>

#include "dm/geo.hpp"

namespace dm {

struct TrafficPiece {
  int startPoint = 0, endPoint = 0;  // indexes into the provider's points
  int level = 1;                     // 1 slow (amber), 2 stopped or closed (dark red)
};

struct TrafficStretch {
  double fromM = 0, toM = 0;  // along our route
  int level = 1;
};

// The provider's slow pieces on our route. Points further than `maxOffM` from
// our route are dropped (the provider went another way there).
std::vector<TrafficStretch> layTraffic(const std::vector<LatLon>& ourRoute, const std::vector<LatLon>& theirPoints,
                                       const std::vector<TrafficPiece>& pieces, double maxOffM = 60);

// UK-style level from a provider's figures: closures and major delays stopped,
// the rest slow. `magnitude`: 0 unknown .. 4 indefinite (TomTom's scale).
int trafficLevel(int magnitude, double speedKmh, bool closed);

}  // namespace dm
