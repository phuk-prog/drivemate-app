#include "check.hpp"
#include "dm/walking.hpp"
#include "tiny_core.hpp"

using dm::LatLon;
using dm::WalkPaths;
using dm::WalkRoute;

namespace {
struct Path { int kind; std::vector<LatLon> points; };

int32_t unit(double d) { return static_cast<int32_t>(std::lround(d * 1e5)); }

// As walk_paths.py writes it.
std::string walkFile(const std::string& path, const std::vector<Path>& paths, const std::vector<int64_t>& notOnFoot = {}) {
  std::map<int64_t, std::string> cells;
  std::map<int64_t, std::pair<int32_t, int32_t>> last;
  auto varint = [](std::string& s, uint32_t v) {
    for (; v > 127; v >>= 7) s += static_cast<char>((v & 127) | 128);
    s += static_cast<char>(v);
  };
  auto zigzag = [&](std::string& s, int32_t v) { varint(s, static_cast<uint32_t>(v) << 1 ^ static_cast<uint32_t>(v >> 31)); };
  int32_t points = 0;
  for (const Path& p : paths) {
    const int64_t y = (unit(p.points[0].lat) + 9'000'000) / 1000, x = (unit(p.points[0].lon) + 18'000'000) / 1000, key = y << 32 | x;
    auto [it, fresh] = last.try_emplace(key, static_cast<int32_t>(y * 1000 - 9'000'000), static_cast<int32_t>(x * 1000 - 18'000'000));
    std::string& s = cells[key];
    varint(s, static_cast<uint32_t>(p.points.size() - 2) << 2 | static_cast<uint32_t>(p.kind));
    auto at = it->second;
    for (size_t i = 0; i < p.points.size(); ++i) {
      const int32_t a = unit(p.points[i].lat), b = unit(p.points[i].lon);
      zigzag(s, a - at.first), zigzag(s, b - at.second);
      at = {a, b};
      if (i == 0) it->second = at;
      ++points;
    }
  }
  std::string f = "DMWALK01";
  auto i32 = [&](int32_t v) { f.append(reinterpret_cast<const char*>(&v), 4); };
  auto i64 = [&](int64_t v) { f.append(reinterpret_cast<const char*>(&v), 8); };
  for (const int32_t v : {20000, static_cast<int32_t>(cells.size()), static_cast<int32_t>(notOnFoot.size()), 1000, points}) i32(v);
  for (const auto& [k, s] : cells) i64(k);
  int32_t at = 0;
  for (const auto& [k, s] : cells) i32(at), at += static_cast<int32_t>(s.size());
  i32(at);
  for (const int64_t w : notOnFoot) i64(w);
  for (const auto& [k, s] : cells) f += s;
  std::ofstream(path, std::ios::binary) << f;
  return path;
}

// A grid of streets 400 m apart; a park in the middle square with a path across it, and a motorway along the south.
std::unique_ptr<dm::RoutingCore> streets() {
  std::vector<dmtest::TinyNode> nodes;
  for (int r = 0; r < 7; ++r)
    for (int c = 0; c < 7; ++c) nodes.push_back({r * 10 + c + 1, 51.5 + r * 0.0036, -1.0 + c * 0.0058});
  std::vector<dmtest::TinyRoad> roads;
  int64_t way = 100;
  for (int r = 0; r < 7; ++r)
    for (int c = 0; c < 7; ++c) {
      if (c < 6) roads.push_back({way++, {r * 10 + c + 1, r * 10 + c + 2}, r == 0, 48, r == 0 ? 1 : 0});
      if (r < 6) roads.push_back({way++, {r * 10 + c + 1, r * 10 + c + 11}});
    }
  return dm::RoutingCore::open(dmtest::tinyCore("/tmp/dm_test_streets.dmcore", nodes, roads));
}
LatLon corner(int r, int c) { return {51.5 + r * 0.0036, -1.0 + c * 0.0058}; }
LatLon part(LatLon a, LatLon b, double f) { return {a.lat + (b.lat - a.lat) * f, a.lon + (b.lon - a.lon) * f}; }
}  // namespace

