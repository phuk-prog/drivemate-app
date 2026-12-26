// The whole drive on one line at the screen's edge.

#include <cmath>

#include "check.hpp"
#include "dm/route_rail.hpp"

using namespace dm;

namespace {
RouteDelays queues(std::vector<TrafficStretch> q) {
  RouteDelays d;
  d.queues = std::move(q);
  return d;
}
}  // namespace

TEST(rail_shows_what_is_still_to_come) {
  const RouteDelays live = queues({{6000, 7000, 1, 300}, {1000, 1500, 1, 600}});
  Rail r = routeRail(10000, 2000, {500, 4000, 9000}, &live, 0.1);
  CHECK_NEAR(r.car, 0.2, 1e-9);
  // The camera and the queue behind the car are gone.
  CHECK_EQ(r.marks.size(), 3u);
  CHECK(r.marks[0].kind == RailMark::Camera && r.marks[1].kind == RailMark::Delay && r.marks[2].kind == RailMark::Camera);
  CHECK_NEAR(r.marks[0].at, 0.4, 1e-9);
  CHECK_NEAR(r.marks[1].at, 0.6, 1e-9);
  CHECK_NEAR(r.marks[1].toAt, 0.7, 1e-9);
  CHECK_EQ(r.marks[1].minutes, 5);
  // Half way through a queue, half of it is left.
  const auto later = routeRail(10000, 6500, {}, &live, 0.1);
  CHECK_EQ(later.marks.at(0).minutes, 3);
}

TEST(rail_makes_no_delay_up) {
  // No live traffic: cameras only. Less than half a minute is not worth a mark.
  CHECK_EQ(routeRail(10000, 0, {}, nullptr, 0.1).marks.size(), 0u);
  const RouteDelays little = queues({{6000, 7000, 1, 20}});
  CHECK_EQ(routeRail(10000, 0, {}, &little, 0.1).marks.size(), 0u);
  CHECK_EQ(routeRail(0, 0, {5}, nullptr, 0.1).marks.size(), 0u);
}

TEST(rail_puts_cameras_close_together_in_one) {
  const Rail r = routeRail(100000, 0, {30000, 31000, 39000, 41000}, nullptr, 0.1);
  CHECK_EQ(r.marks.size(), 2u);
  CHECK_EQ(r.marks[0].count, 3);
  CHECK_EQ(r.marks[1].count, 1);
}

TEST(rail_pictures_never_touch_and_keep_their_order) {
  const double gap = 0.1;
  for (int car = 0; car <= 100; car += 5) {
    // Cameras every 4% and queues between them: more than fits.
    std::vector<double> cams;
    std::vector<TrafficStretch> q;
    for (int k = 1; k < 25; ++k) cams.push_back(k * 400.0);
    for (int k = 1; k < 8; ++k) q.push_back({k * 1250.0, k * 1250.0 + 100, 1, 120});
    const RouteDelays live = queues(q);
    const Rail r = routeRail(10000, car * 100.0, cams, &live, gap);
    double last = r.car, place = 0;
    for (const RailMark& m : r.marks) {
      CHECK(m.at - last >= gap - 1e-9);
      CHECK(m.fromAt >= place - 1e-9);
      last = m.at;
      place = m.fromAt;
    }
    if (!r.marks.empty()) CHECK(1.0 - last >= gap - 1e-9);
  }
}

// Each second a little further on: nothing on the line jumps down, and a camera waits above the car until it is passed.
TEST(rail_moves_steadily) {
  double before = 0;
  for (double m = 0; m < 3990; m += 25) {
    const Rail r = routeRail(10000, m, {4000}, nullptr, 0.14);
    CHECK_EQ(r.marks.size(), 1u);
    CHECK(r.marks[0].at >= before - 1e-9 && r.marks[0].at <= std::max(0.4, r.car + 0.14) + 1e-9);
    before = r.marks[0].at;
  }
  CHECK_EQ(routeRail(10000, 4001, {4000}, nullptr, 0.14).marks.size(), 0u);
}
