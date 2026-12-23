#include <cstdio>
#include <fstream>
#include <string>

#include "check.hpp"
#include "dm/routing_core.hpp"

namespace {
std::string tempFile(const std::string& name, const std::string& bytes) {
  const std::string path = "/tmp/dm_test_" + name;
  std::ofstream(path, std::ios::binary) << bytes;
  return path;
}

bool opens(const std::string& path, std::string* why) {
  try {
    dm::RoutingCore::open(path);
    return true;
  } catch (const dm::RoutingError& e) {
    *why = e.what();
    return false;
  }
}
}  // namespace

TEST(routing_core_refuses_missing_file) {
  std::string why;
  CHECK(!opens("/tmp/dm_test_does_not_exist.dmcore", &why));
  CHECK(why.find("Cannot open") != std::string::npos);
}

TEST(routing_core_refuses_wrong_format) {
  std::string why;
  CHECK(!opens(tempFile("bad_magic", std::string("NOTACORE") + std::string(64, '\0')), &why));
  CHECK(why.find("Unsupported") != std::string::npos);
}

TEST(routing_core_refuses_truncated_file) {
  std::string why;
  // A plausible header (1 segment, cell size 1000) and nothing after it.
  std::string h = "DMCORE03";
  auto put = [&](int32_t v) { h.append(reinterpret_cast<const char*>(&v), 4); };
  for (int32_t v : {1, 2, 1, 0, 0, 0, 0, 1000, 0}) put(v);
  CHECK(!opens(tempFile("truncated", h), &why));
  CHECK(why.find("incomplete") != std::string::npos);
}

// A stop joins two legs: the shared point is kept once, times and distances
// add up, and the second leg's exits and choices move to the joined indexes.
TEST(join_routes_keeps_the_stop_once_and_shifts_the_second_leg) {
  using namespace dm;
  Route a;
  a.points = {{51.0, -1.0}, {51.0, -0.9}, {51.0, -0.8}};  // ends at the stop
  a.nodeIds = {1, 2, 3};
  a.ways = {10, 10};
  a.elapsedS = {0.0, 60.0, 120.0};
  a.metres = 2000.0;
  a.seconds = 120.0;
  a.endShortM = 5.0;
  Route b;
  b.points = {{51.0, -0.8}, {51.1, -0.8}, {51.2, -0.8}};  // starts at the stop
  b.nodeIds = {3, 4, 5};
  b.ways = {20, 20};
  b.elapsedS = {0.0, 90.0, 180.0};
  b.exits[1] = {RouteExit{30, 90.0}};
  b.choices[1] = 2;
  b.metres = 3000.0;
  b.seconds = 180.0;
  b.startShortM = 4.0;
  b.endShortM = 7.0;
  const Route r = joinRoutes(a, b);
  CHECK_EQ(r.points.size(), 5u);  // 3 + 3 - 1 shared
  CHECK_EQ(r.nodeIds.size(), 5u);
  CHECK_EQ(r.ways.size(), 4u);
  CHECK_EQ(r.nodeIds[2], int64_t{3});
  CHECK_EQ(r.nodeIds[3], int64_t{4});
  CHECK(r.elapsedS[2] == 120.0);
  CHECK(r.elapsedS[3] == 120.0 + 90.0);
  CHECK(r.elapsedS[4] == 120.0 + 180.0);
  CHECK(r.metres == 5000.0);
  CHECK(r.seconds == 300.0);
  CHECK(r.endShortM == 7.0);
  // b's junction at its point 1 is point 3 in the joined route.
  CHECK(r.exits.count(3) == 1);
  CHECK(r.exits.at(3)[0].way == 30);
  CHECK(r.choices.at(3) == 2);
}
