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
