#include <algorithm>
#include <cmath>
#include <map>

#include "check.hpp"
#include "dm/call_timing.hpp"
#include "dm/guidance.hpp"
#include "dm/roadside.hpp"
#include "dm/trip_time.hpp"
#include "dm/route_summary.hpp"
#include "dm/way_tags.hpp"

namespace {

// Tags held in a table, for tests.
class FakeTags : public dm::TagSource {
 public:
  void way(int64_t id, std::vector<std::pair<std::string, std::string>> kv) { ways_[id] = dm::Tags(std::move(kv)); }
  void node(int64_t id, std::vector<std::pair<std::string, std::string>> kv) { nodes_[id] = dm::Tags(std::move(kv)); }
  const dm::Tags* way(int64_t id) const override {
    auto it = ways_.find(id);
    return it == ways_.end() ? nullptr : &it->second;
  }
  const dm::Tags* node(int64_t id) const override {
    auto it = nodes_.find(id);
    return it == nodes_.end() ? nullptr : &it->second;
  }

 private:
  std::map<int64_t, dm::Tags> ways_, nodes_;
};

const dm::LatLon kC{51.5, -2.6};
dm::LatLon at(double bearing, double metres) { return dm::destination(kC, bearing, metres); }

// Builds a route from points with the way of each piece.
dm::Route route(std::vector<dm::LatLon> pts, std::vector<int64_t> ways) {
  dm::Route r;
  r.points = std::move(pts);
  r.ways = std::move(ways);
  for (size_t i = 0; i < r.points.size(); ++i) r.nodeIds.push_back(1000 + static_cast<int64_t>(i));
  r.elapsedS.assign(r.points.size(), 0.0);
  return r;
}

const dm::Step* find(const dm::Guidance& g, dm::Maneuver m) {
  for (const auto& s : g.steps)
    if (s.type == m) return &s;
  return nullptr;
}

}  // namespace

TEST(guidance_roundabout_counts_public_roads_clockwise) {
  FakeTags t;
  t.way(1, {{"highway", "primary"}, {"name", "South Road"}, {"ref", "A40"}});
  t.way(10, {{"highway", "primary"}, {"junction", "roundabout"}});
  t.way(2, {{"highway", "residential"}, {"name", "West Street"}});
  t.way(3, {{"highway", "service"}});  // a private drive: not counted
  t.way(4, {{"highway", "secondary"}, {"name", "East Road"}, {"ref", "B4000"}});
  // South in, round clockwise (west, north), out to the east.
  auto r = route({at(180, 300), at(180, 20), at(270, 20), at(0, 20), at(90, 20), at(90, 300)}, {1, 10, 10, 10, 4});
  r.exits[2] = {{2, 270.0}};
  r.exits[3] = {{3, 0.0, true}};
  r.choices[2] = 2;
  r.choices[3] = 2;
  r.choices[4] = 2;
  const auto g = dm::buildGuidance(r, t, at(90, 300));
  const dm::Step* s = find(g, dm::Maneuver::Roundabout);
  CHECK(s != nullptr);
  if (!s) return;
  CHECK_EQ(s->roundaboutExit, 2);
  CHECK_EQ(s->text, std::string("At the roundabout, take the 2nd exit onto East Road, the B4000"));
  CHECK_EQ(s->roundaboutExitsAtM.size(), static_cast<size_t>(1));
  // The arms as drawn on the card: in at the bottom, West Street on the left, out on the right.
  CHECK_EQ(s->ringArmsDeg.size(), static_cast<size_t>(2));
  if (s->ringArmsDeg.size() == 2) CHECK(std::fabs(s->ringArmsDeg[0] - 270.0) < 5.0);
  CHECK(std::fabs(s->ringExitDeg - 90.0) < 5.0);
  CHECK_EQ(s->ref, std::string("B4000"));
  CHECK(s->refStyle == dm::RefStyle::Other);
  // One step for the roundabout: none for leaving it.
  int roundabouts = 0;
  for (const auto& x : g.steps) roundabouts += x.type == dm::Maneuver::Roundabout;
  CHECK_EQ(roundabouts, 1);
  // The way into a retail park is an exit a driver sees.
  r.exits[3] = {{3, 0.0}};
  const auto park = dm::buildGuidance(r, t, at(90, 300));
  const dm::Step* p = find(park, dm::Maneuver::Roundabout);
  CHECK(p && p->roundaboutExit == 3);
  // Nor does a ban on taking an exit from this road hide it from the driver's eyes.
  r.exits.erase(2);
  r.barred[2] = {{2, 270.0}};
  const auto banned = dm::buildGuidance(r, t, at(90, 300));
  const dm::Step* q = find(banned, dm::Maneuver::Roundabout);
  CHECK(q && q->roundaboutExit == 3);
  // Nor one at that very place, nor being shut at this hour. But a road on the inside goes through the island, and is no exit.
  r.barred.clear();
  r.seen[2] = {{2, 270.0}};
  const auto shut = dm::buildGuidance(r, t, at(90, 300));
  const dm::Step* u = find(shut, dm::Maneuver::Roundabout);
  CHECK(u && u->roundaboutExit == 3);
  r.seen[2] = {{2, 90.0}};
  const auto inside = dm::buildGuidance(r, t, at(90, 300));
  const dm::Step* v = find(inside, dm::Maneuver::Roundabout);
  CHECK(v && v->roundaboutExit == 2);
}

// Milton Interchange (A34): a road cuts through the island, and one counts it while another does not. The side and the road are said instead.
TEST(guidance_no_number_where_a_road_cuts_through_the_roundabout) {
  FakeTags t;
  t.way(1, {{"highway", "primary"}, {"name", "South Road"}});
  t.way(10, {{"highway", "primary"}, {"junction", "roundabout"}});
  t.way(2, {{"highway", "residential"}, {"name", "West Street"}});
  t.way(4, {{"highway", "secondary"}, {"name", "East Road"}});
  t.way(5, {{"highway", "secondary"}});
  auto r = route({at(180, 300), at(180, 20), at(270, 20), at(0, 20), at(90, 20), at(90, 300)}, {1, 10, 10, 10, 4});
  r.exits[2] = {{2, 270.0}};
  for (int k : {2, 3, 4}) r.choices[k] = 2;
  r.crossed = {3};
  const auto g = dm::buildGuidance(r, t, at(90, 300));
  const dm::Step* s = find(g, dm::Maneuver::Roundabout);
  CHECK(s && s->roundaboutExit == 0 && s->text == "At the roundabout, take the exit on the right onto East Road");
  // With no name to give, the number is better than neither.
  r.ways.back() = 5;
  const auto bare = dm::buildGuidance(r, t, at(90, 300));
  const dm::Step* b = find(bare, dm::Maneuver::Roundabout);
  CHECK(b && b->roundaboutExit == 2);
}

// 70 is for motorways and dual carriageways, whose sides the map has as one-way roads; 65 and 67 are for nobody.
TEST(no_speed_limit_rather_than_one_that_cannot_be) {
  const auto mph = [](std::vector<std::pair<std::string, std::string>> kv) { return dm::speedLimitMph(dm::Tags(std::move(kv))); };
  CHECK_EQ(mph({{"highway", "trunk"}, {"maxspeed", "70 mph"}, {"oneway", "yes"}}), 70);
  CHECK_EQ(mph({{"highway", "motorway"}, {"maxspeed", "70 mph"}}), 70);
  CHECK_EQ(mph({{"highway", "trunk"}, {"maxspeed", "70 mph"}}), 0);
  CHECK_EQ(mph({{"highway", "trunk"}, {"maxspeed", "70 mph"}, {"dual_carriageway", "yes"}, {"maxspeed:type", "GB:nsl_dual"}}), 0);  // A5 at Hints
  CHECK_EQ(mph({{"highway", "secondary"}, {"maxspeed", "67 mph"}}), 0);
  CHECK_EQ(mph({{"highway", "trunk"}, {"maxspeed", "65 mph"}, {"oneway", "yes"}}), 0);
  CHECK_EQ(mph({{"highway", "trunk"}, {"maxspeed", "60 mph"}}), 60);
}

TEST(guidance_turn_right_onto_new_road) {
  FakeTags t;
  t.way(1, {{"highway", "residential"}, {"name", "High Street"}});
  t.way(2, {{"highway", "residential"}, {"name", "Mill Lane"}});
  // North along High Street, then right (east) into Mill Lane; High Street goes on north.
  auto r = route({at(180, 300), kC, at(90, 300)}, {1, 2});
  r.exits[1] = {{1, 0.0}};
  r.choices[1] = 2;
  const auto g = dm::buildGuidance(r, t, at(90, 300));
  const dm::Step* s = find(g, dm::Maneuver::Right);
  CHECK(s != nullptr);
  if (s) CHECK_EQ(s->text, std::string("Turn right onto Mill Lane"));
  CHECK_EQ(g.steps.front().text, std::string("Head north on High Street"));
}

TEST(guidance_no_word_for_a_bend) {
  FakeTags t;
  t.way(1, {{"highway", "tertiary"}, {"name", "Hill Road"}});
  t.way(2, {{"highway", "tertiary"}, {"name", "Hill Road"}});
  auto r = route({at(180, 300), kC, at(90, 300)}, {1, 2});  // no other way: choices 1
  const auto g = dm::buildGuidance(r, t, at(90, 300));
  CHECK_EQ(g.steps.size(), static_cast<size_t>(2));  // depart and arrive only
}

TEST(guidance_forced_turn_onto_dual_carriageway_is_said) {
  FakeTags t;
  t.way(1, {{"highway", "secondary"}, {"ref", "B974"}});
  t.way(2, {{"highway", "trunk"}, {"ref", "A90"}, {"oneway", "yes"}});
  auto r = route({at(180, 300), kC, at(90, 300)}, {1, 2});  // only one legal way
  const auto g = dm::buildGuidance(r, t, at(90, 300));
  const dm::Step* s = find(g, dm::Maneuver::Right);
  CHECK(s != nullptr);
  if (s) {
    CHECK_EQ(s->text, std::string("Turn right onto the A90"));
    CHECK(s->refStyle == dm::RefStyle::Primary);
  }
}

