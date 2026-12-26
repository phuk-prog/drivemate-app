#include "check.hpp"
#include "dm/blind_tracker.hpp"

#include <algorithm>
#include <cmath>
#include <limits>

namespace {

// A tunnel: straight for 600 m, 60 degrees to the right over 150 m, straight on.
double road(double m) { return 60.0 * std::clamp((m - 600.0) / 150.0, 0.0, 1.0); }
constexpr double kNone = std::numeric_limits<double>::quiet_NaN();

// Drives it at `mps(t)` where 20 m/s is usual; how far out the tracker is when the car is at `until` metres.
double out(double (*mps)(double), double until, bool gyro = true) {
  dm::BlindTracker b;
  const auto usual = [](double) { return 20.0; };
  b.start(0.0, 5.0, road);
  double s = 0.0, t = 0.0;
  for (; s < until && t < 600.0; t += 0.2) {
    s += 0.2 * mps(t);
    b.step(0.2, {gyro ? road(s) - road(0.0) : kNone, 0.03, kNone, kNone}, usual, road);
  }
  return std::fabs(b.alongM() - s);
}

}  // namespace

TEST(blind_tracker_knows_a_slow_car_by_the_bend) {
  const auto slow = [](double) { return 11.0; };
  const double with = out(slow, 760.0), without = out(slow, 760.0, false);
  CHECK(with < 40.0);
  CHECK(without > 200.0);
}

TEST(blind_tracker_leaves_a_steady_car_alone) {
  CHECK(out([](double) { return 20.0; }, 500.0) < 25.0);   // nothing felt yet: the usual speed
  CHECK(out([](double) { return 20.0; }, 1200.0) < 40.0);
}

TEST(blind_tracker_says_the_same_every_time) {
  const auto slow = [](double t) { return t < 20 ? 18.0 : 9.0; };
  CHECK_EQ(out(slow, 900.0), out(slow, 900.0));
}
