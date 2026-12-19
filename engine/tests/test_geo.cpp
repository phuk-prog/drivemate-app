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