TEST(guidance_two_rights_across_a_central_gap_are_one) {
  FakeTags t;
  t.way(1, {{"highway", "residential"}, {"name", "Station Road"}});
  t.way(2, {{"highway", "primary"}, {"name", "Granby Hill"}, {"oneway", "yes"}});
  t.way(3, {{"highway", "residential"}, {"name", "Granby Hill"}});
  const dm::LatLon a = kC, b = dm::destination(a, 90, 15);
  // North, right across the gap (east), right again (south) onto the far carriageway.
  auto r = route({dm::destination(a, 180, 300), a, b, dm::destination(b, 180, 300)}, {1, 2, 3});
  r.exits[1] = {{1, 0.0}};
  r.exits[2] = {{2, 90.0}};
  r.choices[1] = 2;
  r.choices[2] = 2;
  const auto g = dm::buildGuidance(r, t, dm::destination(b, 180, 300));
  int turns = 0;
  for (const auto& s : g.steps) turns += s.type != dm::Maneuver::Depart && s.type != dm::Maneuver::Arrive;
  CHECK_EQ(turns, 1);
  const dm::Step* s = find(g, dm::Maneuver::UTurn);
  CHECK(s != nullptr);  // two rights of about 90 degrees: back the other way
  if (s) CHECK_EQ(s->text, std::string("Make a U-turn onto Granby Hill"));
}

namespace {
class FakeJunctions : public dm::JunctionSource {
 public:
  std::string junctionNear(dm::LatLon, double) const override { return "9"; }
};
}  // namespace

TEST(guidance_motorway_exit_names_junction_and_road_ahead) {
  FakeTags t;
  t.way(1, {{"highway", "motorway"}, {"ref", "M61"}});
  t.way(2, {{"highway", "motorway_link"}, {"ref", "M61"}});  // numbered like the motorway: says nothing
  t.way(3, {{"highway", "primary"}, {"ref", "A674"}, {"name", "Clayton Road"}});
  // North on the M61; the slip road peels off a little to the left and meets the A674.
  auto r = route({at(180, 800), kC, at(350, 200), at(345, 400), at(300, 700)}, {1, 2, 2, 3});
  r.exits[1] = {{1, 0.0}};
  r.choices[1] = 2;
  FakeJunctions j;
  const auto g = dm::buildGuidance(r, t, at(300, 700), &j);
  const dm::Step* s = find(g, dm::Maneuver::ExitLeft);
  CHECK(s != nullptr);
  if (!s) return;
  CHECK_EQ(s->junction, std::string("9"));
  CHECK_EQ(s->ref, std::string("A674"));
  CHECK_EQ(s->text, std::string("At junction 9, take the exit onto the A674"));
}

TEST(guidance_lanes_from_turn_lanes) {
  FakeTags t;
  t.way(1, {{"highway", "primary"}, {"name", "Bath Road"}, {"oneway", "yes"}, {"turn:lanes", "left|through|through;right"}});
  t.way(2, {{"highway", "residential"}, {"name", "Kings Road"}});
  auto r = route({at(180, 300), kC, at(90, 300)}, {1, 2});
  r.exits[1] = {{1, 0.0}};
  r.choices[1] = 2;
  const auto g = dm::buildGuidance(r, t, at(90, 300));
  const dm::Step* s = find(g, dm::Maneuver::Right);
  CHECK(s != nullptr);
  if (!s) return;
  CHECK_EQ(s->lanes.arrows.size(), static_cast<size_t>(3));
  if (s->lanes.use.size() == 3) {
    CHECK(!s->lanes.use[0]);
    CHECK(!s->lanes.use[1]);
    CHECK(s->lanes.use[2]);
  }
}

TEST(guidance_arrival_side) {
  FakeTags t;
  t.way(1, {{"highway", "residential"}, {"name", "Elm Close"}});
  const dm::LatLon end = at(0, 300);
  auto r = route({kC, end}, {1});
  const auto g = dm::buildGuidance(r, t, dm::destination(end, 270, 15));  // just to the west, heading north
  CHECK_EQ(g.steps.back().text, std::string("You have arrived. Your destination is on the left"));
}

TEST(guidance_lanes_painted_on_the_roundabout) {
  FakeTags t;
  t.way(1, {{"highway", "primary"}});
  t.way(10, {{"highway", "primary"}, {"junction", "roundabout"}, {"oneway", "yes"}, {"turn:lanes", "through|through;right|right"}});
  t.way(11, {{"highway", "primary"}, {"junction", "roundabout"}, {"oneway", "yes"}});
  t.way(2, {{"highway", "secondary"}, {"name", "West Street"}});
  t.way(4, {{"highway", "secondary"}, {"name", "East Road"}});
  // South in, past West Street straight on out of the ring, and off to the east by a stretch with nothing painted.
  auto r = route({at(180, 300), at(180, 60), at(225, 60), at(270, 60), at(0, 60), at(90, 60), at(90, 300)}, {1, 10, 10, 11, 11, 4});
  r.exits[3] = {{2, 330.0}};
  r.choices[3] = 2;
  r.choices[5] = 2;
  auto ring = [&] {
    std::vector<dm::LanePass> out;
    for (const auto& p : dm::buildGuidance(r, t, at(90, 300)).passes)
      if (p.ring) out.push_back(p);
    return out;
  };
  auto p = ring();
  CHECK_EQ(p.size(), static_cast<size_t>(1));
  if (p.empty()) return;
  CHECK_EQ(p[0].ring, 1);
  CHECK(p[0].lanes.use == std::vector<bool>({false, true, true}));
  CHECK(p[0].fromM > 240.0);  // not before the car is on it
  // Arrows that would have it stay on in the left lane while the right one leaves: about something else, so nothing.
  t.way(10, {{"highway", "primary"}, {"junction", "roundabout"}, {"oneway", "yes"}, {"turn:lanes", "right|through|through"}});
  CHECK(ring().empty());
}

TEST(guidance_unnamed_roundabout_link_resolves_road_without_guessing_exit) {
  FakeTags t;
  t.way(1, {{"highway", "primary"}});
  t.way(2, {{"highway", "trunk"}, {"junction", "roundabout"}});
  t.way(3, {{"highway", "motorway_link"}});
  t.way(4, {{"highway", "motorway"}, {"ref", "M61"}});
  auto r = route({at(180, 300), at(180, 20), at(270, 20), at(0, 20), at(90, 20), at(90, 200), at(90, 400)},
                 {1, 2, 2, 2, 3, 4});
  const auto g = dm::buildGuidance(r, t, r.points.back());
  const auto* s = find(g, dm::Maneuver::Roundabout);
  CHECK(s != nullptr);
  if (!s) return;
  CHECK_EQ(s->roundaboutExit, 1);  // well round to the right, and the first that can be taken
  CHECK_EQ(s->ref, std::string("M61"));
  CHECK(s->text.find("M61") != std::string::npos);
  r.choices[5] = 2;
  const auto fork = dm::buildGuidance(r, t, r.points.back());
  CHECK(fork.steps[1].ref.empty());
}

TEST(drive_timing_and_lower_limit_lookahead) {
  FakeTags t;
  t.way(1, {{"highway", "primary"}, {"maxspeed", "50 mph"}});
  t.way(2, {{"highway", "residential"}, {"name", "Side Road"}, {"maxspeed", "30 mph"}});
  auto r = route({at(180, 300), kC, at(90, 200)}, {1, 2});
  r.exits[1] = {{1, 0.0}};
  r.choices[1] = 2;
  r.elapsedS = {0, 5, 45};
  auto g = dm::buildGuidance(r, t, r.points.back());
  const auto eta = dm::driveTiming(r, g);
  CHECK_NEAR(dm::summarizeRoute(r, t).seconds, eta.back(), 0.001);
  CHECK_EQ(r.elapsedS[1], 5.0);
  // 300 m of A road at a 43 mph clear-road speed with its usual delay, then the turn into the side road.
  CHECK_NEAR(eta[1], 300 / 1609.344 * (3600 / 43.0 + 14) + 9 + 3, 0.1);
  CHECK_NEAR(eta.back() - eta[1], 40, 0.1);  // the router has the side road slower: kept
  // Busier takes longer, quieter less, and a slower driver longer still.
  CHECK(dm::driveTiming(r, g, {1.4, 1.0}).back() > eta.back());
  CHECK(dm::driveTiming(r, g, {dm::kQuietRoads, 1.0}).back() < eta.back());
  CHECK_NEAR(dm::driveTiming(r, g, {1.0, 1.2}).back(), eta.back() * 1.2, 0.01);
  CHECK(dm::summarizeRoute(r, t).quietSeconds < dm::summarizeRoute(r, t).seconds);
  double gap = 0;
  CHECK_EQ(dm::lowerLimitAhead(g, 0, 0, gap), 0);
  CHECK_EQ(dm::lowerLimitAhead(g, 0, 150, gap), 30);
  CHECK_NEAR(gap, 150, 0.1);
  g.pieces[1].speedLimitMph = 0;
  CHECK_EQ(dm::lowerLimitAhead(g, 0, 150, gap), 0);
}

TEST(preview_warns_of_an_immediate_turn) {
  FakeTags t;
  t.way(1, {{"highway", "primary"}, {"name", "North Road"}});
  t.way(2, {{"highway", "secondary"}, {"name", "East Road"}});
  auto r = route({at(180, 8), kC, at(90, 200)}, {1, 2});
  r.exits[1] = {{1, 0.0}};
  r.choices[1] = 2;
  CHECK_EQ(dm::summarizeRoute(r, t).firstAction, std::string("Turn right onto East Road"));
  r.points.front() = at(180, 100);
  CHECK(dm::summarizeRoute(r, t).firstAction.empty());
}