TEST(walking_uses_paths_and_streets) {
  const auto core = streets();
  // The path starts part-way along nothing: at a corner of the streets, and has one bend.
  const auto walk = WalkPaths::open(walkFile("/tmp/dm_test_a.dmwalk", {{0, {corner(2, 2), part(corner(2, 2), corner(3, 3), 0.5), corner(3, 3)}}}));
  CHECK(walk != nullptr);
  WalkRoute r;
  CHECK(walk->route(*core, nullptr, corner(2, 1), corner(3, 4), &r));
  const double direct = dm::distanceM(corner(2, 1), corner(2, 2)) + dm::distanceM(corner(2, 2), corner(3, 3)) + dm::distanceM(corner(3, 3), corner(3, 4));
  CHECK_NEAR(r.metres, direct, 6.0);
  CHECK(r.seconds > 0 && r.metres / r.seconds < 1.5);
  CHECK(r.steps.size() >= 3);
  bool path = false;
  for (const auto& s : r.steps) path |= s.text.find("the path") != std::string::npos;
  CHECK(path && r.steps.back().text == "You are there");
  // One-way streets are for cars: back again is as far.
  WalkRoute back;
  CHECK(walk->route(*core, nullptr, corner(3, 4), corner(2, 1), &back));
  CHECK_NEAR(back.metres, r.metres, 6.0);
  // From beside a road and to a door off it.
  CHECK(walk->route(*core, nullptr, dm::destination(part(corner(2, 0), corner(2, 1), 0.5), 0, 30), dm::destination(part(corner(4, 3), corner(4, 4), 0.3), 180, 40), &r));
  CHECK_NEAR(r.startShortM, 30, 2);
  CHECK_NEAR(r.endShortM, 40, 2);
  // On one stretch of road.
  CHECK(walk->route(*core, nullptr, part(corner(2, 0), corner(2, 1), 0.2), part(corner(2, 0), corner(2, 1), 0.7), &r));
  CHECK_NEAR(r.metres, dm::distanceM(corner(2, 0), corner(2, 1)) * 0.5, 3);
  CHECK(walk->route(*core, nullptr, part(corner(2, 0), corner(2, 1), 0.7), part(corner(2, 0), corner(2, 1), 0.2), &r));
  CHECK_NEAR(r.metres, dm::distanceM(corner(2, 0), corner(2, 1)) * 0.5, 3);
}

TEST(never_on_foot_along_a_motorway_or_a_road_that_forbids_it) {
  const auto core = streets();
  const auto walk = WalkPaths::open(walkFile("/tmp/dm_test_b.dmwalk", {}));
  WalkRoute r;
  // Along the motorway in the south it would be 400 m: round by the next street it is three times that.
  CHECK(walk->route(*core, nullptr, part(corner(0, 1), corner(1, 1), 0.1), part(corner(0, 2), corner(1, 2), 0.1), &r));
  CHECK(r.metres > 1000);
  for (size_t i = 0; i + 1 < r.points.size(); ++i) CHECK(r.points[i].lat > 51.5 + 1e-5);
  // Beside it, with nothing else near, there is no way.
  CHECK(!walk->route(*core, nullptr, dm::destination(part(corner(0, 1), corner(0, 2), 0.5), 180, 100), corner(3, 3), &r));
  // Way 113 is the street from corner(1,0) to corner(1,1).
  CHECK(walk->route(*core, nullptr, corner(1, 0), corner(1, 1), &r));
  const double usual = r.metres;
  const auto closed = WalkPaths::open(walkFile("/tmp/dm_test_c.dmwalk", {}, {5, 113, 900}));
  CHECK(closed->route(*core, nullptr, corner(1, 0), corner(1, 1), &r));
  CHECK(r.metres > usual * 2.5);
}

TEST(steps_and_going_without_them) {
  const auto core = streets();
  const LatLon a = corner(2, 2), b = corner(3, 3), m = part(a, b, 0.5), n = part(a, b, 0.55);
  const auto walk = WalkPaths::open(walkFile("/tmp/dm_test_d.dmwalk", {{0, {a, m}}, {1, {m, n}}, {0, {n, b}}}));
  WalkRoute r;
  CHECK(walk->route(*core, nullptr, a, b, &r));
  CHECK(r.stairs);
  bool said = false;
  for (const auto& s : r.steps) said |= s.text == "Take the steps";
  CHECK(said);
  WalkPaths::Options level;
  level.noStairs = true;
  CHECK(walk->route(*core, nullptr, a, b, level, &r));
  CHECK(!r.stairs && r.metres > dm::distanceM(a, b) * 1.2);
}

TEST(a_walking_file_that_is_no_good) {
  CHECK(WalkPaths::open("/tmp/dm_test_does_not_exist.dmwalk") == nullptr);
  std::ofstream("/tmp/dm_test_bad.dmwalk", std::ios::binary) << "DMWALK01 and nothing more of any use at all";
  CHECK(WalkPaths::open("/tmp/dm_test_bad.dmwalk") == nullptr);
  const auto core = streets();
  const auto walk = WalkPaths::open(walkFile("/tmp/dm_test_e.dmwalk", {}));
  WalkRoute r;
  CHECK(!walk->route(*core, nullptr, corner(1, 1), {51.9, -1.0}, &r));  // too far
  CHECK(!walk->route(*core, nullptr, corner(1, 1), {51.53, -1.0}, &r));  // nothing near there
}
