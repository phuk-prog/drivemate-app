#include <cstring>
#include <fstream>

#include "check.hpp"
#include "dm/map/heights.hpp"

using namespace dm::map;

namespace {
std::string file(const std::string& name, int x, int y, const std::vector<uint32_t>& known) {
  std::string f = "DMHIGH01";
  auto i32 = [&](int32_t v) { f.append(reinterpret_cast<const char*>(&v), 4); };
  auto i64 = [&](int64_t v) { f.append(reinterpret_cast<const char*>(&v), 8); };
  i32(20000), i32(2);
  i64(int64_t{5} << 32 | 9), i64(int64_t{y} << 32 | x);
  i32(0), i32(0), i32(static_cast<int32_t>(known.size()));
  for (const uint32_t v : known) i32(static_cast<int32_t>(v));
  const std::string path = "/tmp/dm_test_" + name + ".dmhigh";
  std::ofstream(path, std::ios::binary) << f;
  return path;
}
uint32_t entry(int x, int y, int h) { return static_cast<uint32_t>(x) << 20 | static_cast<uint32_t>(y) << 8 | static_cast<uint32_t>(h); }

Tile houses() {
  Tile t;
  Layer l;
  l.name = "buildings";
  l.extent = 4096;
  Feature f;
  f.type = Feature::Geom::Polygon;
  // One that stands by itself, one with a yard in it, and one of which nothing is known. The map's files keep them as one feature.
  f.polygons = {{{{100, 100}, {200, 100}, {200, 200}, {100, 200}, {100, 100}}},
                {{{1000, 1000}, {1400, 1000}, {1400, 1400}, {1000, 1400}, {1000, 1000}}, {{1100, 1100}, {1100, 1300}, {1300, 1300}, {1300, 1100}, {1100, 1100}}},
                {{{3000, 3000}, {3100, 3000}, {3100, 3100}, {3000, 3000}}}};
  l.features.push_back(f);
  t.layers.push_back(l);
  return t;
}
}  // namespace

TEST(heights_are_read_by_square) {
  const auto h = Heights::open(file("heights", 8000, 5000, {entry(2048, 1024, 24), entry(10, 10, 205)}));
  CHECK(h != nullptr);
  CHECK(h->tile(8000, 5001).empty() && h->tile(9, 5).empty());
  const auto k = h->tile(8000, 5000);
  CHECK_EQ(k.size(), size_t{2});
  CHECK_NEAR(k[0].metres, 120.0, 0.01);  // sorted by place
  CHECK_NEAR(k[1].x, 0.5, 0.001);
  CHECK_NEAR(k[1].metres, 12.0, 0.01);
  CHECK(Heights::open("/tmp/dm_test_does_not_exist.dmhigh") == nullptr);
  std::ofstream("/tmp/dm_test_short.dmhigh", std::ios::binary) << "DMHIGH01 nothing like enough";
  CHECK(Heights::open("/tmp/dm_test_short.dmhigh") == nullptr);
}

TEST(only_buildings_with_a_height_stand_up) {
  const Tile t = houses();
  CHECK(raise(t, {}).idx.empty());
  const auto at = [](int x, int y, float m) { return Heights::Known{(static_cast<float>(x) + 0.5f) / 4096, (static_cast<float>(y) + 0.5f) / 4096, m}; };
  const HighMesh one = raise(t, {at(150, 150, 9)});
  CHECK_EQ(one.verts.size(), size_t{4 * 4 + 4});       // four walls and a roof
  CHECK_EQ(one.idx.size(), size_t{4 * 6 + 2 * 3});
  for (const auto& v : one.verts) CHECK(v.x < 0.06f && (v.up == 0 || v.up == 9));
  // In the yard is not in the building; a shed is too low to show.
  CHECK(raise(t, {at(1200, 1200, 9)}).idx.empty());
  CHECK(raise(t, {at(150, 150, 1)}).idx.empty());
  const HighMesh yard = raise(t, {at(1050, 1200, 30)});
  CHECK_EQ(yard.verts.size(), size_t{8 * 4 + 8});
  // A point beside every building raises none.
  CHECK(raise(t, {at(2000, 150, 9), at(150, 2000, 9)}).idx.empty());
}
