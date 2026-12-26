#include <cmath>
#include <cstring>
#include <fstream>

#include "check.hpp"
#include "dm/charging.hpp"
#include "dm/doors.hpp"
#include "dm/energy.hpp"
#include "dm/terrain.hpp"
#include "tiny_core.hpp"

using dm::LatLon;

namespace {

// A hill of 100 m half way along a kilometre or so, as terrain.py writes it: one block.
std::string hillFile(const std::string& path) {
  std::string f = "DMHILL01";
  const auto put = [&](auto v) { f.append(reinterpret_cast<const char*>(&v), sizeof v); };
  for (const double v : {51.49, -1.02, 0.0018, 0.003}) put(v);
  for (const int32_t v : {64, 64, 64, 1, 1, 0}) put(v);
  for (int r = 0; r < 64; ++r)
    for (int c = 0; c < 64; ++c) put(static_cast<int16_t>(r == 63 ? -32768 : 4 * std::max(0, 100 - 10 * std::abs(c - 10))));
  std::ofstream(path, std::ios::binary) << f;
  return path;
}

// From the west to the east: straight on, short and slow, or round by the north, longer and fast.
std::unique_ptr<dm::RoutingCore> twoWays() {
  return dm::RoutingCore::open(dmtest::tinyCore("/tmp/dm_test_two_ways.dmcore",
                                                {{1, 51.5, -1.010}, {2, 51.5, -1.000}, {3, 51.5, -0.980}, {4, 51.5, -0.970}, {5, 51.505, -0.990}},
                                                {{10, {1, 2}}, {11, {2, 3}, false, 16}, {12, {2, 5}, false, 96}, {13, {5, 3}, false, 96}, {14, {3, 4}}}));
}

}  // namespace

TEST(the_shortest_way_is_searched_for) {
  const auto core = twoWays();
  dm::RouteOptions o;
  const LatLon from{51.5, -1.008}, to{51.5, -0.972};
  const double quick = core->routes(from, to, o).front().metres;
  o.goal = dm::RouteGoal::Shortest;
  const dm::Route r = core->routes(from, to, o).front();
  CHECK(r.goal == dm::RouteGoal::Shortest);
  CHECK(r.metres < quick - 200);
}

TEST(the_least_fuel_says_what_it_is) {
  const auto core = twoWays();
  dm::RouteOptions o;
  o.goal = dm::RouteGoal::LeastFuel;
  o.energy = std::make_shared<const dm::EnergyModel>();
  const dm::Route r = core->routes({51.5, -1.008}, {51.5, -0.972}, o).front();
  CHECK(r.goal == dm::RouteGoal::LeastFuel);
}

TEST(energy_climbs_and_speed_cost_more) {
  const dm::EnergyModel m;
  CHECK(m.joules(1000, 25, 50) > m.joules(1000, 25, 0));
  CHECK(m.perMetre(31) > m.perMetre(20));
  CHECK(m.leastPerMetre() <= m.perMetre(12) && m.leastPerMetre() <= m.perMetre(25));
  CHECK(m.joules(100, 10, -50) == 0.0);  // braked away
  CHECK(dm::EnergyModel::of({}, true).joules(100, 10, -50) < 0.0);
}

TEST(terrain_between_its_points) {
  const auto t = dm::Terrain::open(hillFile("/tmp/dm_test_hill.dmhill"));
  CHECK(t != nullptr);
  CHECK(std::fabs(t->heightM({51.5, -1.02 + 10 * 0.003}) - 100) < 0.5);
  CHECK(std::fabs(t->heightM({51.5, -1.02 + 10.5 * 0.003}) - 95) < 0.5);
  CHECK(std::isnan(t->heightM({50.0, -1.0})));
  CHECK(dm::Terrain::open("/tmp/dm_test_no_such.dmhill") == nullptr);
  std::ofstream("/tmp/dm_test_short.dmhill", std::ios::binary) << "DMHILL01 not enough of it";
  CHECK(dm::Terrain::open("/tmp/dm_test_short.dmhill") == nullptr);
}

TEST(doors_by_name_and_place) {
  const auto d = dm::Doors::parse("# x\n51.50000\t-1.00000\tSt Mary's Hospital\t51.50100\t-1.00000\td\n51.50000\t-1.00000\tSt Mary's Hospital\t51.50000\t-1.00200\tm\nbroken line\n");
  CHECK(d->size() == 1);
  const auto of = d->of("St Mary's Hospital", {51.5003, -1.0});
  CHECK(of.size() == 2 && of[0].kind == dm::Door::Main);
  CHECK(d->of("Another Hospital", {51.5, -1.0}).empty());
  CHECK(d->of("St Mary's Hospital", {51.6, -1.0}).empty());
}

TEST(charging_only_where_plug_and_power_are_known) {
  const auto core = twoWays();
  const auto list = dm::parseChargers("51.50000\t-0.99900\tA\tNet\t50\t0\t0\t2\t2026-01-01\t24/7\n51.50000\t-0.98100\tB\tNet\t-1\t0\t0\t2\t\t\n");
  CHECK(list.size() == 2);
  dm::BatteryOf b;
  b.fullM = 200'000;
  dm::RouteOptions o;
  CHECK(dm::planCharging(*core, {51.5, -1.008}, {51.5, -0.972}, o, list, b, nullptr).state == dm::ChargePlan::NotNeeded);
  b.fullM = 20'000, b.nowShare = 0.25;  // some 2 km before the reserve is touched
  const auto plan = dm::planCharging(*core, {51.5, -1.008}, {51.5, -0.972}, o, list, b, nullptr);
  for (const auto& s : plan.stops) CHECK(s.charger == 0 && s.leaveShare > s.arriveShare && s.arriveShare >= b.reserveShare - 0.03);
  if (plan.state == dm::ChargePlan::Planned) CHECK(plan.endShare >= b.reserveShare - 0.03);
  CHECK(dm::planCharging(*core, {51.5, -1.008}, {51.5, -0.972}, o, {}, b, nullptr).stops.empty());
}
