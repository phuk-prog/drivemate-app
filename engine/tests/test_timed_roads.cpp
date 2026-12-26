#include "check.hpp"
#include "dm/navigator.hpp"
#include "dm/road_rules.hpp"
#include "dm/timed_roads.hpp"
#include "tiny_core.hpp"

using dm::dayOf;
using dm::ShutHours;

namespace {
int64_t utc(int y, int m, int d, int hour, int minute) { return dayOf(y, m, d) * 86400 + hour * 3600 + minute * 60; }
bool openAt(const ShutHours& h, int64_t t) { return h.open(t, t); }

struct NoTags : dm::TagSource {
  dm::Tags road;
  NoTags() { road = dm::Tags(std::vector<std::pair<std::string, std::string>>{{"highway", "residential"}, {"name", "Some Street"}, {"maxspeed", "30 mph"}}); }
  const dm::Tags* way(int64_t) const override { return &road; }
  const dm::Tags* node(int64_t) const override { return nullptr; }
};

// A square mile: the main road goes round three sides of it (way 1 to 3), School Lane (way 9) straight across, and joins the
// main road part-way along, where the core has no junction.
const std::vector<dmtest::TinyNode> kNodes = {{1, 51.500, -1.030}, {2, 51.500, -1.000}, {3, 51.515, -1.000}, {4, 51.515, -0.980},
                                              {5, 51.500, -0.980}, {6, 51.500, -0.950}, {7, 51.500, -1.004}, {8, 51.500, -0.976}, {9, 51.500, -0.990}};
std::unique_ptr<dm::RoutingCore> town() {
  return dm::RoutingCore::open(dmtest::tinyCore("/tmp/dm_test_town.dmcore", kNodes, {{1, {1, 7, 2}}, {2, {2, 3, 4, 5}}, {3, {5, 8, 6}}}));
}
std::string lane(const std::string& hours, const std::string& flags = "", const std::string& more = "", const std::string& dirs = "3") {
  return "V\t1\t20000\nP\t9\t" + dirs + "\t" + flags + "\t0\t100000\t100000\t" + hours + "\t2,51500000,-1000000 9,0,10000 5,0,10000\n" + more;
}
const dm::LatLon kWest{51.500, -1.025}, kEast{51.500, -0.955}, kSchool{51.5001, -0.992};
const std::string kSchoolHours = "31;495-555+31;885-945";  // Mo-Fr 08:15-09:15, 14:45-15:45

bool across(const dm::Route& r) { return std::count(r.ways.begin(), r.ways.end(), 9) > 0; }
dm::Route plan(const dm::RoutingCore& core, dm::LatLon a, dm::LatLon b, int64_t at) {
  dm::RouteOptions o;
  o.departUtcS = at;
  return core.routes(a, b, o).front();
}
}  // namespace

TEST(uk_clock_and_summer_time) {
  const auto winter = dm::UkTime::at(utc(2026, 12, 26, 12, 0)), summer = dm::UkTime::at(utc(2026, 7, 1, 12, 0));
  CHECK_EQ(winter.minute, 720);
  CHECK_EQ(summer.minute, 780);
  // 29 March 2026: 00:59 is followed by 02:00. 25 October: 01:59 by 01:00 again.
  CHECK_EQ(dm::UkTime::at(utc(2026, 3, 29, 0, 59)).minute, 59);
  CHECK_EQ(dm::UkTime::at(utc(2026, 3, 29, 1, 0)).minute, 120);
  CHECK_EQ(dm::UkTime::at(utc(2026, 10, 25, 0, 59)).minute, 119);
  CHECK_EQ(dm::UkTime::at(utc(2026, 10, 25, 1, 0)).minute, 60);
  CHECK(dm::UkTime::at(utc(2026, 6, 30, 23, 30)).day == dayOf(2026, 7, 1));
}