TEST(preview_counts_what_is_on_the_route) {
  FakeTags t;
  t.way(1, {{"highway", "primary"}, {"name", "North Road"}});
  t.node(1001, {{"highway", "traffic_signals"}});
  t.node(1002, {{"highway", "traffic_signals"}});  // 30 m on: the same junction
  t.node(1003, {{"highway", "speed_camera"}});
  t.node(1004, {{"traffic_calming", "cushion"}});
  t.node(1005, {{"highway", "traffic_signals"}});
  const auto s = dm::summarizeRoute(route({at(180, 500), at(180, 400), at(180, 370), at(180, 200), at(180, 100), kC, at(0, 200)}, {1, 1, 1, 1, 1, 1}), t);
  CHECK_EQ(s.cameras, 1);
  CHECK_EQ(s.humps, 1);
  CHECK_EQ(s.lights, 2);
}

TEST(saved_section_requires_two_distinct_forward_crossings) {
  FakeTags t;
  t.way(1, {{"highway", "primary"}});
  auto r = route({at(180, 500), kC, at(0, 500)}, {1, 1});
  const auto g = dm::buildGuidance(r, t, r.points.back());
  dm::SavedSection span;
  span.from = at(180, 100);
  span.to = at(0, 200);
  span.match(r, g);
  CHECK(span.contains(500));
  CHECK(!span.contains(380));
  CHECK(!span.contains(720));
  std::swap(span.from, span.to);
  span.match(r, g);
  CHECK(!span.contains(500));
  span.from = at(90, 150);
  span.match(r, g);
  CHECK(!span.contains(500));
}

TEST(lane_advice_and_average_section) {
  dm::LaneHint lanes;
  lanes.arrows = {"left", "through", "through", "right"};
  lanes.use = {false, true, true, false};
  CHECK_EQ(dm::laneAdvice(lanes), std::string("Use the middle two lanes"));
  lanes.use[1] = false;
  CHECK_EQ(dm::laneAdvice(lanes), std::string("Use the 3rd lane from the left"));
  lanes.use.clear();
  CHECK(dm::laneAdvice(lanes).empty());
  dm::SectionAverage tracker;
  CHECK_EQ(tracker.sample(true, 0, 0), 0.0);
  CHECK_NEAR(tracker.sample(true, 447.04, 20), 50, 0.01);
  CHECK_NEAR(tracker.sample(true, 447.04, 40), 25, 0.01);
  CHECK_EQ(tracker.sample(false, 900, 45), 0.0);
  CHECK(!tracker.active);
  CHECK_EQ(tracker.sample(true, 300, 50), 0.0);
  CHECK_EQ(tracker.sample(true, 10, 55), 0.0);
}

TEST(average_section_through_a_gap_and_after_a_new_route) {
  dm::SectionAverage a;
  a.sample(true, 1010, 100, true, 1000);
  CHECK(a.whole);
  CHECK_NEAR(a.sample(true, 1410, 120, true, 1000) * 0.44704, 20, 0.01);
  // A tunnel for 30 s: no figure, but the time and the road go on, and it is right again afterwards.
  CHECK_EQ(a.sample(true, 1700, 130, false, 1000), 0.0);
  CHECK(a.waiting && a.active);
  CHECK_NEAR(a.sample(true, 1810, 150, true, 1000) * 0.44704, 16, 0.01);
  CHECK(a.whole && !a.waiting);
  // The place jumps (a new route, or it was another road): from here on it is only a part.
  a.sample(true, 2600, 151, true, 1000);
  CHECK(a.active && !a.whole);
  CHECK_NEAR(a.sample(true, 2700, 161, true, 1000) * 0.44704, 10, 0.01);
  // Another section starts: measured by itself.
  a.sample(true, 5005, 260, true, 5000);
  CHECK(a.whole);
  // Joined halfway.
  a.stop();
  a.sample(true, 6000, 300, true, 5000);
  CHECK(!a.whole);
}

TEST(average_section_runs_through_its_cameras) {
  dm::Guidance g;
  g.pointAtM = {0, 1000, 2000, 2040, 3000, 4000, 5000};
  g.pieces.resize(6);
  for (auto& p : g.pieces) p.speedLimitMph = 50;
  for (int i : {1, 3, 5}) g.pieces[static_cast<size_t>(i)].averageZone = true;
  const auto z = dm::sectionAt(g, 1500);
  CHECK_NEAR(z.start, 1000, 0.1);
  CHECK_NEAR(z.end, 3000, 0.1);
  CHECK_EQ(z.limitMph, 50);
  CHECK(dm::sectionAt(g, 3500).start < 0);
  CHECK_NEAR(dm::sectionAt(g, 4500).start, 4000, 0.1);
  g.pieces[3].speedLimitMph = 40;
  CHECK_EQ(dm::sectionAt(g, 1500).limitMph, 0);
}

TEST(speed_limits_uk) {
  CHECK_EQ(dm::speedLimitMph(dm::Tags({{"maxspeed", "70 mph"}, {"maxspeed:variable", "yes"}})), 0);
  CHECK_EQ(dm::speedLimitMph(dm::Tags({{"maxspeed", "30 mph;50 mph"}})), 0);
  CHECK_EQ(dm::speedLimitMph(dm::Tags({{"highway", "motorway"}, {"junction", "roundabout"}})), 0);
  CHECK_EQ(dm::speedLimitMph(dm::Tags({{"highway", "motorway_link"}, {"maxspeed", "none"}})), 0);
  CHECK_EQ(dm::speedLimitMph(dm::Tags({{"maxspeed", "30 mph"}})), 30);
  CHECK_EQ(dm::speedLimitMph(dm::Tags({{"maxspeed", "national"}, {"highway", "primary"}})), 60);
  CHECK_EQ(dm::speedLimitMph(dm::Tags({{"highway", "motorway"}})), 70);
  CHECK_EQ(dm::speedLimitMph(dm::Tags({{"maxspeed", "GB:nsl_dual"}})), 70);
  CHECK_EQ(dm::speedLimitMph(dm::Tags({{"maxspeed", "50"}})), 31);
  CHECK_EQ(dm::speedLimitMph(dm::Tags({{"highway", "residential"}})), 0);
}

TEST(arrival_time_follows_the_clock) {
  FakeTags t;
  t.way(1, {{"highway", "primary"}, {"maxspeed", "40 mph"}});
  // Forty miles of the same road, some two hours.
  std::vector<dm::LatLon> pts;
  std::vector<int64_t> ways;
  for (int i = 0; i <= 40; ++i) pts.push_back(at(0, 1609.344 * i));
  ways.assign(40, 1);
  const auto r = route(pts, ways);
  const auto g = dm::buildGuidance(r, t, r.points.back());
  const auto took = [&](double minute) { return dm::driveTiming(r, g, {dm::typicalBusyness(0, minute / 60.0), 1.0, minute}).back(); };
  const auto held = [&](double minute) { return dm::driveTiming(r, g, {dm::typicalBusyness(0, minute / 60.0), 1.0}).back(); };
  CHECK(took(17.3 * 60) < held(17.3 * 60) - 120.0);  // out of the rush hour on the way
  CHECK(took(6.0 * 60) > held(6.0 * 60) + 120.0);    // into it
  CHECK_NEAR(took(2.0 * 60), held(2.0 * 60), 5.0);   // the same all night
  // Sunday night into Monday: the week goes round.
  CHECK(std::isfinite(dm::driveTiming(r, g, {1.0, 1.0, 7 * 1440.0 - 10.0}).back()));
}

TEST(flat_json) {
  std::vector<std::pair<std::string, std::string>> kv;
  CHECK(dm::parseFlatJson(R"({"name":"Caf\u00e9 \"Row\"","ref":"A1"})", &kv));
  CHECK_EQ(kv.size(), static_cast<size_t>(2));
  if (kv.size() == 2) CHECK_EQ(kv[0].second, std::string("Caf\xc3\xa9 \"Row\""));
  CHECK(!dm::parseFlatJson(R"({"lanes":2})", &kv));
  CHECK(!dm::parseFlatJson(R"({"a":"b")", &kv));
  CHECK(dm::parseFlatJson("{}", &kv));
}

TEST(ordinals) {
  CHECK_EQ(dm::ordinal(1), std::string("1st"));
  CHECK_EQ(dm::ordinal(2), std::string("2nd"));
  CHECK_EQ(dm::ordinal(3), std::string("3rd"));
  CHECK_EQ(dm::ordinal(4), std::string("4th"));
  CHECK_EQ(dm::ordinal(11), std::string("11th"));
}

TEST(guidance_earlier_split_precedes_actual_exit) {
  FakeTags t;
  t.way(1, {{"highway", "motorway"}, {"ref", "M61"}, {"turn:lanes", "slight_left|through|through"}});
  t.way(2, {{"highway", "motorway"}, {"ref", "M61"}, {"turn:lanes", "slight_left|through"}});
  t.way(3, {{"highway", "motorway_link"}});
  auto r = route({at(180, 900), kC, at(0, 500), at(350, 900)}, {1, 2, 3});
  r.exits[1] = {{3, 340.0}};
  r.exits[2] = {{2, 0.0}};
  r.choices[1] = r.choices[2] = 2;
  const auto g = dm::buildGuidance(r, t, r.points.back());
  // Passing the first exit is nothing to do: no instruction, only its lanes. The card is the exit to take.
  CHECK_EQ(g.steps.size(), static_cast<size_t>(3));
  CHECK_EQ(g.passes.size(), static_cast<size_t>(1));
  if (g.steps.size() < 3 || g.passes.empty()) return;
  CHECK(g.passes[0].lanes.use == std::vector<bool>({false, true, true}));
  CHECK(g.passes[0].lanes.follow == std::vector<std::string>({"", "through", "through"}));
  CHECK(g.passes[0].say);  // the lane that leaves there has been there for over half a mile
  CHECK(g.steps[1].type == dm::Maneuver::ExitLeft);
  CHECK(g.steps[1].lanes.use == std::vector<bool>({true, false}));

  t.way(1, {{"highway", "motorway"}, {"ref", "M61"}});
  CHECK(dm::buildGuidance(r, t, r.points.back()).passes.empty());

  t.way(1, {{"highway", "motorway"}, {"ref", "M61"}, {"turn:lanes", "slight_left|slight_right|slight_right"}});
  const auto fork = dm::buildGuidance(r, t, r.points.back());
  CHECK(fork.steps[1].type == dm::Maneuver::KeepRight);
  CHECK(fork.steps[1].lanes.use == std::vector<bool>({false, true, true}));
  r.exits[1] = {{3, 20.0}};
  const auto other = dm::buildGuidance(r, t, r.points.back());
  CHECK(other.steps[1].type == dm::Maneuver::KeepLeft);
  CHECK(other.steps[1].lanes.use == std::vector<bool>({true, false, false}));
}

