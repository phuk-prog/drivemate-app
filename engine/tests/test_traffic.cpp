// Live traffic: which roads are coloured, what lies on our route, and the words for it.
#include <cmath>

#include "check.hpp"
#include "dm/map/camera.hpp"
#include "dm/traffic.hpp"

namespace {

using dm::Incident;
using dm::IncidentKind;
using dm::LatLon;

const LatLon kStart{53.40, -2.20};

// A road going `bearing` from `from`, a point every 100 m, moved `side` metres to its left.
std::vector<LatLon> road(LatLon from, double bearing, double fromM, double toM, double side = 0) {
  std::vector<LatLon> v;
  for (double d = fromM; d <= toM + 0.1; d += 100)
    v.push_back(dm::destination(dm::destination(from, bearing, d), bearing - 90, side));
  return v;
}
std::vector<LatLon> backwards(std::vector<LatLon> v) { return {v.rbegin(), v.rend()}; }

// --- a tiny flow tile
void varint(std::string& o, uint64_t v) {
  for (; v >= 0x80; v >>= 7) o.push_back(static_cast<char>((v & 0x7F) | 0x80));
  o.push_back(static_cast<char>(v));
}
void bytes(std::string& o, int f, const std::string& b) {
  varint(o, static_cast<uint64_t>(f) << 3 | 2);
  varint(o, b.size());
  o += b;
}
uint32_t zz(int v) { return static_cast<uint32_t>((v << 1) ^ (v >> 31)); }
std::string number(double d) {
  std::string v;
  varint(v, 3 << 3 | 1);
  v.append(reinterpret_cast<const char*>(&d), 8);
  return v;
}
std::string text(const std::string& s) {
  std::string v;
  bytes(v, 1, s);
  return v;
}
std::string yes() {
  std::string v;
  varint(v, 7 << 3);
  varint(v, 1);
  return v;
}
std::string flowRoad(std::vector<uint32_t> tags) {
  std::string f, t, g;
  varint(f, 3 << 3);
  varint(f, 2);
  for (uint32_t x : tags) varint(t, x);
  bytes(f, 2, t);
  for (uint32_t x : {9u, zz(0), zz(2048), 10u, zz(4096), zz(0)}) varint(g, x);  // across the middle, west to east
  bytes(f, 4, g);
  return f;
}

}  // namespace

TEST(only_roads_with_trouble_are_coloured) {
  CHECK_EQ(dm::flowLevel(1.0, false), 0);
  CHECK_EQ(dm::flowLevel(0.75, false), 0);  // an ordinary town road
  CHECK_EQ(dm::flowLevel(0.5, false), 1);
  CHECK_EQ(dm::flowLevel(0.2, false), 2);
  CHECK_EQ(dm::flowLevel(1.0, true), 3);
  CHECK_EQ(dm::flowLevel(-1.0, false), 0);
  CHECK_EQ(dm::flowLevel(std::nan(""), false), 0);

  std::string layer;
  bytes(layer, 1, "Traffic flow");
  bytes(layer, 2, flowRoad({0, 0}));              // clear
  bytes(layer, 2, flowRoad({0, 1, 1, 2}));        // slow, one side
  bytes(layer, 2, flowRoad({0, 0, 2, 3}));        // closed
  for (const char* k : {"traffic_level", "traffic_road_coverage", "road_closure"}) bytes(layer, 3, k);
  for (const auto& v : {number(0.95), number(0.5), text("one_side"), yes()}) bytes(layer, 4, v);
  varint(layer, 5 << 3);
  varint(layer, 4096);
  varint(layer, 15 << 3);
  varint(layer, 2);
  std::string tile;
  bytes(tile, 3, layer);
  const auto t = dm::flowTilesAround(kStart);
  CHECK_EQ(t.size(), static_cast<size_t>(9));
  const auto lines = dm::readFlowTile(tile, t[0].z, t[0].x, t[0].y);
  CHECK_EQ(lines.size(), static_cast<size_t>(2));
  if (lines.size() != 2) return;
  CHECK_EQ(lines[0].level, 1);
  CHECK(lines[0].oneSide);
  CHECK_EQ(lines[1].level, 3);
  CHECK(!lines[1].oneSide);
  // The car's tile is the one it is in, and the line runs west to east across it.
  CHECK(lines[0].points.front().lon <= kStart.lon && lines[0].points.back().lon >= kStart.lon);
  CHECK_NEAR(lines[0].points.front().lat, kStart.lat, 0.02);
  CHECK(dm::readFlowTile("", 13, 1, 1).empty());
  bool threw = false;
  try {
    dm::readFlowTile("not a tile", 13, 1, 1);
  } catch (const std::exception&) {
    threw = true;
  }
  CHECK(threw);
}