TEST(bank_holidays) {
  using dm::bankHoliday, dm::Holiday;
  for (const auto& [y, m, d] : {std::tuple{2026, 1, 1}, {2026, 4, 3}, {2026, 5, 4}, {2026, 5, 25}, {2026, 12, 25}, {2026, 12, 28}, {2027, 12, 27}, {2027, 12, 28}, {2028, 1, 3}})
    CHECK(bankHoliday(dayOf(y, m, d)) == Holiday::All);
  // In a part of the country only.
  for (const auto& [y, m, d] : {std::tuple{2026, 4, 6}, {2026, 8, 31}, {2026, 8, 3}, {2026, 1, 2}, {2026, 7, 13}, {2026, 11, 30}, {2026, 3, 17}}) CHECK(bankHoliday(dayOf(y, m, d)) == Holiday::Some);
  for (const auto& [y, m, d] : {std::tuple{2026, 12, 29}, {2026, 4, 7}, {2026, 5, 11}, {2026, 9, 7}, {2026, 6, 1}}) CHECK(bankHoliday(dayOf(y, m, d)) == Holiday::No);
}

TEST(when_a_road_is_open) {
  const auto school = ShutHours::read(kSchoolHours);
  CHECK(openAt(school, utc(2026, 11, 10, 8, 14)));
  CHECK(!openAt(school, utc(2026, 11, 10, 8, 15)));
  CHECK(!openAt(school, utc(2026, 11, 10, 9, 14)));
  CHECK(openAt(school, utc(2026, 11, 10, 9, 15)));
  CHECK(openAt(school, utc(2026, 11, 14, 8, 30)));   // Saturday
  CHECK(!openAt(school, utc(2026, 6, 9, 7, 30)));    // 08:30 in summer time
  CHECK(openAt(school, utc(2026, 6, 9, 8, 30)));     // and 09:30
  CHECK(!openAt(school, utc(2026, 5, 4, 7, 30)));    // a bank holiday that the sign does not leave out
  CHECK(!school.open(utc(2026, 11, 10, 8, 0), utc(2026, 11, 10, 8, 20)));  // it may shut before the car is through
  CHECK(!school.open(utc(2026, 11, 10, 8, 0), utc(2026, 11, 10, 10, 0)));
  // Not on bank holidays: open on one that the whole country has, shut on one that only a part of it has.
  const auto notPh = ShutHours::read("287;480-1080");
  CHECK(openAt(notPh, utc(2026, 5, 4, 9, 0)));
  CHECK(!openAt(notPh, utc(2026, 8, 31, 9, 0)));
  CHECK(!openAt(notPh, utc(2026, 5, 5, 9, 0)));
  // Also on bank holidays.
  const auto alsoPh = ShutHours::read("192;480-1080");
  CHECK(!openAt(alsoPh, utc(2026, 5, 4, 9, 0)) && !openAt(alsoPh, utc(2026, 8, 31, 9, 0)) && openAt(alsoPh, utc(2026, 5, 5, 9, 0)));
  // Past midnight, and into the next day.
  const auto night = ShutHours::read("16;1320-360");  // Friday 22:00 to Saturday 06:00
  CHECK(!openAt(night, utc(2026, 11, 14, 3, 0)) && openAt(night, utc(2026, 11, 13, 3, 0)));
  // Shut except at some times.
  const auto evening = ShutHours::read("/127;1080-600");  // open 18:00-10:00
  CHECK(openAt(evening, utc(2026, 11, 10, 20, 0)) && openAt(evening, utc(2026, 11, 10, 5, 0)) && !openAt(evening, utc(2026, 11, 10, 12, 0)));
  CHECK(evening.open(utc(2026, 11, 10, 23, 50), utc(2026, 11, 11, 0, 20)));
  CHECK(!evening.open(utc(2026, 11, 10, 9, 50), utc(2026, 11, 10, 10, 5)));
  // A time of year.
  const auto summer = ShutHours::read("127;600-1080;0320-1031");
  CHECK(!openAt(summer, utc(2026, 7, 1, 11, 0)) && openAt(summer, utc(2026, 12, 1, 11, 0)));
  // What is not understood is shut.
  for (const char* bad : {"", "nonsense", "31;", "0;1-2", "31;495-555+x", "31;495-555/", "31;9999-3"}) CHECK(!openAt(ShutHours::read(bad), utc(2026, 11, 10, 12, 0)));
}