TEST(guidance_straight_middle_lanes_only_when_needed) {
  FakeTags t;
  auto r = route({at(180, 500), kC, at(0, 500)}, {1, 4});
  t.way(4, {{"highway", "primary"}, {"ref", "A1"}, {"oneway", "yes"}});
  r.exits[1] = {{2, 270.0}, {3, 90.0}};
  r.choices[1] = 3;
  t.way(2, {{"highway", "secondary"}});
  t.way(3, {{"highway", "secondary"}});
  t.way(1, {{"highway", "primary"}, {"ref", "A1"}, {"oneway", "yes"}, {"turn:lanes", "left|through|through;right|right"}});
  const auto g = dm::buildGuidance(r, t, r.points.back());
  CHECK_EQ(g.steps.size(), static_cast<size_t>(2));  // nothing to do
  CHECK_EQ(g.passes.size(), static_cast<size_t>(1));
  if (g.passes.empty()) return;
  CHECK(g.passes[0].lanes.use == std::vector<bool>({false, true, true, false}));
  // Of "ahead or right" only the arrow ahead is to be followed.
  CHECK(g.passes[0].lanes.follow == std::vector<std::string>({"", "through", "through", ""}));
  CHECK(g.passes[0].say);  // the left lane, where people drive, leaves the road
  t.way(1, {{"highway", "primary"}, {"ref", "A1"}, {"oneway", "yes"}, {"turn:lanes", "through|through"}});
  CHECK(dm::buildGuidance(r, t, r.points.back()).passes.empty());
  // A lane with no arrow between marked ones goes ahead.
  t.way(1, {{"highway", "primary"}, {"ref", "A1"}, {"oneway", "yes"}, {"turn:lanes", "left||right"}});
  CHECK(dm::buildGuidance(r, t, r.points.back()).passes.size() == 1 &&
        dm::buildGuidance(r, t, r.points.back()).passes[0].lanes.use == std::vector<bool>({false, true, false}));
}

// Hollywood Way into Brinksway, Stockport: a right turn at the lights drawn as
// five small bends, with the same road number on both sides. It was not said.
TEST(guidance_a_long_curve_onto_another_street_is_a_turn) {
  FakeTags t;
  t.way(1, {{"highway", "primary"}, {"name", "Hollywood Way"}, {"ref", "A560"}, {"oneway", "yes"}});
  t.way(2, {{"highway", "primary"}, {"name", "Brinksway"}, {"ref", "A560"}, {"oneway", "yes"}});
  t.way(3, {{"highway", "primary"}, {"name", "Brinksway"}, {"ref", "A560"}});
  std::vector<dm::LatLon> pts{at(180, 300), kC};
  double heading = 0;
  for (double bend : {14.0, 19.0, 13.0, 29.0}) {
    heading += bend;
    pts.push_back(dm::destination(pts.back(), heading, 8));
  }
  pts.push_back(dm::destination(pts.back(), heading, 300));
  auto r = route(pts, {1, 2, 2, 2, 2, 2});
  r.exits[1] = {{3, 262.0}};  // the other way along Brinksway
  r.choices[1] = 2;
  const auto g = dm::buildGuidance(r, t, pts.back());
  const dm::Step* s = find(g, dm::Maneuver::Right);
  CHECK(s != nullptr);
  if (s) CHECK_EQ(s->road, std::string("Brinksway"));
  CHECK_EQ(g.steps.size(), static_cast<size_t>(3));  // said once
  // The same curve with no other street there is just a bend.
  r.exits.clear();
  r.choices.clear();
  CHECK(find(dm::buildGuidance(r, t, pts.back()), dm::Maneuver::Right) == nullptr);
}

// Edgeley Road into Stockport Road: "keep right" 18 m before "turn right" is one turn.
TEST(guidance_the_slip_before_a_turn_is_part_of_the_turn) {
  FakeTags t;
  t.way(1, {{"highway", "secondary"}, {"name", "Edgeley Road"}, {"ref", "B5465"}, {"oneway", "yes"}});
  t.way(2, {{"highway", "primary"}, {"name", "Stockport Road"}, {"ref", "A560"}});
  const auto slip = dm::destination(kC, 27, 18);
  const auto far = dm::destination(slip, 110, 300);
  auto r = route({at(180, 300), kC, slip, far}, {1, 1, 2});
  r.exits[1] = {{1, 347.0}};
  r.choices[1] = 2;
  r.exits[2] = {{2, 290.0}};
  r.choices[2] = 2;
  const auto g = dm::buildGuidance(r, t, far);
  CHECK(find(g, dm::Maneuver::KeepRight) == nullptr);
  const dm::Step* s = find(g, dm::Maneuver::Right);
  CHECK(s != nullptr);
  if (!s) return;
  CHECK_EQ(s->text, std::string("Turn right onto Stockport Road, the A560"));
  CHECK(std::fabs(s->atM - 300) < 2);        // from where the slip starts...
  CHECK(std::fabs(s->leaveAtM - 318) < 2);   // ...until the turn is made
}

// A92 in Aberdeen: right in two bends across a wide junction, "none|none|right" painted before it. The first bend alone is no right.
TEST(guidance_lanes_are_for_the_whole_of_a_turn_made_in_two) {
  FakeTags t;
  t.way(1, {{"highway", "primary"}, {"ref", "A92"}, {"oneway", "yes"}, {"turn:lanes", "none|none|right"}});
  t.way(2, {{"highway", "primary"}, {"ref", "A92"}, {"oneway", "yes"}});
  t.way(3, {{"highway", "primary"}, {"ref", "A944"}, {"oneway", "yes"}});
  const auto mid = at(357, 10);
  auto r = route({at(180, 300), kC, mid, dm::destination(mid, 85, 10), dm::destination(mid, 90, 300)}, {1, 2, 3, 3});
  r.exits[1] = {{3, 270.0}};
  r.exits[2] = {{2, 350.0}};
  r.choices[1] = r.choices[2] = 2;
  const auto g = dm::buildGuidance(r, t, r.points.back());
  const dm::Step* s = find(g, dm::Maneuver::Right);
  CHECK(s != nullptr);
  if (s) CHECK(s->lanes.use == std::vector<bool>({false, false, true}));
}

TEST(trip_time_lights_bumps_and_the_time_of_day) {
  FakeTags t;
  t.way(1, {{"highway", "primary"}, {"name", "Stockport Road"}, {"ref", "A560"}, {"maxspeed", "30 mph"}});
  std::vector<dm::LatLon> pts;
  for (int i = 0; i <= 10; ++i) pts.push_back(at(0, i * 100.0));
  const auto r = route(pts, std::vector<int64_t>(10, 1));
  const double clear = dm::driveTiming(r, dm::buildGuidance(r, t, pts.back())).back();
  t.node(1004, {{"highway", "traffic_signals"}});
  const double lights = dm::driveTiming(r, dm::buildGuidance(r, t, pts.back())).back();
  CHECK_NEAR(lights - clear, 15, 0.1);
  t.node(1007, {{"traffic_calming", "hump"}});
  CHECK_NEAR(dm::driveTiming(r, dm::buildGuidance(r, t, pts.back())).back() - lights, 1.5, 0.1);
  // Rush hour is the slowest, night the quickest, Sunday morning quiet.
  CHECK(dm::typicalBusyness(1, 17) > dm::typicalBusyness(1, 12));
  CHECK(dm::typicalBusyness(1, 8) > dm::typicalBusyness(1, 12));
  CHECK(dm::typicalBusyness(1, 3) < 0.5);
  CHECK(dm::typicalBusyness(6, 8) < dm::typicalBusyness(1, 8));
  CHECK_NEAR(dm::typicalBusyness(1, 24), dm::typicalBusyness(2, 0), 0.01);
  // The published periods: 7-10 is 1.16 times the average, 10-16 1.08, 16-19 1.35.
  auto mean = [](double from, double to) {
    double sum = 0;
    for (int k = 0; k < 60; ++k) sum += dm::typicalBusyness(2, from + (to - from) * (k + 0.5) / 60);
    return sum / 60;
  };
  CHECK_NEAR(mean(7, 10), 1.16, 0.06);
  CHECK_NEAR(mean(10, 16), 1.08, 0.06);
  CHECK_NEAR(mean(16, 19), 1.35, 0.06);
}

TEST(pace_is_learned_slowly_and_ignores_odd_drives) {
  CHECK_EQ(dm::learnedPace({}), 1.0);
  CHECK_EQ(dm::learnedPace(std::vector<double>(7, 1.3)), 1.0);                 // too few to go on
  CHECK_NEAR(dm::learnedPace(std::vector<double>(8, 1.2)), 1.10, 0.001);       // a pattern: half way
  CHECK(dm::learnedPace(std::vector<double>(20, 1.2)) > 1.14);                 // a habit: most of the way
  std::vector<double> odd(8, 1.2);
  odd.push_back(3.5);  // a stop at the shops does not count
  CHECK_NEAR(dm::learnedPace(odd), 1.10, 0.001);
  CHECK(dm::learnedPace(std::vector<double>(50, 1.8)) <= 1.35);
}

