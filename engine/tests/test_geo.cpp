#include <cmath>
#include "check.hpp"
#include "dm/geo.hpp"

using dm::LatLon;

// Bristol Temple Meads to Cardiff Castle, straight line: 41,719 m
// (reference: independent haversine calculation in Python).
TEST(distance_bristol_cardiff) {
  const LatLon bristol{51.4491, -2.5813};
  const LatLon cardiff{51.4822, -3.1812};
  CHECK_NEAR(dm::distanceM(bristol, cardiff), 41719.26, 0.01);
}

TEST(distance_zero_and_symmetric) {
  const LatLon a{51.5, -0.12}, b{52.2, 0.12};
  CHECK_NEAR(dm::distanceM(a, a), 0.0, 1e-6);
  CHECK_NEAR(dm::distanceM(a, b), dm::distanceM(b, a), 1e-6);
}

TEST(bearing_cardinal) {
  const LatLon o{51.0, -2.0};
  CHECK_NEAR(dm::bearingDeg(o, {51.1, -2.0}), 0.0, 0.01);
  CHECK_NEAR(dm::bearingDeg(o, {50.9, -2.0}), 180.0, 0.01);
  CHECK_NEAR(dm::bearingDeg(o, {51.0, -1.9}), 90.0, 0.1);
  CHECK_NEAR(dm::bearingDeg(o, {51.0, -2.1}), 270.0, 0.1);
}

TEST(destination_round_trip) {
  const LatLon o{51.4545, -2.5879};
  for (double b : {0.0, 45.0, 133.0, 270.0, 359.0}) {
    const LatLon d = dm::destination(o, b, 1234.0);
    CHECK_NEAR(dm::distanceM(o, d), 1234.0, 0.01);
    CHECK_NEAR(dm::bearingDiffDeg(dm::bearingDeg(o, d), b), 0.0, 0.01);
  }
}

TEST(bearing_diff_wraps) {
  CHECK_NEAR(dm::bearingDiffDeg(350.0, 10.0), 20.0, 1e-9);
  CHECK_NEAR(dm::bearingDiffDeg(10.0, 350.0), 20.0, 1e-9);
  CHECK_NEAR(dm::bearingDiffDeg(0.0, 180.0), 180.0, 1e-9);
  CHECK_NEAR(dm::bearingDiffDeg(-90.0, 270.0), 0.0, 1e-9);
}

TEST(project_onto_segment) {
  const LatLon a{51.0, -2.0};
  const LatLon b = dm::destination(a, 90.0, 1000.0);
  const LatLon mid = dm::destination(a, 90.0, 400.0);
  const LatLon off = dm::destination(mid, 0.0, 25.0);
  const auto p = dm::projectOntoSegment(off, a, b);
  CHECK_NEAR(p.fraction, 0.4, 0.002);
  CHECK_NEAR(p.distanceM, 25.0, 0.2);

  const auto before = dm::projectOntoSegment(dm::destination(a, 270.0, 50.0), a, b);
  CHECK_NEAR(before.fraction, 0.0, 1e-12);
  CHECK_NEAR(before.distanceM, 50.0, 0.1);

  const auto degenerate = dm::projectOntoSegment(off, a, a);
  CHECK_NEAR(degenerate.fraction, 0.0, 1e-12);
}

#include "dm/sun.hpp"

TEST(sun_times_london) {
  // London, 21 June 2026: sunrise about 03:43 UTC, sunset about 20:21 UTC.
  const int64_t day = 1781913600000LL;  // 2026-06-20T00:00Z
  const dm::SunTimes s = dm::sunTimes(51.5074, -0.1278, day + 86400000LL + 12 * 3600000LL);
  const double rise = (s.riseMs - (day + 86400000LL)) / 60000.0, set = (s.setMs - (day + 86400000LL)) / 60000.0;
  CHECK(std::fabs(rise - (3 * 60 + 43)) < 5);
  CHECK(std::fabs(set - (20 * 60 + 21)) < 5);
  // Winter, Edinburgh, 21 December 2026: about 08:42 and 15:40 UTC.
  const int64_t dec = 1797811200000LL;  // 2026-12-21T00:00Z
  const dm::SunTimes w = dm::sunTimes(55.9533, -3.1883, dec + 12 * 3600000LL);
  CHECK(std::fabs((w.riseMs - dec) / 60000.0 - (8 * 60 + 42)) < 6);
  CHECK(std::fabs((w.setMs - dec) / 60000.0 - (15 * 60 + 40)) < 6);
  CHECK(dm::isDaylight(51.5, -0.13, dec + 12 * 3600000LL));
  CHECK(!dm::isDaylight(51.5, -0.13, dec + 20 * 3600000LL));
}
