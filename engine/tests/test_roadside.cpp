#include <cmath>

#include "check.hpp"
#include "dm/guidance.hpp"
#include "dm/roadside.hpp"
#include "dm/way_tags.hpp"

namespace {
const dm::LatLon kStart{53.40, -2.20};
dm::LatLon north(double m) { return dm::destination(kStart, 0, m); }

std::string line(const char* kind, dm::LatLon p, const std::string& rest) {
  char b[120];
  std::snprintf(b, sizeof b, "%s\t%.6f\t%.6f\t%s\n", kind, p.lat, p.lon, rest.c_str());
  return b;
}
std::string zone(dm::LatLon a, dm::LatLon b) {
  char t[120];
  std::snprintf(t, sizeof t, "Z\t%.6f\t%.6f\t%.6f\t%.6f\t50\n", a.lat, a.lon, b.lat, b.lon);
  return t;
}
dm::Route straight(bool reverse = false) {
  dm::Route r;
  for (int i = 0; i <= 20; ++i) r.points.push_back(north((reverse ? 20 - i : i) * 100.0));
  r.ways.assign(20, 1);
  for (int i = 0; i <= 20; ++i) r.nodeIds.push_back(i);
  r.elapsedS.assign(21, 0.0);
  return r;
}
class OneRoad : public dm::TagSource {
 public:
  const dm::Tags* way(int64_t) const override { return &road_; }
  const dm::Tags* node(int64_t id) const override { return id == 5 ? &camera_ : id == 12 ? &cushion_ : nullptr; }

 private:
  dm::Tags road_{{{"highway", "primary"}, {"name", "Stockport Road"}, {"maxspeed", "30 mph"}}};
  dm::Tags camera_{{{"highway", "speed_camera"}}};
  dm::Tags cushion_{{{"traffic_calming", "cushion"}}};
};
}  // namespace

TEST(roadside_cameras_on_the_route_and_not_beside_it) {
  const auto side = dm::Roadside::parse("# note\n" + line("C", north(700), "0\t0\t30") +
                                        line("C", north(1200), "180\t1\t30") +                           // for the other way
                                        line("C", dm::destination(north(900), 90, 40), "0\t0\t30") +    // the next road over
                                        line("C", north(1500), "90\t0\t30") +                            // on a road that crosses
                                        "X\tsomething newer\n");
  CHECK_EQ(side.cameraCount(), static_cast<size_t>(4));
  OneRoad t;
  const auto up = dm::buildGuidance(straight(), t, north(2000), nullptr, &side);
  CHECK_EQ(up.camerasAtM.size(), static_cast<size_t>(2));  // the one on the road (500 m) and the one beside it
  if (up.camerasAtM.size() == 2) {
    CHECK(std::fabs(up.camerasAtM[0] - 500) < 2);
    CHECK(std::fabs(up.camerasAtM[1] - 700) < 2);
  }
  CHECK_EQ(up.humpsAtM.size(), static_cast<size_t>(1));  // a speed cushion is a bump
  const auto down = side.camerasOn(straight(true), up.pointAtM);
  CHECK_EQ(down.size(), static_cast<size_t>(2));  // 1200 m (its own way) and 700 m (both ways)
}

TEST(roadside_lanes_facing_the_driver_on_a_two_way_road) {
  const auto side = dm::Roadside::parse("L\t7\t100\t200\tleft|through;right\t-\nL\t8\t5\t5\tleft|right\tleft|right\n");
  CHECK_EQ(side.laneRoadCount(), static_cast<size_t>(2));
  CHECK_EQ(side.lanesTowards(7, 200), std::string("left|through;right"));
  CHECK(side.lanesTowards(7, 100).empty());  // nothing painted that way
  CHECK(side.lanesTowards(7, 150).empty());  // part way along: not the junction the arrows are for
  CHECK(side.lanesTowards(8, 5).empty());    // a loop has no ends
  CHECK(side.lanesTowards(9, 200).empty());
}

TEST(roadside_average_zone_is_measured_one_way) {
  const auto side = dm::Roadside::parse(zone(north(400), north(1600)));
  OneRoad t;
  const auto g = dm::buildGuidance(straight(), t, north(2000), nullptr, &side);
  CHECK_EQ(g.averageFromM.size(), static_cast<size_t>(1));
  CHECK(!g.pieces[2].averageZone);
  CHECK(g.pieces[8].averageZone);
  CHECK(!g.pieces[17].averageZone);
  CHECK(side.zonesOn(straight(true), g.pointAtM).empty());  // end first, start last: not this way
}

TEST(roadside_signs_over_the_lanes_and_checked_counts) {
  const auto side = dm::Roadside::parse("D\t3995252\t4\t1 3\nD\t5\t3\t\nN\t1539571883\t11920717658\t3\t4\t350\n");
  CHECK_EQ(side.signsPart(3995252, 4, 1), 1);
  CHECK_EQ(side.signsPart(3995252, 4, 2), -1);
  CHECK_EQ(side.signsPart(3995252, 5, 1), 0);  // told for another number of lanes
  CHECK_EQ(side.signsPart(5, 3, 1), -1);
  CHECK_EQ(side.signsPart(6, 3, 1), 0);
  const auto* n = side.checkedCount(1539571883);
  CHECK(n && n->lastNode == 11920717658 && n->was == 3 && n->lanes == 4 && n->lastM == 350.0);
  CHECK(side.checkedCount(6) == nullptr);
}

// Lanes put right after a check: only with a source, its date, who looked and when, and only while the map says what it said.
TEST(roadside_reviewed_lanes_need_a_person_and_the_same_map) {
  const std::string who = "\tKartaView 1\t2026-06-28\tP. Smith\t2026-12-27\n";
  const auto two = dm::Roadside::parse("A\t7\t100\t200\tforward\tleft|right\tleft|through;right" + who + "A\t8\t1\t2\tbackward\t-\tleft|right" + who +
                                       "A\t9\t1\t2\tforward\tleft|left\tleft|right" + who + "L\t7\t100\t200\tleft|right\t-\nL\t9\t1\t2\tthrough|right\t-\n");
  CHECK_EQ(two.lanesTowards(7, 200), std::string("left|through;right"));
  CHECK_EQ(two.lanesTowards(8, 1), std::string("left|right"));  // the map had none
  CHECK(two.lanesTowards(8, 2).empty());
  CHECK_EQ(two.lanesTowards(9, 2), std::string("through|right"));  // changed on the map since: the map wins
  const auto one = dm::Roadside::parse("A\t1\t10\t11\tone\t-\tleft|right" + who + "A\t2\t10\t11\tcount\t3\t4" + who);
  CHECK(one.reviewedOneWay(1) && one.reviewedOneWay(1)->now == "left|right" && one.reviewedOneWay(1)->was.empty());
  CHECK(one.checkedCount(2) && one.checkedCount(2)->lanes == 4);
  // A machine's guess, or half a line, is not read: no reviewer, no day, no source.
  for (const char* bad : {"\tKartaView 1\t2026-06-28\t\t2026-12-27\n", "\tKartaView 1\t2026-06-28\tP. Smith\n", "\t \t2026-06-28\tP. Smith\t2026-12-27\n",
                          "\tKartaView 1\tsummer\tP. Smith\t2026-12-27\n", "\tKartaView 1\t2026-06-28\tP. Smith\ttoday\n"})
    CHECK(dm::Roadside::parse(std::string("A\t1\t10\t11\tone\t-\tleft|right") + bad).reviewedOneWay(1) == nullptr);
}
