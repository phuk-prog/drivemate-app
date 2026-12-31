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

// Conwy Tunnel: joined just before it, still speeding up at the entrance. The average of the last while said 14 m/s for a
// car doing 23, and left it 400 m behind. On a road where people crawl, the average is the better guess.
TEST(matcher_carries_a_car_that_just_sped_up_at_its_new_speed) {
  const dm::LatLon a{53.29, -3.84};
  const auto inTunnel = [&](double usualMps) {
    const dm::RouteLine line({a, dm::destination(a, 90, 4000)});
    dm::RouteMatcher m(line);
    m.setTiming({0, 4000}, {0, 4000 / usualMps});
    double along = 0, v = 5, t = 0;
    for (; t < 12; ++t) {
      dm::GpsEstimate e;
      e.valid = true, e.t = t, e.pos = dm::destination(a, 90, along), e.speedMps = v, e.headingDeg = 90, e.accuracyM = 5;
      m.update(e);
      along += v, v = std::min(23.0, v + 2.5);
    }
    dm::GpsEstimate dark;
    dark.valid = dark.coasting = true, dark.speedMps = v;
    dm::RouteMatch r;
    const double from = m.last().alongM;
    for (int k = 0; k < 20; ++k) dark.t = t + k, r = m.update(dark);
    return (r.alongM - from) / 20;
  };
  CHECK(inTunnel(25) > 20.5);
  CHECK(inTunnel(8) < 19);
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

// ---- things that go wrong on real drives

TEST(filter_takes_no_notice_of_nonsense) {
  GpsFilter g;
  for (int t = 0; t <= 20; ++t) g.update(fixAt(t, east(kStart, 20.0 * t), 5.0, 20.0, 90.0));
  auto near = [&](const dm::GpsEstimate& e, double m) { return std::isfinite(e.pos.lat) && dm::distanceM(e.pos, east(kStart, m)) < 5.0; };
  CHECK(near(g.update(fixAt(21, {0.0, 0.0}, 5.0, 20.0, 90.0)), 420.0));
  CHECK(near(g.update(fixAt(22, {std::nan(""), std::nan("")}, 5.0, 20.0, 90.0)), 440.0));
  CHECK(near(g.update(fixAt(23, east(kStart, 460.0), std::nan(""), -1.0, std::nan(""))), 460.0));
  // Late, twice, and out of order: time never goes backwards, nor does the car.
  g.update(fixAt(25, east(kStart, 500.0), 5.0, 20.0, 90.0));
  const auto late = g.update(fixAt(24, east(kStart, 480.0), 5.0, 20.0, 90.0));
  CHECK(near(late, 500.0));
  CHECK_NEAR(late.t, 25.0, 0.01);
  CHECK(near(g.update(fixAt(25, east(kStart, 500.0), 5.0, 20.0, 90.0)), 500.0));
  // It came after the app had already moved on by itself.
  g.predict(27.5);
  CHECK(near(g.update(fixAt(26, east(kStart, 520.0), 5.0, 20.0, 90.0)), 550.0));
}

TEST(filter_does_not_leap_with_a_burst_of_false_fixes) {
  GpsFilter g;
  for (int t = 0; t <= 20; ++t) g.update(fixAt(t, east(kStart, 15.0 * t), 5.0, 15.0, 90.0));
  dm::GpsEstimate e;
  for (int t = 21; t <= 28; ++t) e = g.update(fixAt(t, dm::destination(east(kStart, 15.0 * t), 0.0, 400.0), 5.0, 15.0, 90.0));
  CHECK(e.coasting);
  CHECK(dm::distanceM(e.pos, east(kStart, 15.0 * 28)) < 15.0);
}

TEST(filter_sees_through_a_receiver_that_repeats_itself) {
  GpsFilter g;
  for (int t = 0; t <= 20; ++t) g.update(fixAt(t, east(kStart, 15.0 * t), 5.0, 15.0, 90.0));
  dm::GpsEstimate e;
  for (int t = 21; t <= 35; ++t) e = g.update(fixAt(t, east(kStart, 300.0), 5.0, 15.0, 90.0));
  CHECK(e.coasting);
  CHECK(dm::distanceM(e.pos, east(kStart, 15.0 * 35)) < 20.0);
}

TEST(filter_keeps_its_heading_in_a_crawling_queue) {
  // 2 mph with the position wandering 10 m to and fro: the car does not spin round.
  GpsFilter g;
  for (int t = 0; t <= 20; ++t) g.update(fixAt(t, east(kStart, 10.0 * t), 6.0, 10.0, 90.0));
  for (int t = 21; t <= 120; ++t) {
    const double x = 200.0 + 0.8 * (t - 20) + 9.0 * std::sin(t / 4.0);
    const auto e = g.update(fixAt(t, dm::destination(east(kStart, x), 0.0, 6.0 * std::cos(t / 5.0)), 6.0, 0.8, 90.0));
    CHECK(dm::bearingDiffDeg(e.headingDeg, 90.0) < 60.0);
  }
}

TEST(matcher_notices_the_car_going_back_the_way_it_came) {
  dm::RouteLine r({kStart, east(kStart, 3000.0)});
  GpsFilter g;
  dm::RouteMatcher m(r);
  for (int t = 0; t <= 40; ++t) m.update(g.update(fixAt(t, east(kStart, 15.0 * t), 5.0, 15.0, 90.0)));
  int at = -1;
  for (int t = 1; t <= 20 && at < 0; ++t)
    if (m.update(g.update(fixAt(45 + t, east(kStart, 600.0 - 10.0 * t), 5.0, 10.0, 270.0))).leftRoute) at = t;
  CHECK(at > 0 && at <= 8);
}

TEST(matcher_finds_its_place_when_the_signal_returns) {
  // 60 s with no GPS; the car was in a queue and is 700 m short of where it was carried to.
  dm::RouteLine r({kStart, east(kStart, 2000.0), dm::destination(east(kStart, 2000.0), 0.0, 3000.0)});
  GpsFilter g;
  dm::RouteMatcher m(r);
  for (int t = 0; t <= 50; ++t) m.update(g.update(fixAt(t, east(kStart, 20.0 * t), 5.0, 20.0, 90.0)));
  for (int t = 51; t <= 110; ++t) m.update(g.predict(t));
  dm::RouteMatch res;
  for (int t = 111; t <= 114; ++t) {
    res = m.update(g.update(fixAt(t, east(kStart, 1500.0 + 10.0 * (t - 111)), 5.0, 10.0, 90.0)));
    CHECK(res.onRoute);
  }
  CHECK_NEAR(res.alongM, 1530.0, 12.0);
}

TEST(matcher_waits_where_it_is_told_to_without_gps) {
  dm::RouteLine r({kStart, east(kStart, 3000.0)});
  GpsFilter g;
  dm::RouteMatcher m(r);
  for (int t = 0; t <= 20; ++t) m.update(g.update(fixAt(t, east(kStart, 20.0 * t), 5.0, 20.0, 90.0)));
  m.holdAt(700.0);
  dm::RouteMatch res;
  for (int t = 21; t <= 60; ++t) res = m.update(g.predict(t));
  CHECK_NEAR(res.alongM, 700.0, 1.0);
}

// Some phones give a fix every other second: the seconds between are not a tunnel.
TEST(a_phone_with_a_fix_every_two_seconds_is_not_coasting) {
  dm::GpsFilter f;
  dm::GpsEstimate e;
  for (int k = 0; k <= 60; k += 2) {
    e = f.update({.t = double(k), .pos = dm::destination({52, -1}, 0, 15.0 * k), .accuracyM = 5, .speedMps = 15, .bearingDeg = 0});
    if (k >= 20) CHECK(!f.predict(k + 1.7).coasting);
  }
  CHECK(f.predict(66).coasting);
}

// Pulled up, and the phone gives the same place each time: that is a car standing, not a stuck receiver.
TEST(standing_at_one_place_is_believed) {
  dm::GpsFilter f;
  for (int k = 0; k <= 20; ++k) f.update({.t = double(k), .pos = dm::destination({52, -1}, 0, 10.0 * k), .accuracyM = 5, .speedMps = 10, .bearingDeg = 0});
  const dm::LatLon stop = dm::destination({52, -1}, 0, 205);
  dm::GpsEstimate e;
  for (int k = 21; k <= 30; ++k) e = f.update({.t = double(k), .pos = stop, .accuracyM = 5, .speedMps = 0});
  CHECK(!e.coasting);
  CHECK(dm::distanceM(e.pos, stop) < 4);
}