TEST(a_school_street_is_used_when_it_is_open) {
  const auto core = town();
  CHECK(!across(plan(*core, kWest, kEast, utc(2026, 11, 10, 11, 0))));  // without the file, as before
  core->setTimed(dm::TimedRoads::read(lane(kSchoolHours)));
  CHECK(!across(plan(*core, kWest, kEast, 0)));  // nor without a time
  const auto open = plan(*core, kWest, kEast, utc(2026, 11, 10, 11, 0));
  CHECK(across(open));
  CHECK_EQ(open.timed.size(), size_t{1});
  CHECK_EQ(open.points.size(), open.nodeIds.size());
  CHECK_EQ(open.points.size(), open.ways.size() + 1);
  CHECK(open.metres < 5200 && open.metres > 4600);
  CHECK(!across(plan(*core, kWest, kEast, utc(2026, 11, 10, 8, 30))));
  CHECK(!across(plan(*core, kWest, kEast, utc(2026, 11, 10, 8, 12))));  // open now, shut by the time the car is there
  CHECK(!across(plan(*core, kWest, kEast, utc(2026, 11, 10, 9, 10))));  // the car could be early
  CHECK(across(plan(*core, kWest, kEast, utc(2026, 11, 14, 8, 30))));   // Saturday
  // Where it joins, the driver sees the main road going on, too.
  const int at = open.timed[0].fromPoint;
  CHECK(open.choices.at(at) >= 2 && !open.exits.at(at).empty());
  // The other way as well; not where it is one-way, or where a sign forbids the turn.
  CHECK(across(plan(*core, kEast, kWest, utc(2026, 11, 10, 11, 0))));
  core->setTimed(dm::TimedRoads::read(lane(kSchoolHours, "", "", "1")));
  CHECK(!across(plan(*core, kEast, kWest, utc(2026, 11, 10, 11, 0))));
  for (const char* rule : {"B\t2\t1\t9\n", "B\t0\t1\t9\n", "B\t5\t9\t3\n", "O\t2\t1\t2\n", "B\t2\t1\t0\n"}) {
    core->setTimed(dm::TimedRoads::read(lane(kSchoolHours, "", rule)));
    CHECK(!across(plan(*core, kWest, kEast, utc(2026, 11, 10, 11, 0))));
  }
  core->setTimed(dm::TimedRoads::read(lane(kSchoolHours, "", "O\t2\t1\t9\n")));
  CHECK(across(plan(*core, kWest, kEast, utc(2026, 11, 10, 11, 0))));
  // Bollards at one end.
  std::string cut = lane(kSchoolHours);
  cut.replace(cut.find(" 5,0,"), 5, " -5,0,");
  core->setTimed(dm::TimedRoads::read(cut));
  CHECK(!across(plan(*core, kWest, kEast, utc(2026, 11, 10, 11, 0))));
}

TEST(a_trip_to_a_school_street) {
  const auto core = town();
  core->setTimed(dm::TimedRoads::read(lane(kSchoolHours)));
  const auto open = plan(*core, kWest, kSchool, utc(2026, 11, 10, 11, 0));
  CHECK(across(open) && open.endShortM < 15);
  CHECK(!across(plan(*core, kWest, kSchool, utc(2026, 11, 10, 8, 30))));
  const auto away = plan(*core, kSchool, kEast, utc(2026, 11, 10, 11, 0));
  CHECK(across(away) && away.startShortM < 15);
  // "Access only" at those times: to a place on it, but not through.
  core->setTimed(dm::TimedRoads::read(lane(kSchoolHours, "d")));
  CHECK(across(plan(*core, kWest, kSchool, utc(2026, 11, 10, 8, 30))));
  CHECK(!across(plan(*core, kWest, kEast, utc(2026, 11, 10, 8, 30))));
}

