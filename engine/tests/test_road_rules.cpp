#include "check.hpp"
#include "dm/road_rules.hpp"

using dm::Hours;
using dm::RoadRules;
using dm::Vehicle;

TEST(hours_in_the_week) {
  const Hours school("31;495-555+31;885-945");  // Mo-Fr 08:15-09:15, 14:45-15:45
  const int tue = 1440, sat = 5 * 1440;
  CHECK(school.within(tue + 500, tue + 510));
  CHECK(!school.within(tue + 600, tue + 700));
  CHECK(school.within(tue + 600, tue + 900));  // could still be there when it starts
  CHECK(!school.within(sat + 500, sat + 510));
  const Hours night("127;1380-420");  // 23:00-07:00
  CHECK(night.within(tue + 60, tue + 60));
  CHECK(night.within(6 * 1440 + 1430, 6 * 1440 + 1435));
  CHECK(night.within(30, 30));  // Monday 00:30 belongs to Sunday night
  CHECK(!night.within(tue + 720, tue + 720));
  CHECK(Hours("").within(5, 5));
  CHECK(Hours("nonsense").within(5, 5));  // not understood: always in force
}

TEST(legal_speed_by_vehicle) {
  const Vehicle van{Vehicle::Van}, caravan{Vehicle::Caravan};
  Vehicle lorry{Vehicle::Lorry};
  lorry.weightT = 44;
  Vehicle small = lorry;
  small.weightT = 7.5;
  CHECK_EQ(dm::vehicleLimitMph({}, 70, true, true, false), 70);
  CHECK_EQ(dm::vehicleLimitMph(van, 60, false, false, false), 50);
  CHECK_EQ(dm::vehicleLimitMph(van, 70, false, true, false), 60);
  CHECK_EQ(dm::vehicleLimitMph(van, 70, true, true, false), 70);
  CHECK_EQ(dm::vehicleLimitMph(caravan, 70, true, true, false), 60);
  CHECK_EQ(dm::vehicleLimitMph(lorry, 60, false, false, false), 50);
  CHECK_EQ(dm::vehicleLimitMph(lorry, 60, false, false, true), 40);
  CHECK_EQ(dm::vehicleLimitMph(lorry, 70, true, true, true), 60);
  CHECK_EQ(dm::vehicleLimitMph(small, 60, false, false, true), 50);
  CHECK_EQ(dm::vehicleLimitMph(lorry, 30, false, false, false), 30);
  CHECK_EQ(dm::vehicleLimitMph(lorry, 0, false, false, false), 0);  // not known stays not known
  CHECK(dm::lowerLorryLimits({55.86, -4.25}) && dm::lowerLorryLimits({54.60, -5.93}) && dm::lowerLorryLimits({55.07, -3.60}));
  CHECK(!dm::lowerLorryLimits({54.89, -2.93}) && !dm::lowerLorryLimits({55.77, -2.00}) && !dm::lowerLorryLimits({54.97, -1.61}));
}

namespace {
const char* kRules =
    "V\t1\t2026-12-20\t2026-12-26\n"
    "Z\tcc\tCity\tall\t1800,0,1800,1800\t31;420-1080\t1225-0101\tnote\t51.0,-1.0 51.0,-0.9 51.1,-0.9 51.1,-1.0 51.0,-1.0\n"
    "Z\tcaz\tClean\tclean\t0,0,900,10000\t\t\t\t51.0,-1.0 51.0,-0.9 51.1,-0.9 51.1,-1.0 51.0,-1.0\n"
    "T\tbridge\tBridge\t155-420,0,?,?\t127;360-1320\tAuto Pay\n"
    "W\t7\tbridge\n"
    "R\t5\tH\t3.8\t31\t\t\n"
    "R\t5\tT\t7.5\t16\td\t\n"
    "R\t6\tX\t0\t31\t\t31;495-555\n"
    "R\t8\tW\t2.1\t31\t\t\n";

dm::Route drive() {
  dm::Route r;
  for (int i = 0; i < 6; ++i) {
    r.points.push_back({51.05, -1.05 + i * 0.02});
    r.elapsedS.push_back(i * 60.0);
  }
  r.ways = {4, 5, 6, 7, 8};
  return r;
}
}  // namespace

TEST(what_a_way_costs) {
  const auto rules = RoadRules::read(kRules);
  CHECK(rules != nullptr);
  const int tue9 = 1440 + 540, sun9 = 6 * 1440 + 540;
  Vehicle car;
  auto c = rules->charges(drive(), car, tue9, 612);
  CHECK_EQ(c.size(), size_t{2});  // the city, and the bridge
  CHECK_EQ(c[0].highPence, 1800);
  CHECK_EQ(c[1].lowPence, 155);
  CHECK_EQ(c[1].highPence, 420);
  CHECK_EQ(rules->charges(drive(), car, sun9, 612).size(), size_t{1});   // no city charge on a Sunday
  CHECK_EQ(rules->charges(drive(), car, tue9, 1228).size(), size_t{1});  // nor between Christmas and New Year
  Vehicle van{Vehicle::Van, 2.6, 2.05, 6, 3.5, false};
  c = rules->charges(drive(), van, tue9, 612);
  CHECK_EQ(c.size(), size_t{3});
  CHECK_EQ(c[2].highPence, -1);  // a charge, but not known how much
  Vehicle bike{Vehicle::Motorbike};
  CHECK(rules->charges(drive(), bike, tue9, 612).empty());
}

TEST(limits_a_vehicle_is_over) {
  const auto rules = RoadRules::read(kRules);
  const int tue = 1440 + 720, school = 1440 + 500;
  CHECK(rules->passed(drive(), {}, tue).empty());
  CHECK_EQ(rules->passed(drive(), {}, school).size(), size_t{1});  // the closed street, at the time it is closed
  Vehicle lorry{Vehicle::Lorry, 4.2, 2.55, 16, 44};
  const auto p = rules->passed(drive(), lorry, tue);
  CHECK_EQ(p.size(), size_t{3});
  int hard = 0;
  for (const auto& x : p) hard += !x.endsThere;
  CHECK_EQ(hard, 2);
  CHECK(RoadRules::read("something else") == nullptr);
}
