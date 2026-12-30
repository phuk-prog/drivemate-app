#pragma once
// Which of the roads side by side is the car on? A hidden Markov model over the road network, beside the route matcher.
//
// It keeps up to a dozen guesses: "the car is on this piece of road, having come the way it did". With each fix every guess moves on
// along the roads that lead on from it (only by legal moves, and no further than the car can have driven), and is scored by how well
// the fix and its direction fit. Each guess carries its own idea of how far the GPS is off to the side: that error changes slowly, so
// a fix 10 m to the left means little by itself, but moving 10 m to the left within a few seconds means a great deal.
//
// The best guess that has left the route against the best that is still on it says how sure it is. Being on the route is no evidence.

#include <vector>

#include "dm/gps_filter.hpp"
#include "dm/route_matcher.hpp"
#include "dm/routing_core.hpp"

namespace dm {

class RoadTracker {
 public:
  explicit RoadTracker(const RoutingCore& core) : core_(core) {}

  // A new route: the guesses stay, which of them are on the route is looked at afresh.
  void useRoute(const RouteLine* line) { line_ = line, sure_ = 0; }
  void reset() { guesses_.clear(), sure_ = 0, last_ = -1.0; }

  struct Verdict {
    bool left = false;      // the car is on another road, for sure enough
    double odds = 0.0;      // log-likelihood of the best road off the route against the best on it
    double apartM = 0.0;    // how far that road is from the route
    LatLon place;           // where on that road
    double bearingDeg = 0.0;
  };
  // `alongM`: where on the route the matcher has the car. A fix without a direction or at a crawl changes nothing.
  Verdict update(const GpsEstimate& raw, double alongM);

  size_t guesses() const { return guesses_.size(); }

 private:
  struct Guess {
    int32_t state = -1;
    double score = 0.0;
    double e = 0.0, n = 0.0;                 // how far the GPS is off by this guess (metres)
    double ee = 0.0, en = 0.0, nn = 0.0;     // how unsure that is
    double fit = 1.0;                        // how well the last fixes fitted (1 is as expected)
    bool off = false;                        // this road is not the route's
    double apartM = 0.0;                     // from the route's line
    RoutingCore::OnPiece at;
  };
  void begin(const GpsEstimate& raw);
  void place(Guess& g, double alongM) const;

  const RoutingCore& core_;
  const RouteLine* line_ = nullptr;
  std::vector<Guess> guesses_;
  double last_ = -1.0, speed_ = -1.0, heading_ = -1.0;  // of the last fix
  int sure_ = 0;
  int32_t offState_ = -1;    // the best road off the route, and how far from it it was one place ago
  double apartWas_ = 0.0;
};

}  // namespace dm
