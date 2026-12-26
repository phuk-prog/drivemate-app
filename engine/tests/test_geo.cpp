#include <cmath>
#include "check.hpp"
#include "dm/bends.hpp"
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

// A straight, a bend of the given radius and angle (right is positive), and a straight; drawn with a point every 9 m.
static std::vector<dm::Bend> bendOf(double radius, double deg, const std::vector<dm::Span>& skip = {}) {
  std::vector<dm::LatLon> pts{{54.0, -2.0}};
  std::vector<double> at{0.0};
  double head = 20.0;
  auto go = [&](double m, double turn) {
    head += turn;
    pts.push_back(dm::destination(pts.back(), head, m));
    at.push_back(at.back() + m);
  };
  for (int i = 0; i < 30; ++i) go(9.0, i % 2 ? 1.5 : -1.5);  // a road is never drawn quite straight
  const double each = 9.0 / radius * 57.29578;
  for (double left = std::fabs(deg); left > 0; left -= each) go(9.0, std::copysign(std::min(left, each), deg));
  for (int i = 0; i < 30; ++i) go(9.0, i % 2 ? 1.5 : -1.5);
  return dm::bendsOn(pts, at, skip);
}

TEST(bends_by_how_tight_they_are) {
  auto one = [](double radius, double deg) {
    const auto b = bendOf(radius, deg);
    CHECK_EQ(b.size(), size_t{1});
    return b.empty() ? dm::Bend{} : b[0];
  };
  const dm::Bend slight = one(200, 60), sharp = one(90, -80), hairpin = one(30, 170);
  CHECK_EQ(int(slight.kind), int(dm::Bend::Moderate));
  CHECK_EQ(int(sharp.kind), int(dm::Bend::Sharp));
  CHECK_EQ(int(hairpin.kind), int(dm::Bend::Hairpin));
  CHECK(slight.right() && !sharp.right() && hairpin.right());
  CHECK(std::fabs(sharp.atM - 270) < 30);
  CHECK(std::fabs(sharp.radiusM - 90) < 15);
  CHECK(bendOf(600, 60).empty());               // a gentle curve
  CHECK(bendOf(60, 15).empty());                // a kink in the drawing
  CHECK(bendOf(90, 80, {{300, 300}}).empty());  // a turn at a junction is told as a turn
}
