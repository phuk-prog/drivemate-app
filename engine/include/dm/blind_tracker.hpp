#pragma once
// Where the car is along its route while there is no GPS, for a phone with a gyroscope: it feels the car turn, and the route
// says where the road bends. A car that has not felt the bend yet has not come to it, however fast it was thought to go; one
// that stands in a queue feels none.
//
// Some hundreds of guesses are carried on, each with its own speed; those whose road does not turn as the phone felt it die
// out. On a straight road nothing is learnt and they stay about the usual speed, as without it.
//
// The same input gives the same answer, always: its chance numbers begin anew at each tunnel.

#include <cstdint>
#include <functional>
#include <vector>

namespace dm {

class BlindTracker {
 public:
  using At = std::function<double(double alongM)>;

  // At the last fix: the place and how far off it may be. `bearing`: the road's direction at a place, in degrees.
  void start(double alongM, double sigmaM, const At& bearing);
  bool running() const { return !cars_.empty(); }
  void stop() { cars_.clear(); }

  struct Felt {
    double turnedDeg = 0.0;     // to the right, since the last fix
    double doubtDegPerS = 0.0;  // how far off the gyroscope's own rest may be
    double mps, sigma;          // the speed felt, or NaN
  };
  void step(double dt, const Felt& felt, const At& usualMps, const At& bearing);

  double alongM() const { return along_; }
  double spreadM() const { return spread_; }
  // The turns felt fit no place it could be at: the phone, or the map, is wrong here.
  bool lost() const { return lost_ > 3.0; }

 private:
  struct Car {
    double s, extra;    // along the route; m/s over the usual speed
    double off, drift;  // of the direction felt: degrees, and in doubts a second
    double w;
    bool calm;          // keeps about its speed; the others brake, queue and pull away
  };
  void lookAgain(const Felt& felt, const At& usualMps, const At& bearing);
  double chance();  // about -3..3, as errors are
  std::vector<Car> cars_, next_;
  double along_ = 0.0, spread_ = 0.0;
  double from_ = 0.0, for_ = 0.0;  // where and how long ago the signal went
  double lost_ = 0.0;
  uint32_t seed_ = 1;
};

}  // namespace dm