TEST(guidance_lanes_on_two_way_roads) {
  FakeTags t;
  t.way(1, {{"highway", "primary"}, {"name", "Carrs Road"}});
  t.way(2, {{"highway", "residential"}, {"name", "Kings Road"}});
  t.way(3, {{"highway", "primary"}, {"name", "Carrs Road"}});
  // Way 1 was drawn away from the junction (node 1001), so its "backward" lanes face us.
  const auto lanes = [](const char* facing) {
    return dm::Roadside::parse(std::string("L\t1\t1001\t1000\tright|through\t") + facing + "\n");
  };
  const auto side = lanes("left;through|right");
  auto r = route({at(180, 300), kC, at(90, 300)}, {1, 2});
  r.exits[1] = {{3, 0.0}};
  r.choices[1] = 2;
  const auto g = dm::buildGuidance(r, t, at(90, 300), nullptr, &side);
  const dm::Step* s = find(g, dm::Maneuver::Right);
  CHECK(s != nullptr);
  if (s) CHECK(s->lanes.use == std::vector<bool>({false, true}));
  // Without the lane file the map cannot say which way they face: show none.
  const auto without = dm::buildGuidance(r, t, at(90, 300));
  CHECK(find(without, dm::Maneuver::Right)->lanes.arrows.empty());

  // An unmarked lane beside a marked one: shown bare, and not for the turn.
  const auto bare = lanes("none|right");
  const auto b = dm::buildGuidance(r, t, at(90, 300), nullptr, &bare);
  CHECK(find(b, dm::Maneuver::Right)->lanes.use == std::vector<bool>({false, true}));

  // The arrows count when the last metres to the junction are a piece without them...
  auto split = route({at(180, 300), at(180, 15), kC, at(90, 300)}, {1, 3, 2});
  split.exits[2] = {{3, 0.0}};
  split.choices[2] = 2;
  const auto near = dm::Roadside::parse("L\t1\t1000\t1001\tleft;through|right\t-\n");
  CHECK(!find(dm::buildGuidance(split, t, at(90, 300), nullptr, &near), dm::Maneuver::Right)->lanes.arrows.empty());
  // ...but not when they were painted for a junction before it.
  split.choices[1] = 2;
  CHECK(find(dm::buildGuidance(split, t, at(90, 300), nullptr, &near), dm::Maneuver::Right)->lanes.arrows.empty());

  // Straight on: never a card, only the lanes; said when the left lane must turn.
  auto on = route({at(180, 300), kC, at(0, 300)}, {1, 3});
  on.exits[1] = {{2, 90.0}};
  on.choices[1] = 2;
  const auto pocket = lanes("through|right"), trap = lanes("left|through");
  const auto quiet = dm::buildGuidance(on, t, at(0, 300), nullptr, &pocket), warned = dm::buildGuidance(on, t, at(0, 300), nullptr, &trap);
  CHECK_EQ(quiet.steps.size(), static_cast<size_t>(2));
  CHECK_EQ(warned.steps.size(), static_cast<size_t>(2));
  CHECK(quiet.passes.empty());  // keeping left is fine: nothing to show
  CHECK_EQ(warned.passes.size(), static_cast<size_t>(1));
  if (warned.passes.empty()) return;
  CHECK(warned.passes[0].say);
}

TEST(lanes_lead_to_the_nearest_road) {
  using V = std::vector<bool>;
  // Two roads to the right: "slight right" is the nearer one, "right" the other.
  CHECK(dm::lanesTo("through|slight_right|right", 40, {0, 95}).use == V({false, true, false}));
  CHECK(dm::lanesTo("through|slight_right|right", 95, {0, 40}).use == V({false, false, true}));
  // One arrow for both: it serves the two.
  CHECK(dm::lanesTo("through|right", 60, {0, 95}).use == V({false, true}));
  // A fork painted with two slight arrows, its right arm dead straight.
  CHECK(dm::lanesTo("slight_left|slight_right|slight_right", 0, {-20}).use == V({false, true, true}));
  // An exit that leaves at a hair's breadth, unmarked lanes beside it.
  CHECK(dm::lanesTo("slight_left|||", -4, {1}).use == V({true, false, false, false}));
  CHECK(dm::lanesTo("slight_left|||", 1, {-4}).use == V({false, true, true, true}));
  // An exit that peels off gently, painted with a full arrow.
  CHECK(dm::lanesTo("through|through|right", 8, {-3}).use == V({false, false, true}));
  // Ahead with an arrow and ahead without are the same way.
  CHECK(dm::lanesTo("left;through|through||", 0, {-60}).use == V({true, true, true, true}) ||
        dm::lanesTo("left;through|through||", 0, {-60}).arrows.empty());
  // No choice, no arrows, or no lane for the turn: nothing to show.
  CHECK(dm::lanesTo("through|through", 0, {90}).arrows.empty());
  CHECK(dm::lanesTo("|", 0, {90}).arrows.empty());
  CHECK(dm::lanesTo("left|through", 90, {-90, 0}).arrows.empty());
  CHECK(dm::lanesTo("left", -90, {0}).arrows.empty());
  // A lane that ends is not one to use.
  CHECK(dm::lanesTo("through|through|merge_to_left", 0, {90}).use == V({true, true, false}));
}

TEST(the_lane_that_suits_the_next_turn) {
  auto h = dm::lanesTo("left|through|through|right", 0, {-90, 90});
  dm::preferLane(h, 1, 1);
  CHECK(h.best == std::vector<bool>({false, false, true, false}));
  CHECK_EQ(dm::laneAdvice(h), std::string("Use the 3rd lane from the left"));
  dm::preferLane(h, 0, 1);
  CHECK(h.best.empty());
  CHECK_EQ(dm::laneAdvice(h), std::string("Use the middle two lanes"));
  CHECK_EQ(dm::laneAdvice(dm::lanesTo("left|through|through", 0, {-90})), std::string("Use the right two lanes"));
  CHECK_EQ(dm::laneAdvice(dm::lanesTo("left|through|through", -90, {0})), std::string("Use the left lane"));
}

TEST(guidance_the_same_road_round_a_corner) {
  FakeTags t;
  t.way(1, {{"highway", "primary"}, {"name", "Market Street"}, {"ref", "A57"}});
  t.way(2, {{"highway", "secondary"}, {"name", "Stalybridge Road"}, {"ref", "B6174"}});
  auto r = route({at(180, 300), kC, at(306, 300)}, {1, 1});
  r.exits[1] = {{2, 80.0}};
  r.choices[1] = 2;
  const auto g = dm::buildGuidance(r, t, r.points.back());
  const dm::Step* s = find(g, dm::Maneuver::Left);
  CHECK(s != nullptr);
  if (s) CHECK_EQ(s->text, std::string("Turn left to stay on the A57"));
  // A bend past a side street is only a bend.
  t.way(2, {{"highway", "residential"}, {"name", "Mill Lane"}});
  CHECK_EQ(dm::buildGuidance(r, t, r.points.back()).steps.size(), static_cast<size_t>(2));
}

TEST(guidance_a_gentle_turn_off_a_road_that_goes_on) {
  FakeTags t;
  t.way(1, {{"highway", "secondary"}, {"name", "Main Road"}});
  t.way(2, {{"highway", "tertiary"}, {"name", "College Road"}});
  auto r = route({at(180, 300), kC, at(320, 300)}, {1, 2});
  r.exits[1] = {{1, 0.0}};
  r.choices[1] = 2;
  const auto g = dm::buildGuidance(r, t, r.points.back());
  CHECK(find(g, dm::Maneuver::KeepLeft) || find(g, dm::Maneuver::Left));
  const dm::Step& s = g.steps[1];
  CHECK_NEAR(s.turnDeg, -40, 2);  // the arrow is drawn as the road goes
}

TEST(guidance_two_short_turns_do_not_add_up) {
  FakeTags t;
  t.way(1, {{"highway", "primary"}, {"name", "North Road"}});
  t.way(2, {{"highway", "primary"}, {"name", "Hospital Lane"}});
  t.way(3, {{"highway", "primary"}, {"name", "Hospital Lane"}, {"oneway", "yes"}});
  // A right turn across a dual carriageway: 45 degrees at each half, 90 in all.
  const auto mid = dm::destination(kC, 45, 14);
  auto r = route({at(180, 300), kC, mid, dm::destination(mid, 90, 300)}, {1, 2, 2});
  r.exits[1] = {{1, 0.0}};
  r.exits[2] = {{3, 0.0}};
  r.choices[1] = r.choices[2] = 2;
  const auto g = dm::buildGuidance(r, t, r.points.back());
  CHECK_EQ(g.steps.size(), static_cast<size_t>(3));
  CHECK(g.steps[1].type == dm::Maneuver::Right);
  CHECK(g.steps[1].turnDeg > 60 && g.steps[1].turnDeg < 110);
}

TEST(guidance_roundabout_lanes_without_a_right_arrow) {
  FakeTags t;
  t.way(1, {{"highway", "primary"}, {"name", "South Road"}, {"oneway", "yes"}, {"turn:lanes", "left|through|through"}});
  t.way(10, {{"highway", "primary"}, {"junction", "roundabout"}});
  t.way(2, {{"highway", "residential"}, {"name", "West Street"}});
  t.way(4, {{"highway", "secondary"}, {"name", "East Road"}});
  auto r = route({at(180, 300), at(180, 20), at(270, 20), at(0, 20), at(90, 20), at(90, 300)}, {1, 10, 10, 10, 4});
  r.exits[2] = {{2, 270.0}};
  r.choices[2] = 2;
  r.choices[4] = 2;
  const auto g = dm::buildGuidance(r, t, at(90, 300));
  const dm::Step* s = find(g, dm::Maneuver::Roundabout);
  CHECK(s && s->lanes.use == std::vector<bool>({false, true, true}));
}

