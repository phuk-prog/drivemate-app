#include "check.hpp"
#include "dm/gps_filter.hpp"
#include "dm/route_matcher.hpp"

using dm::GpsFilter;
using dm::GpsFix;
using dm::LatLon;

namespace {

GpsFix fixAt(double t, LatLon p, double acc, double speed, double bearing) {
  GpsFix f;
  f.t = t;
  f.pos = p;
  f.accuracyM = acc;
  f.speedMps = speed;
  f.bearingDeg = bearing;
  return f;
}

// A straight road heading east at 20 m/s from `start`.
LatLon east(LatLon start, double metres) { return dm::destination(start, 90.0, metres); }

const LatLon kStart{51.45, -2.59};

}  // namespace

TEST(filter_tracks_straight_drive) {
  GpsFilter g;
  dm::GpsEstimate e;
  for (int t = 0; t <= 30; ++t) e = g.update(fixAt(t, east(kStart, 20.0 * t), 5.0, 20.0, 90.0));
  CHECK_NEAR(e.speedMps, 20.0, 0.3);
  CHECK_NEAR(dm::bearingDiffDeg(e.headingDeg, 90.0), 0.0, 1.0);
  CHECK(dm::distanceM(e.pos, east(kStart, 600.0)) < 2.0);
  CHECK(!e.coasting);
}

TEST(filter_rejects_a_jump) {
  GpsFilter g;
  for (int t = 0; t <= 20; ++t) g.update(fixAt(t, east(kStart, 20.0 * t), 5.0, 20.0, 90.0));
  // One fix 150 m off to the north: ignored.
  const auto e = g.update(fixAt(21, dm::destination(east(kStart, 420.0), 0.0, 150.0), 5.0, 20.0, 90.0));
  CHECK(dm::distanceM(e.pos, east(kStart, 420.0)) < 5.0);
  CHECK_EQ(g.rejectedCount(), 1);
}

TEST(filter_accepts_a_real_move_after_repeats) {
  GpsFilter g;
  for (int t = 0; t <= 10; ++t) g.update(fixAt(t, kStart, 5.0, 0.0, dm::kNoValue));
  // The receiver keeps insisting we are 300 m away: not after a few fixes (reflections do that), but in the end.
  const LatLon far = dm::destination(kStart, 45.0, 300.0);
  dm::GpsEstimate e;
  for (int t = 11; t <= 18; ++t) e = g.update(fixAt(t, far, 5.0, 0.0, dm::kNoValue));
  CHECK(dm::distanceM(e.pos, kStart) < 5.0);
  for (int t = 19; t <= 24; ++t) e = g.update(fixAt(t, far, 5.0, 0.0, dm::kNoValue));
  CHECK(dm::distanceM(e.pos, far) < 5.0);
}

TEST(filter_coasts_without_fixes) {
  GpsFilter g;
  for (int t = 0; t <= 20; ++t) g.update(fixAt(t, east(kStart, 20.0 * t), 4.0, 20.0, 90.0));
  const auto e = g.predict(30.0);
  CHECK(e.coasting);
  CHECK(dm::distanceM(e.pos, east(kStart, 600.0)) < 10.0);
  CHECK(e.accuracyM > 20.0);  // and says it is less sure
}

TEST(filter_holds_still_when_stopped) {
  GpsFilter g;
  dm::GpsEstimate e;
  for (int t = 0; t <= 60; ++t) e = g.update(fixAt(t, kStart, 8.0, 0.0, dm::kNoValue));
  CHECK(e.speedMps < 0.3);
  CHECK(dm::distanceM(e.pos, kStart) < 2.0);
}

TEST(route_line_basics) {
  dm::RouteLine r({kStart, east(kStart, 500.0), east(kStart, 500.0), east(kStart, 1000.0)});
  CHECK_EQ(r.segmentCount(), static_cast<size_t>(2));  // repeated point dropped
  CHECK_NEAR(r.lengthM(), 1000.0, 0.5);
  CHECK(dm::distanceM(r.pointAt(250.0), east(kStart, 250.0)) < 0.5);
  CHECK_NEAR(r.bearingAt(800.0), 90.0, 0.5);
}

TEST(matcher_follows_route_and_flags_turn_off) {
  // Route: 1 km east, then 1 km north.
  const LatLon corner = east(kStart, 1000.0);
  dm::RouteLine r({kStart, corner, dm::destination(corner, 0.0, 1000.0)});
  dm::GpsFilter g;
  dm::RouteMatcher m(r);
  dm::RouteMatch res;
  for (int t = 0; t <= 40; ++t) res = m.update(g.update(fixAt(t, east(kStart, 20.0 * t), 5.0, 20.0, 90.0)));
  CHECK(res.onRoute);
  CHECK_NEAR(res.alongM, 800.0, 5.0);
  // At the corner the driver goes south instead of north.
  bool flagged = false;
  int flaggedAt = -1;
  for (int t = 1; t <= 15; ++t) {
    const LatLon p = dm::destination(corner, 180.0, 15.0 * t);
    res = m.update(g.update(fixAt(50 + t, p, 5.0, 15.0, 180.0)));
    if (res.leftRoute && !flagged) {
      flagged = true;
      flaggedAt = t;
    }
  }
  CHECK(flagged);
  CHECK(flaggedAt <= 4);
  CHECK(!res.onRoute);
}

TEST(matcher_coasts_along_route_in_tunnel) {
  // Route bends 90 degrees in the middle of a tunnel.
  const LatLon corner = east(kStart, 600.0);
  dm::RouteLine r({kStart, corner, dm::destination(corner, 0.0, 600.0)});
  dm::GpsFilter g;
  dm::RouteMatcher m(r);
  for (int t = 0; t <= 15; ++t) m.update(g.update(fixAt(t, east(kStart, 20.0 * t), 4.0, 20.0, 90.0)));
  dm::RouteMatch res;
  for (int t = 16; t <= 40; ++t) res = m.update(g.predict(t));  // 25 s with no fix
  CHECK(res.coasting);
  CHECK(res.onRoute);
  // 40 s at 20 m/s = 800 m along: 200 m north of the corner.
  CHECK(dm::distanceM(res.snapped, dm::destination(corner, 0.0, 200.0)) < 15.0);
}