TEST(a_line_counts_only_on_our_side_going_our_way) {
  const auto route = road(kStart, 90, 0, 5000);
  const dm::LineOnRoute on(route);
  double a = 0, b = 0;
  CHECK(on.lay(road(kStart, 90, 1000, 2000, 6), &a, &b));
  CHECK_NEAR(a, 1000, 5);
  CHECK_NEAR(b, 2000, 5);
  CHECK(!on.lay(backwards(road(kStart, 90, 1000, 2000, -8)), &a, &b));      // the other carriageway
  CHECK(!on.lay(road(dm::destination(road(kStart, 90, 1500, 1500)[0], 180, 500), 0, 0, 1000), &a, &b));  // over a bridge
  CHECK(!on.lay(road(kStart, 90, 1000, 2000, 40), &a, &b));                 // a road beside it
  // On our road, then off it: only our part. Starting on it for a moment: not at all.
  auto leaves = road(kStart, 90, 4000, 5000);
  const auto rest = road(leaves.back(), 0, 100, 3000);
  leaves.insert(leaves.end(), rest.begin(), rest.end());
  CHECK(on.lay(leaves, &a, &b));
  CHECK_NEAR(b, 5000, 30);
  auto turns = road(kStart, 90, 2000, 2000);
  const auto side = road(turns.back(), 0, 100, 1000);
  turns.insert(turns.end(), side.begin(), side.end());
  CHECK(!on.lay(turns, &a, &b));
  // A single point.
  CHECK(on.lay({route[7]}, &a, &b));
  CHECK_NEAR(a, 700, 1);
}

TEST(a_route_that_passes_twice_keeps_each_line_in_its_place) {
  // Out 1 km, a loop, and back the same way.
  auto route = road(kStart, 90, 0, 1000);
  const auto back = backwards(road(kStart, 90, 0, 900));
  route.insert(route.end(), back.begin(), back.end());
  const dm::LineOnRoute on(route);
  double a = 0, b = 0;
  CHECK(on.lay(road(kStart, 90, 200, 600), &a, &b));
  CHECK_NEAR(a, 200, 5);
  CHECK_NEAR(b, 600, 5);
  CHECK(on.lay(backwards(road(kStart, 90, 200, 600)), &a, &b));
  CHECK_NEAR(a, 1400, 5);
  CHECK_NEAR(b, 1800, 5);
}

TEST(a_queue_and_its_cause_are_one_warning) {
  const auto route = road(kStart, 90, 0, 12000);
  const auto out = dm::layIncidents(route, {
      {road(kStart, 90, 2000, 3000), 6, 120},           // a jam in two pieces...
      {road(kStart, 90, 3100, 4000), 6, 180},
      {road(kStart, 90, 4200, 4300), 1, 0},             // ...behind a crash
      {road(kStart, 90, 4100, 4500), 9, 0},             // roadworks at the same place
      {road(kStart, 90, 7000, 7500), 9, 20},            // roadworks that hold nobody up
      {road(kStart, 90, 9000, 9500), 6, 40},            // a queue too small to mention
      {road(kStart, 90, 10000, 10100), 8, 0},           // a closed road
      {backwards(road(kStart, 90, 6000, 6500)), 1, 0},  // a crash on the other side
      {road(kStart, 90, 8000, 8500), 10, 600},          // wind
  });
  CHECK_EQ(out.size(), static_cast<size_t>(2));
  if (out.size() != 2) return;
  CHECK(out[0].kind == IncidentKind::Crash);
  CHECK(out[0].queue);
  CHECK_NEAR(out[0].fromM, 2000, 5);  // met at the back of the queue
  CHECK_NEAR(out[0].delayS, 300, 5);
  CHECK(out[1].kind == IncidentKind::Closed);
  CHECK(!out[1].queue);
}

TEST(trouble_is_said_in_uk_units) {
  dm::RouteIncident i;
  i.kind = IncidentKind::Crash;
  i.queue = true;
  i.delayS = 300;
  CHECK_EQ(dm::incidentSpoken(i, 1609), std::string("Queue in 1 mile, because of a crash, about 5 minutes delay"));
  CHECK_EQ(dm::incidentTitle(i), std::string("Queue: crash"));
  i.queue = false;
  i.delayS = 0;
  CHECK_EQ(dm::incidentSpoken(i, 460), std::string("Crash in 500 yards"));
  i.kind = IncidentKind::Closed;
  i.queue = true;
  i.delayS = 60;
  CHECK_EQ(dm::incidentSpoken(i, 804.7), std::string("Road closed in half a mile, about 1 minute delay"));
  CHECK_EQ(dm::incidentTitle(i), std::string("Road closed"));
  i.kind = IncidentKind::Queue;
  CHECK_EQ(dm::incidentTitle(i), std::string("Queue"));
}

TEST(delays_sit_in_their_queue_and_count_down) {
  const auto ours = road(kStart, 90, 0, 10000);
  const auto theirs = road(kStart, 90, 0, 10000, 3);
  // 5 minutes in all: 4 in a queue from 4 to 6 km, the rest spread along.
  const auto d = dm::layDelays(ours, theirs, {{40, 60, 2, 240.0}}, 300.0, 0.0);
  CHECK_NEAR(d.aheadS(0, 10000), 300.0, 1.0);
  CHECK_NEAR(d.aheadS(4000, 10000), 240.0 + 36.0, 3.0);
  CHECK_NEAR(d.aheadS(5000, 10000), 120.0 + 30.0, 4.0);
  CHECK_NEAR(d.aheadS(6100, 10000), 23.4, 1.0);
  CHECK_NEAR(d.aheadS(10000, 10000), 0.0, 0.1);
  // Pieces that add up to more than the whole: the whole is what counts. No sense in the figures: no delay.
  CHECK_NEAR(dm::layDelays(ours, theirs, {{10, 20, 1, 100.0}, {30, 40, 1, 100.0}}, 120.0, 0.0).aheadS(0, 10000), 120.0, 0.5);
  CHECK_NEAR(dm::layDelays(ours, theirs, {{10, 20, 1, std::nan("")}}, std::nan(""), 0.0).aheadS(0, 10000), 0.0, 0.01);
}