TEST(guidance_checked_lanes_fill_a_one_way_road_without_arrows) {
  FakeTags t;
  t.way(1, {{"highway", "primary"}, {"name", "Hollywood Way"}, {"oneway", "yes"}});
  t.way(2, {{"highway", "primary"}, {"name", "Brinksway"}});
  auto r = route({at(180, 300), kC, at(270, 300)}, {1, 2});
  r.exits[1] = {{2, 90.0}};
  r.choices[1] = 2;
  const auto side = dm::Roadside::parse("L\t1\t1000\t1001\tleft;right|right\t-\n");
  const dm::Guidance g = dm::buildGuidance(r, t, at(270, 300), nullptr, &side);
  CHECK(find(g, dm::Maneuver::Left)->lanes.use == std::vector<bool>({true, false}));
  // The map's own arrows win.
  t.way(1, {{"highway", "primary"}, {"name", "Hollywood Way"}, {"oneway", "yes"}, {"turn:lanes", "left|left|right"}});
  const dm::Guidance own = dm::buildGuidance(r, t, at(270, 300), nullptr, &side);
  CHECK(find(own, dm::Maneuver::Left)->lanes.use == std::vector<bool>({true, true, false}));
}

TEST(guidance_turn_at_the_lights) {
  FakeTags t;
  t.way(1, {{"highway", "primary"}, {"name", "Hollywood Way"}});
  t.way(2, {{"highway", "primary"}, {"name", "Brinksway"}});
  auto r = route({at(180, 300), at(180, 100), at(180, 20), kC, at(90, 300)}, {1, 1, 1, 2});
  r.exits[3] = {{1, 0.0}};
  r.choices[3] = 2;
  const auto lit = [&] { return find(dm::buildGuidance(r, t, at(90, 300)), dm::Maneuver::Right)->atLights; };
  CHECK(!lit());
  t.node(1002, {{"highway", "traffic_signals"}});  // the stop line, 20 m before the turn
  CHECK(lit());
  t.node(1001, {{"highway", "traffic_signals"}});  // another set 80 m before that: which lights?
  CHECK(!lit());
}

// St James' Boulevard, Newcastle: the road goes straight on under its own name and the route curves off it.
TEST(guidance_the_way_across_to_a_turn_is_not_a_turn) {
  // Buxton Road into The Silk Road, Macclesfield, as mapped: 13 m between the stop line and the corner. It was said as
  // "turn right onto the A537, then turn right onto the A523".
  FakeTags t;
  t.way(1, {{"highway", "trunk"}, {"ref", "A537"}, {"oneway", "yes"}});
  t.way(2, {{"highway", "trunk"}, {"name", "Buxton Road"}, {"ref", "A537"}, {"oneway", "yes"}});
  t.way(3, {{"highway", "trunk"}, {"name", "The Silk Road"}, {"ref", "A523"}, {"oneway", "yes"}});
  t.way(4, {{"highway", "tertiary"}, {"name", "Waters Green"}});
  auto r = route({{53.260200, -2.120700}, {53.260312, -2.121649}, {53.260344, -2.121872}, {53.260320, -2.122049}, {53.260501, -2.122165}, {53.260858, -2.122296}, {53.262000, -2.122600}},
                 {1, 1, 2, 3, 3, 3});
  r.exits[2] = {{3, 157.0}, {2, 73.0}};
  r.choices[2] = 3;
  r.exits[3] = {{4, 256.0}};
  r.choices[3] = 2;
  const auto g = dm::buildGuidance(r, t, r.points.back());
  CHECK_EQ(g.steps.size(), static_cast<size_t>(3));  // depart, one turn, arrive
  if (g.steps.size() == 3) {
    CHECK(g.steps[1].type == dm::Maneuver::Right);
    CHECK_EQ(g.steps[1].ref, std::string("A523"));
  }
}

TEST(guidance_a_road_that_goes_on_without_us_is_said) {
  FakeTags t;
  t.way(1, {{"highway", "primary"}, {"name", "St James' Boulevard"}});
  t.way(2, {{"highway", "primary"}, {"name", "St James' Boulevard"}});
  std::vector<dm::LatLon> pts{at(180, 300), kC};
  double heading = 0;
  for (double bend : {-1.0, -3.0, -13.0, -20.0, -11.0}) {
    heading += bend;
    pts.push_back(dm::destination(pts.back(), heading, 9));
  }
  pts.push_back(dm::destination(pts.back(), heading, 300));
  auto r = route(pts, {1, 1, 1, 1, 1, 1, 1});
  r.exits[1] = {{2, 8.0}};
  r.choices[1] = 2;
  const auto g = dm::buildGuidance(r, t, pts.back());
  CHECK_EQ(g.steps.size(), static_cast<size_t>(3));
  CHECK(g.steps[1].text.find("left") != std::string::npos);
  // With nobody going straight on, it is a bend.
  r.exits.clear();
  r.choices.clear();
  CHECK_EQ(dm::buildGuidance(r, t, pts.back()).steps.size(), static_cast<size_t>(2));
}

// Paint before a side street that is about the junction after it.
TEST(guidance_lanes_reach_past_a_side_street) {
  FakeTags t;
  t.way(1, {{"highway", "primary"}, {"ref", "A40"}, {"oneway", "yes"}, {"turn:lanes", "through|through|right"}});
  t.way(2, {{"highway", "primary"}, {"ref", "A40"}, {"oneway", "yes"}});
  t.way(3, {{"highway", "unclassified"}, {"name", "Mill Lane"}});
  t.way(4, {{"highway", "secondary"}, {"name", "Harley Street"}});
  auto r = route({at(180, 300), kC, at(0, 50), dm::destination(at(0, 50), 90, 300)}, {1, 2, 4});
  r.exits[1] = {{3, 270.0}};
  r.exits[2] = {{2, 0.0}};
  r.choices[1] = r.choices[2] = 2;
  const auto g = dm::buildGuidance(r, t, r.points.back());
  CHECK(g.passes.empty());
  const dm::Step* s = find(g, dm::Maneuver::Right);
  CHECK(s && s->lanes.use == std::vector<bool>({false, false, true}));
}

TEST(guidance_staggered_crossroads_is_straight_over) {
  FakeTags t;
  t.way(1, {{"highway", "residential"}, {"name", "Bromleigh Drive"}});
  t.way(2, {{"highway", "residential"}, {"name", "Momus Boulevard"}});
  t.way(3, {{"highway", "residential"}, {"name", "Hill Road"}});
  const auto over = dm::destination(kC, 270, 7);
  auto r = route({at(180, 300), kC, over, dm::destination(over, 2, 300)}, {1, 2, 3});
  r.exits[1] = {{2, 90.0}};
  r.exits[2] = {{2, 270.0}};
  r.choices[1] = r.choices[2] = 2;
  const auto g = dm::buildGuidance(r, t, r.points.back());
  CHECK_EQ(g.steps.size(), static_cast<size_t>(3));
  CHECK_EQ(g.steps[1].text, std::string("Go straight over the crossroads onto Hill Road"));
  // 40 m apart they are two turns.
  const auto wide = dm::destination(kC, 270, 40);
  auto two = route({at(180, 300), kC, wide, dm::destination(wide, 2, 300)}, {1, 2, 3});
  two.exits = r.exits;
  two.choices = r.choices;
  const auto h = dm::buildGuidance(two, t, two.points.back());
  CHECK_EQ(h.steps.size(), static_cast<size_t>(4));
  CHECK(h.steps[1].type == dm::Maneuver::Left && h.steps[2].type == dm::Maneuver::Right);
}

// A motorway with four lanes, the left one leaving at the exit, and the route staying on.
TEST(guidance_staying_on_a_motorway_past_a_lane_that_leaves) {
  FakeTags t;
  const auto m6 = [&](int64_t id, const char* lanes, const char* paint) {
    std::vector<std::pair<std::string, std::string>> kv{{"highway", "motorway"}, {"ref", "M6"}, {"oneway", "yes"}, {"lanes", lanes}};
    if (*paint) kv.push_back({"turn:lanes", paint});
    t.way(id, kv);
  };
  t.way(9, {{"highway", "motorway_link"}, {"oneway", "yes"}, {"lanes", "1"}});
  // 3 km before the exit, `wideM` before it, the exit, 3 km after it.
  const auto drive = [&](double wideM) {
    auto r = route({at(180, 3000), at(180, wideM), kC, at(0, 3000)}, {1, 2, 3});
    r.exits[2] = {{9, 352.0}};
    r.choices[2] = 2;
    return dm::buildGuidance(r, t, r.points.back());
  };
  const std::vector<bool> rightThree{false, true, true, true};
  m6(3, "3", "");
  // Four lanes for miles: whoever is in the left one must move. No turn: lanes, and a word.
  for (const char* paint : {"", "slight_left|through|through|through"}) {
    m6(1, "4", "");
    m6(2, "4", paint);
    const auto g = drive(1200);
    CHECK_EQ(g.steps.size(), static_cast<size_t>(2));
    CHECK_EQ(g.passes.size(), static_cast<size_t>(1));
    if (g.passes.empty()) continue;
    CHECK(g.passes[0].lanes.use == rightThree);
    CHECK(g.passes[0].say);
    CHECK_EQ(g.passes[0].road, std::string("the M6"));
    CHECK_EQ(dm::laneAdvice(g.passes[0].lanes), std::string("Use the right three lanes"));
  }
  // Three lanes, and a fourth that opens for the exit: nobody is in it, and there is nothing to show.
  m6(1, "3", "");
  auto g = drive(500);
  CHECK(g.passes.empty());
  if (!g.passes.empty()) {
    CHECK(!g.passes[0].say);
    CHECK_NEAR(g.passes[0].fromM, 2500, 5);
  }
  // It opens just before the exit: three lanes on the screen while there are three, and then four.
  g = drive(150);
  CHECK(g.passes.empty());
  if (!g.passes.empty()) {
    const auto& p = g.passes[0];
    CHECK_NEAR(p.fromM, 2600, 5);
    CHECK_EQ(p.stages.size(), static_cast<size_t>(2));
    CHECK(dm::lanesAt(p.lanes, p.stages, 2800)->use == std::vector<bool>({true, true, true}));
    CHECK(dm::lanesAt(p.lanes, p.stages, 2900)->use == rightThree);
  }
  // The same place, taking the exit: the left lane of three, then the fourth.
  {
    m6(2, "4", "");
    auto r = route({at(180, 3000), at(180, 300), kC, at(352, 500)}, {1, 2, 9});
    r.exits[2] = {{3, 0.0}};
    r.choices[2] = 2;
    const auto h = dm::buildGuidance(r, t, r.points.back());
    const dm::Step* s = find(h, dm::Maneuver::ExitLeft);
    CHECK(s && s->stages.size() == 2);
    if (s && s->stages.size() == 2) {
      CHECK(dm::lanesAt(s->lanes, s->stages, 2000)->use == std::vector<bool>({true, false, false}));
      CHECK(dm::lanesAt(s->lanes, s->stages, 2800)->use == std::vector<bool>({true, false, false, false}));
      CHECK_EQ(dm::laneAdvice(*dm::lanesAt(s->lanes, s->stages, 2000)), std::string("Use the left lane"));
    }
  }
  // Open for over half a mile, people have moved into it.
  g = drive(1200);
  CHECK(g.passes.size() == 1 && g.passes[0].say);
  // Joined the motorway on the lane that leaves next.
  t.way(1, {{"highway", "motorway_link"}, {"oneway", "yes"}, {"lanes", "1"}});
  g = drive(500);
  CHECK(!g.passes.empty() && g.passes.back().say);
  // Four lanes on both sides of the exit: nothing to know.
  m6(1, "4", "");
  m6(2, "4", "");
  m6(3, "4", "");
  CHECK(drive(1200).passes.empty());
}