TEST(a_closed_or_forbidden_timed_road_is_not_used) {
  const auto core = town();
  core->setTimed(dm::TimedRoads::read(lane(kSchoolHours)));
  dm::RouteOptions o;
  o.departUtcS = utc(2026, 11, 10, 11, 0);
  o.live = core->liveRoads({{{{51.5, -1.0}, {51.5, -0.98}}, 0, true}});
  CHECK(!across(core->routes(kWest, kEast, o).front()));
  // A width limit on it, for a van that is too wide.
  const auto rules = dm::RoadRules::read("V\t1\t2026-12-20\t2026-12-26\nR\t9\tW\t2.0\t31\t\t\n");
  rules->bind(*core, "");
  o.live = rules->roads({dm::Vehicle::Van, 2.6, 2.1, 6, 3.5}, kWest, 1440 + 660);
  CHECK(o.live != nullptr && !across(core->routes(kWest, kEast, o).front()));
  o.live = rules->roads({}, kWest, 1440 + 660);
  CHECK(across(core->routes(kWest, kEast, o).front()));
}

TEST(a_turn_banned_at_times) {
  // Straight on from road 1 into road 5 is banned from 16:00 to 19:00; the core has it banned all day.
  const auto core = dm::RoutingCore::open(dmtest::tinyCore("/tmp/dm_test_turn.dmcore", kNodes, {{1, {1, 2}}, {2, {2, 3, 4, 5}}, {5, {2, 9, 5}}, {3, {5, 8, 6}}}, {{1, 5}}));
  auto direct = [](const dm::Route& r) { return std::count(r.ways.begin(), r.ways.end(), 5) > 0; };
  CHECK(!direct(plan(*core, kWest, kEast, utc(2026, 11, 10, 11, 0))));
  core->setTimed(dm::TimedRoads::read("V\t1\t20000\nT\t2\t1\t5\t127;960-1140\t51500000\t-1000000\n"));
  const auto r = plan(*core, kWest, kEast, utc(2026, 11, 10, 11, 0));
  CHECK(direct(r) && r.timed.size() == 1 && r.ways.size() + 1 == r.points.size());
  CHECK(!direct(plan(*core, kWest, kEast, utc(2026, 11, 10, 17, 0))));
  CHECK(direct(plan(*core, kEast, kWest, utc(2026, 11, 10, 17, 0))));  // the other way was never banned
}

TEST(the_drive_leaves_a_street_that_will_be_shut_after_all) {
  const auto core = town();
  core->setTimed(dm::TimedRoads::read(lane(kSchoolHours)));
  const NoTags tags;
  dm::Navigator nav(*core, tags);
  int64_t now = utc(2026, 11, 10, 11, 0);
  nav.setClock([&] { return now; });
  std::string why;
  CHECK(nav.start(kWest, kEast, 90, &why));
  CHECK(across(nav.route()));
  dm::GpsEstimate e;
  e.valid = true;
  e.speedMps = 10, e.headingDeg = 90, e.accuracyM = 5;
  for (int i = 0; i < 30; ++i) {
    e.t = i;
    e.pos = dm::destination(kWest, 90, 10.0 * i);
    CHECK(!nav.update(e).rerouted);
  }
  now = utc(2026, 11, 10, 14, 42);  // held up for hours: it shuts at 14:45
  bool changed = false;
  for (int i = 30; i < 60; ++i) {
    e.t = i;
    e.pos = dm::destination(kWest, 90, 10.0 * i);
    changed |= nav.update(e).rerouted;
  }
  CHECK(changed && !across(nav.route()));
  // Without a clock it is never used.
  dm::Navigator plain(*core, tags);
  CHECK(plain.start(kWest, kEast, 90, &why) && !across(plain.route()));
}