// The M40 for the M42, the M6 for the M62: a slip road with more lanes than the motorway loses, and no arrows on the map.
TEST(guidance_a_wide_slip_road_shows_lanes_only_when_it_is_known_which) {
  FakeTags t;
  auto r = route({at(180, 2000), kC, at(345, 500)}, {1, 3});
  r.exits[1] = {{2, 0.0}};
  r.choices[1] = 2;
  const auto lanes = [&](const char* before, const char* after, const std::string& signs) {
    t.way(1, {{"highway", "motorway"}, {"ref", "M6"}, {"lanes", before}});
    t.way(2, {{"highway", "motorway"}, {"ref", "M6"}, {"lanes", after}});
    t.way(3, {{"highway", "motorway_link"}, {"lanes", "2"}});
    const auto side = dm::Roadside::parse(signs);
    return find(dm::buildGuidance(r, t, r.points.back(), nullptr, &side), dm::Maneuver::ExitLeft)->lanes;
  };
  const std::vector<bool> leftOfFour{true, false, false, false};
  const auto usual = [](const dm::LaneHint& l) { return l.usual && l.use.front() && std::count(l.use.begin(), l.use.end(), true) == 1 && dm::laneAdvice(l).empty(); };
  CHECK(usual(lanes("4", "3", "")));
  CHECK(lanes("4", "3", "D\t1\t4\t1\n").use == leftOfFour && !lanes("4", "3", "D\t1\t4\t1\n").usual);
  CHECK(usual(lanes("4", "3", "D\t1\t4\t2\n")));  // the second lane has the exit's places over it too
  CHECK(usual(lanes("4", "3", "D\t1\t3\t1\n")));  // signs for another number of lanes say nothing
  CHECK(lanes("3", "2", "").use == std::vector<bool>({true, false, false}));
  CHECK(usual(lanes("3", "2", "D\t1\t3\t\n")));
}

// M25 at junction 27: the M11 north leaves with lane 1, and lane 2 is painted for the M11 south, the next exit.
TEST(guidance_an_arrow_for_the_next_exit_is_not_for_this_one) {
  FakeTags t;
  t.way(1, {{"highway", "motorway"}, {"ref", "M25"}, {"lanes", "4"}, {"turn:lanes", "slight_left|slight_left;through|through|through"}});
  t.way(2, {{"highway", "motorway"}, {"ref", "M25"}, {"lanes", "3"}, {"turn:lanes", "slight_left;through|through|through"}});
  t.way(3, {{"highway", "motorway_link"}, {"lanes", "1"}});
  auto r = route({at(180, 2000), kC, at(345, 500)}, {1, 3});
  r.exits[1] = {{2, 0.0}};
  r.choices[1] = 2;
  const auto here = [&] { return find(dm::buildGuidance(r, t, r.points.back()), dm::Maneuver::ExitLeft)->lanes; };
  CHECK(here().use == std::vector<bool>({true, false, false, false}));
  CHECK(here().arrows[1] == "slight_left;through");  // drawn as painted
  // Two lanes on the slip road, or other paint beyond: lane 2 does lead there.
  t.way(3, {{"highway", "motorway_link"}, {"lanes", "2"}});
  CHECK(here().use == std::vector<bool>({true, true, false, false}));
  t.way(3, {{"highway", "motorway_link"}, {"lanes", "1"}});
  t.way(2, {{"highway", "motorway"}, {"ref", "M25"}, {"lanes", "3"}});
  CHECK(here().use == std::vector<bool>({true, true, false, false}));
}

// Whatever the paint before it says of other ways off, a slip road is left for by the outermost lane.
TEST(guidance_an_exit_is_always_from_the_outside) {
  FakeTags t;
  t.way(2, {{"highway", "motorway"}, {"ref", "M25"}, {"lanes", "3"}});
  t.way(3, {{"highway", "motorway_link"}, {"lanes", "1"}});
  auto r = route({at(180, 2000), kC, at(345, 500)}, {1, 3});
  r.exits[1] = {{2, 0.0}};
  r.choices[1] = 2;
  const auto lanes = [&](const std::string& paint, const std::string& n) {
    t.way(1, {{"highway", "motorway"}, {"ref", "M25"}, {"lanes", n}, {"turn:lanes", paint}});
    return find(dm::buildGuidance(r, t, r.points.back()), dm::Maneuver::ExitLeft)->lanes.use;
  };
  CHECK(lanes("left|left|slight_left|through|through", "5") == std::vector<bool>({true, false, false, false, false}));
  CHECK(lanes("none|slight_left|through|through", "4") == std::vector<bool>({true, false, false, false}));
  // Painted for something else: no lanes, rather than wrong ones.
  const auto odd = lanes("through|slight_left|through|through", "4");
  CHECK(odd.empty() || odd[0]);
}

// The lane for an exit is there long before the roads part, and that is what the driver has to be told in time for.
TEST(guidance_where_the_lane_for_an_exit_opens) {
  FakeTags t;
  t.way(1, {{"highway", "motorway"}, {"ref", "M25"}, {"lanes", "3"}});
  t.way(4, {{"highway", "motorway"}, {"ref", "M25"}, {"lanes", "4"}});
  t.way(3, {{"highway", "motorway_link"}, {"lanes", "1"}});
  const auto opens = [&](double before) {
    auto r = route({at(180, 3000), at(180, before), kC, at(345, 500)}, {1, 4, 3});
    r.exits[2] = {{1, 0.0}};
    r.choices[2] = 2;
    const auto g = dm::buildGuidance(r, t, r.points.back());
    const dm::Step s = *find(g, dm::Maneuver::ExitLeft);
    return std::pair(s.atM - dm::readyAtM(s), dm::leadM(s, 30.0));
  };
  CHECK_NEAR(opens(200).first, 200.0, 1.0);
  CHECK_NEAR(opens(200).second, 200.0, 1.0);
  // Too short to be a lane of its own, or so long that it is one of the road's: only the hatching is reckoned with.
  CHECK_NEAR(opens(30).first, 0.0, 1.0);
  CHECK_NEAR(opens(900).first, 0.0, 1.0);
  CHECK_NEAR(opens(900).second, 150.0, 1.0);
  // Turns in town have no lead.
  dm::Step left;
  left.type = dm::Maneuver::Left, left.atM = 500;
  CHECK_EQ(dm::leadM(left, 13.0), 0.0);
  CHECK_EQ(dm::readyAtM(left), 500.0);
}

TEST(guidance_a_town_is_not_cut_at_a_compass_word) {
  FakeTags t;
  t.way(1, {{"highway", "motorway"}, {"ref", "M1"}});
  auto r = route({at(180, 2000), kC, at(345, 500)}, {1, 3});
  r.exits[1] = {{1, 0.0}};
  r.choices[1] = 2;
  const auto said = [&](const std::string& sign) {
    t.way(3, {{"highway", "motorway_link"}, {"destination", sign}});
    return find(dm::buildGuidance(r, t, r.points.back()), dm::Maneuver::ExitLeft)->text;
  };
  CHECK_EQ(said("A45 Northampton"), std::string("Take the exit towards the A45, Northampton"));
  CHECK_EQ(said("A335 Eastleigh"), std::string("Take the exit towards the A335, Eastleigh"));
  CHECK_EQ(said("M60 South"), std::string("Take the exit towards the M60 South"));
}

// Behind a roundabout the two sides of a road come together at the tip of an island. The way back is no choice, and nothing is said.
TEST(guidance_nothing_is_said_at_the_tip_of_an_island) {
  FakeTags t;
  t.way(1, {{"highway", "residential"}, {"name", "Mill Road"}, {"oneway", "yes"}});
  t.way(2, {{"highway", "residential"}, {"name", "Mill Road"}});
  t.way(3, {{"highway", "residential"}, {"name", "Mill Road"}, {"oneway", "yes"}});
  t.way(4, {{"highway", "residential"}, {"name", "Side Street"}, {"oneway", "yes"}});
  auto r = route({at(180, 60), kC, at(310, 300)}, {1, 2});
  r.choices[1] = 2;
  const auto steps = [&](int64_t way, double bearing) {
    r.exits[1] = {{way, bearing}};
    return dm::buildGuidance(r, t, r.points.back()).steps.size();
  };
  CHECK_EQ(steps(3, 165.0), static_cast<size_t>(2));  // off, and there
  CHECK_EQ(steps(3, 40.0), static_cast<size_t>(3));   // the other side goes on ahead: that is a choice
  CHECK_EQ(steps(4, 165.0), static_cast<size_t>(3));  // another road is one too
  r.barred[1] = {{4, 20.0}};
  CHECK_EQ(steps(3, 165.0), static_cast<size_t>(3));  // and one that may not be driven into looks like one
}

// A lane count put right by hand: from where it holds, and only while the map still has the old one.
TEST(guidance_checked_lane_count) {
  FakeTags t;
  const auto lanes = [&](const char* mapSays, const char* side, const char* paint = "") {
    t.way(1, {{"highway", "motorway"}, {"ref", "M27"}, {"lanes", mapSays}, {"turn:lanes", paint}});
    t.way(2, {{"highway", "motorway"}, {"ref", "M27"}, {"lanes", "2"}});
    t.way(3, {{"highway", "motorway_link"}, {"lanes", "2"}});
    auto r = route({at(180, 2000), at(180, 300), kC, at(0, 1000)}, {1, 1, 2});
    r.exits[2] = {{3, 345.0}};
    r.choices[2] = 2;
    const auto s = dm::Roadside::parse(side);
    return dm::buildGuidance(r, t, r.points.back(), nullptr, &s).passes.at(0);
  };
  const std::vector<bool> three{false, true, true}, four{false, false, true, true};
  CHECK(lanes("3", "").lanes.use == three);
  const auto p = lanes("3", "N\t1\t1002\t3\t4\t350\n");
  CHECK(p.lanes.use == four);
  CHECK(!p.stages.empty() && p.stages.front().lanes.use == three);  // the fourth opens on the way
  CHECK(lanes("3", "N\t1\t1002\t3\t4\t0\n").lanes.use == four);
  CHECK(lanes("3", "N\t1\t999\t3\t4\t350\n").lanes.use == three);  // the route leaves the road before its end
  CHECK(lanes("5", "N\t1\t1002\t3\t4\t0\n").lanes.use.size() == 5);  // the map was changed since
  CHECK(lanes("3", "N\t1\t1002\t3\t4\t0\n", "slight_left|through|through").lanes.use == three);
}

// A48 in Cardiff: three lanes, the left one for buses and leaving, and no arrows on the map. Counting the lanes had
// told cars to use the bus lane for the exit.
TEST(guidance_a_bus_lane_with_no_arrows_is_never_one_to_use) {
  FakeTags t;
  t.way(1, {{"highway", "trunk"}, {"ref", "A48"}, {"oneway", "yes"}, {"lanes", "3"}, {"maxspeed", "50 mph"}});
  t.way(2, {{"highway", "trunk"}, {"ref", "A48"}, {"oneway", "yes"}, {"lanes", "2"}, {"maxspeed", "50 mph"}});
  t.way(3, {{"highway", "trunk_link"}, {"oneway", "yes"}, {"lanes", "1"}});
  auto off = route({at(180, 2000), kC, at(345, 500)}, {1, 3});
  off.exits[1] = {{2, 0.0}};
  off.choices[1] = 2;
  auto on = route({at(180, 2000), kC, at(0, 2000)}, {1, 2});
  on.exits[1] = {{3, 345.0}};
  on.choices[1] = 2;
  const auto anyBusLane = [](const dm::Guidance& g) {
    const auto bad = [](const dm::LaneHint& l) { return !l.use.empty() && l.use[0]; };
    return std::any_of(g.steps.begin(), g.steps.end(), [&](const auto& s) { return bad(s.lanes); }) ||
           std::any_of(g.passes.begin(), g.passes.end(), [&](const auto& p) { return bad(p.lanes); });
  };
  CHECK(anyBusLane(dm::buildGuidance(off, t, off.points.back())));  // what the lane count alone says
  const auto side = dm::Roadside::parse("O\t1\tbus||\n");
  CHECK(!anyBusLane(dm::buildGuidance(off, t, off.points.back(), nullptr, &side)));
  CHECK(!anyBusLane(dm::buildGuidance(on, t, on.points.back(), nullptr, &side)));
}

// Arrows a person has put right are shown; once the map says something else, the map is.
TEST(guidance_reviewed_lanes_until_the_map_changes) {
  const std::string who = "\tKartaView 1\t2026-06-28\tP. Smith\t2026-12-27\n";
  const auto use = [&](const std::string& painted, const std::string& file) {
    FakeTags t;
    t.way(1, {{"highway", "primary"}, {"ref", "A6"}, {"oneway", "yes"}, {"lanes", "3"}, {"turn:lanes", painted}});
    t.way(2, {{"highway", "primary"}, {"ref", "A6"}});
    t.way(3, {{"highway", "secondary"}, {"name", "Side Road"}});
    auto r = route({at(180, 900), kC, at(90, 500)}, {1, 3});
    r.exits[1] = {{2, 0.0}};
    r.choices[1] = 2;
    const auto side = dm::Roadside::parse(file);
    const auto g = dm::buildGuidance(r, t, r.points.back(), nullptr, &side);
    return g.steps.size() > 1 && !g.steps[1].lanes.usual ? g.steps[1].lanes.use : std::vector<bool>{};
  };
  const std::string fix = "A\t1\t10\t11\tone\tthrough|through|right\tthrough|right|right" + who;
  CHECK(use("through|through|right", "") == std::vector<bool>({false, false, true}));
  CHECK(use("through|through|right", fix) == std::vector<bool>({false, true, true}));
  CHECK(use("through|through;right|right", fix) == std::vector<bool>({false, true, true}));  // the map's own
  CHECK(use("left;through|through|right", fix) == std::vector<bool>({false, false, true}));
  // Paint that is not there is taken away, and paint the map does not have is added.
  CHECK(use("through|through|right", "A\t1\t10\t11\tone\tthrough|through|right\t-" + who).empty());
  CHECK(use("", "A\t1\t10\t11\tone\t-\tthrough|through|right" + who) == std::vector<bool>({false, false, true}));
}

// A bus lane is there to be counted, never to be used; a road where only it differs has nothing to choose.
TEST(guidance_bus_lane_is_never_one_to_use) {
  const auto left = dm::lanesTo("bus|left;through|through", -90.0, {0.0});
  CHECK(left.use == std::vector<bool>({false, true, false}));
  CHECK_EQ(dm::laneAdvice(left), std::string("Use the middle lane"));
  CHECK(dm::lanesTo("bus|right|right", 90.0, {0.0}).use.empty());
  const auto side = dm::Roadside::parse("O\t1\tbus|through|through\nO\t2\tbus|through|right\nO\t3\t-\n");
  CHECK(side.oneWayLanes(1) && *side.oneWayLanes(1) == "bus|through|through");
  CHECK(side.oneWayLanes(3) && side.oneWayLanes(3)->empty());
  CHECK(side.oneWayLanes(4) == nullptr);
  FakeTags t;
  for (int64_t id : {1, 2, 3}) t.way(id, {{"highway", "primary"}, {"ref", "A6"}, {"oneway", "yes"}, {"turn:lanes", id == 1 ? "through|through|through" : "through|through|right"}});
  t.way(9, {{"highway", "secondary"}, {"name", "Side Road"}});
  auto r = route({at(180, 900), at(180, 400), kC, at(0, 500)}, {1, 2, 3});
  r.exits[1] = {{9, 90.0}};
  r.exits[2] = {{9, 90.0}};
  r.choices[1] = r.choices[2] = 2;
  const auto g = dm::buildGuidance(r, t, r.points.back(), nullptr, &side);
  // At the first side road every car lane goes on; at the second the right one does not, and the left one we are in does.
  CHECK_EQ(g.passes.size(), static_cast<size_t>(1));
  if (!g.passes.empty()) {
    CHECK(g.passes[0].lanes.use == std::vector<bool>({false, true, false}));
    CHECK(!g.passes[0].say);
  }
}

// As Waze: 1 km on motorways and fast roads, 500 m elsewhere.
TEST(guidance_lanes_show_from_as_far_as_waze) {
  dm::RoadPiece m;
  m.refStyle = dm::RefStyle::Motorway;
  CHECK_NEAR(dm::laneRangeM(m, 70), 1000, 0.1);
  CHECK_NEAR(dm::laneRangeM(dm::RoadPiece{}, 60), 1000, 0.1);
  CHECK_NEAR(dm::laneRangeM(dm::RoadPiece{}, 30), 500, 0.1);
}

// Lanes are drawn on the road only where the map knows every one: one-way, counted, and with arrows for each.
TEST(guidance_draws_lanes_only_where_all_are_known) {
  const auto decks = [](const char* oneway, const char* lanes) {
    FakeTags t;
    t.way(1, {{"highway", "primary"}, {"name", "Bath Road"}, {"oneway", oneway}, {"lanes", lanes}, {"turn:lanes", "left|through|through;right"}});
    t.way(2, {{"highway", "secondary"}, {"name", "Side Road"}});
    auto r = route({at(180, 400), kC, at(270, 300)}, {1, 2});
    r.exits[1] = {{1, 0.0}};
    r.choices[1] = 2;
    return dm::buildGuidance(r, t, r.points.back()).decks;
  };
  const auto d = decks("yes", "3");
  CHECK_EQ(d.size(), static_cast<size_t>(1));
  if (!d.empty()) {
    CHECK(d[0].lanes.use == std::vector<bool>({true, false, false}));
    CHECK_NEAR(d[0].toM, 400, 2);
    CHECK_NEAR(d[0].fromM, 260, 2);
  }
  CHECK(decks("yes", "2").empty());  // two lanes, three arrows: one of them is wrong
  CHECK(decks("no", "3").empty());
}
