// Map display: file reading, tile decoding, triangles, style, camera, labels.

#include <unistd.h>

#include <algorithm>
#include <cmath>
#include <array>
#include <cstdlib>
#include <cstring>

#include <cstdio>
#include <fstream>
#include <string>

#include "check.hpp"
#include "dm/map/camera.hpp"
#include "dm/map/lane_deck.hpp"
#include "dm/map/follow.hpp"
#include "dm/traffic.hpp"
#include "dm/map/label_frame.hpp"
#include "dm/map/labels.hpp"
#include "dm/map/route_markers.hpp"
#include "dm/map/slim.hpp"
#include "dm/map/mvt.hpp"
#include "dm/map/pmtiles.hpp"
#include "dm/map/style.hpp"
#include "dm/map/tessellate.hpp"
#include "dm/map/tile_geometry.hpp"

using namespace dm::map;

namespace {

// --- a tiny protocol buffer writer, to make test tiles
void varint(std::string& o, uint64_t v) {
  while (v >= 0x80) {
    o.push_back(static_cast<char>((v & 0x7F) | 0x80));
    v >>= 7;
  }
  o.push_back(static_cast<char>(v));
}
void field(std::string& o, int f, int wire) { varint(o, static_cast<uint64_t>(f) << 3 | static_cast<uint64_t>(wire)); }
void bytesField(std::string& o, int f, const std::string& b) {
  field(o, f, 2);
  varint(o, b.size());
  o += b;
}
uint32_t zz(int32_t v) { return static_cast<uint32_t>((v << 1) ^ (v >> 31)); }
std::string packed(const std::vector<uint32_t>& v) {
  std::string s;
  for (uint32_t x : v) varint(s, x);
  return s;
}
std::string stringValue(const std::string& s) {
  std::string v;
  bytesField(v, 1, s);
  return v;
}
std::string boolValue(bool b) {
  std::string v;
  field(v, 7, 0);
  varint(v, b ? 1 : 0);
  return v;
}

// Geometry commands: moveTo / lineTo with zigzag deltas.
std::vector<uint32_t> path(const std::vector<std::pair<int, int>>& pts, bool close, int& cx, int& cy) {
  std::vector<uint32_t> g;
  g.push_back(1 | (1 << 3));
  g.push_back(zz(pts[0].first - cx));
  g.push_back(zz(pts[0].second - cy));
  cx = pts[0].first;
  cy = pts[0].second;
  g.push_back(2 | (static_cast<uint32_t>(pts.size() - 1) << 3));
  for (size_t i = 1; i < pts.size(); ++i) {
    g.push_back(zz(pts[i].first - cx));
    g.push_back(zz(pts[i].second - cy));
    cx = pts[i].first;
    cy = pts[i].second;
  }
  if (close) g.push_back(7 | (1 << 3));
  return g;
}

std::string testTile() {
  // Layer "streets": a primary road and a slip road. Layer "water_polygons":
  // a square with a square hole (outer clockwise in tile space, hole anticlockwise).
  std::string streets;
  bytesField(streets, 1, "streets");
  {
    std::string f;
    field(f, 3, 0);
    varint(f, 2);  // line
    bytesField(f, 2, packed({0, 0, 1, 1}));  // kind=primary, link=false
    int cx = 0, cy = 0;
    bytesField(f, 4, packed(path({{100, 100}, {2000, 100}, {2000, 2000}}, false, cx, cy)));
    bytesField(streets, 2, f);
  }
  {
    std::string f;
    field(f, 3, 0);
    varint(f, 2);
    bytesField(f, 2, packed({0, 0, 1, 2}));  // kind=primary, link=true
    int cx = 0, cy = 0;
    bytesField(f, 4, packed(path({{100, 3000}, {3000, 3000}}, false, cx, cy)));
    bytesField(streets, 2, f);
  }
  bytesField(streets, 3, "kind");
  bytesField(streets, 3, "link");
  bytesField(streets, 4, stringValue("primary"));
  bytesField(streets, 4, boolValue(false));
  bytesField(streets, 4, boolValue(true));
  field(streets, 5, 0);
  varint(streets, 4096);
  field(streets, 15, 0);
  varint(streets, 2);

  std::string water;
  bytesField(water, 1, "water_polygons");
  {
    std::string f;
    field(f, 3, 0);
    varint(f, 3);  // polygon
    int cx = 0, cy = 0;
    std::vector<uint32_t> g = path({{0, 0}, {1000, 0}, {1000, 1000}, {0, 1000}}, true, cx, cy);
    const auto hole = path({{400, 400}, {400, 600}, {600, 600}, {600, 400}}, true, cx, cy);
    g.insert(g.end(), hole.begin(), hole.end());
    bytesField(f, 4, packed(g));
    bytesField(water, 2, f);
  }
  field(water, 5, 0);
  varint(water, 4096);
  field(water, 15, 0);
  varint(water, 2);

  std::string tile;
  bytesField(tile, 3, streets);
  bytesField(tile, 3, water);
  return tile;
}

double triangleArea(const std::vector<Vec2>& v, const std::vector<uint32_t>& idx) {
  double a = 0;
  for (size_t i = 0; i < idx.size(); i += 3) {
    const Vec2 &p = v[idx[i]], &q = v[idx[i + 1]], &r = v[idx[i + 2]];
    a += std::fabs((q.x - p.x) * (r.y - p.y) - (r.x - p.x) * (q.y - p.y)) / 2;
  }
  return a;
}

}  // namespace

// Reference values from the PMTiles v3 spec's test suite.
TEST(pmtiles_tile_ids) {
  CHECK_EQ(tileId(0, 0, 0), 0u);
  CHECK_EQ(tileId(1, 0, 0), 1u);
  CHECK_EQ(tileId(1, 0, 1), 2u);
  CHECK_EQ(tileId(1, 1, 1), 3u);
  CHECK_EQ(tileId(1, 1, 0), 4u);
  CHECK_EQ(tileId(2, 0, 0), 5u);
  CHECK_EQ(tileId(3, 7, 7), 63u);
}

TEST(pmtiles_reads_a_small_file) {
  // Two tiles (z0 and z1/1/0), uncompressed directories and tiles.
  const std::string t0 = "tile-zero", t1 = "tile-one!";
  std::string dir;
  varint(dir, 2);
  varint(dir, 0);  // ids: 0, then +4 = 4 (z1/1/0)
  varint(dir, 4);
  varint(dir, 1);  // run lengths
  varint(dir, 1);
  varint(dir, t0.size());  // lengths
  varint(dir, t1.size());
  varint(dir, 0 + 1);  // offsets: first explicit, second follows on
  varint(dir, 0);
  const std::string meta = "{}";
  std::string h(127, '\0');
  auto put64 = [&](size_t at, uint64_t v) { std::memcpy(&h[at], &v, 8); };
  auto put32 = [&](size_t at, int32_t v) { std::memcpy(&h[at], &v, 4); };
  std::memcpy(&h[0], "PMTiles", 7);
  h[7] = 3;
  put64(8, 127);
  put64(16, dir.size());
  put64(24, 127 + dir.size());
  put64(32, meta.size());
  put64(40, 127 + dir.size() + meta.size());
  put64(48, 0);
  put64(56, 127 + dir.size() + meta.size());
  put64(64, t0.size() + t1.size());
  h[97] = 1;  // internal compression: none
  h[98] = 1;  // tile compression: none
  h[99] = 1;  // vector tiles
  h[100] = 0;
  h[101] = 1;
  put32(102, -100000000);
  put32(106, -50000000);
  put32(110, 100000000);
  put32(114, 50000000);
  char path[] = "/tmp/dm_test_XXXXXX.pmtiles";
  const int fd = mkstemps(path, 8);
  CHECK(fd >= 0);
  const std::string file = h + dir + meta + t0 + t1;
  CHECK_EQ(write(fd, file.data(), file.size()), static_cast<ssize_t>(file.size()));
  close(fd);
  auto p = PmTiles::open(path);
  std::string out;
  CHECK(p->tile({0, 0, 0}, &out));
  CHECK_EQ(out, t0);
  CHECK(p->tile({1, 1, 0}, &out));
  CHECK_EQ(out, t1);
  CHECK(!p->tile({1, 0, 0}, &out));
  CHECK(!p->tile({2, 0, 0}, &out));
  CHECK_NEAR(p->bounds(0), -10.0, 1e-9);
  CHECK_NEAR(p->bounds(3), 5.0, 1e-9);
  CHECK_EQ(p->metadata(), meta);
  unlink(path);
}

TEST(mvt_decodes_lines_polygons_and_properties) {
  const Tile t = decodeTile(testTile());
  CHECK_EQ(t.layers.size(), 2u);
  const Layer* s = t.layer("streets");
  CHECK(s != nullptr);
  CHECK_EQ(s->features.size(), 2u);
  CHECK(s->features[0].type == Feature::Geom::Line);
  CHECK(s->features[0].is("kind", "primary"));
  CHECK(!s->features[0].flag("link"));
  CHECK(s->features[1].flag("link"));
  CHECK_EQ(s->features[0].lines[0].size(), 3u);
  CHECK_EQ(s->features[0].lines[0][2].x, 2000);
  CHECK_EQ(s->features[0].lines[0][2].y, 2000);
  const Layer* w = t.layer("water_polygons");
  CHECK_EQ(w->features[0].polygons.size(), 1u);     // one polygon...
  CHECK_EQ(w->features[0].polygons[0].size(), 2u);  // ...with a hole
}

TEST(triangulate_square_with_hole) {
  std::vector<std::vector<Vec2>> rings = {{{0, 0}, {10, 0}, {10, 10}, {0, 10}}, {{4, 4}, {4, 6}, {6, 6}, {6, 4}}};
  std::vector<Vec2> all;
  for (auto& r : rings) all.insert(all.end(), r.begin(), r.end());
  std::vector<uint32_t> idx;
  triangulate(rings, 0, idx);
  CHECK_EQ(idx.size() % 3, 0u);
  CHECK_NEAR(triangleArea(all, idx), 96.0, 1e-6);
}

TEST(triangulate_concave_and_large) {
  // A comb shape (concave) and a 300-point circle (uses the z-order index).
  std::vector<Vec2> comb = {{0, 0}, {10, 0}, {10, 10}, {8, 10}, {8, 2}, {6, 2}, {6, 10}, {4, 10}, {4, 2}, {2, 2}, {2, 10}, {0, 10}};
  std::vector<uint32_t> idx;
  triangulate({comb}, 0, idx);
  CHECK_NEAR(triangleArea(comb, idx), 100.0 - 2 * 2 * 8, 1e-6);  // two 2 x 8 gaps
  std::vector<Vec2> circle;
  for (int i = 0; i < 300; ++i) circle.push_back({std::cos(i * 2 * 3.14159265f / 300) * 50, std::sin(i * 2 * 3.14159265f / 300) * 50});
  double want = 0;
  for (size_t i = 0, j = circle.size() - 1; i < circle.size(); j = i++)
    want += circle[j].x * circle[i].y - circle[i].x * circle[j].y;
  idx.clear();
  triangulate({circle}, 0, idx);
  CHECK_NEAR(triangleArea(circle, idx), std::fabs(want) / 2, 0.01);
}

TEST(extrude_line_quads_and_joins) {
  std::vector<LineVertex> v;
  std::vector<uint32_t> idx;
  extrudeLine({{0, 0}, {10, 0}}, v, idx);
  CHECK_EQ(v.size(), 4u);
  CHECK_EQ(idx.size(), 6u);
  // Square caps: the ends reach half a width past the points.
  CHECK_NEAR(v[0].nx, -1.0, 1e-6);
  CHECK_NEAR(v[2].nx, 1.0, 1e-6);
  v.clear();
  idx.clear();
  extrudeLine({{0, 0}, {10, 0}, {10, 10}, {10, 10}}, v, idx);  // a bend, and a repeated point dropped
  CHECK_EQ(v.size(), 4u + 4u + 4u);
  CHECK_EQ(idx.size(), 6u + 6u + 6u);
}

TEST(style_sorts_roads_and_skips_paths) {
  const Tile t = decodeTile(testTile());
  const Layer* s = t.layer("streets");
  const Classified a = classify(s->features[0], "streets");
  CHECK(a.bucket == kPrimary);
  CHECK(!a.link);
  CHECK(classify(s->features[1], "streets").link);
  CHECK(classify(t.layer("water_polygons")->features[0], "water_polygons").bucket == kWater);
  // Minor roads appear later than main roads as you zoom in.
  CHECK(paint(kPrimary, Theme::Night, 10).visible);
  CHECK(!paint(kMinor, Theme::Night, 10).visible);
  CHECK(paint(kMinor, Theme::Night, 15).visible);
  CHECK(paint(kMotorway, Theme::Day, 16).widthPx > paint(kMinor, Theme::Day, 16).widthPx);
}

TEST(tile_geometry_groups_by_bucket) {
  const TileGeometry g = buildTile(decodeTile(testTile()), 14);
  CHECK(g.ranges[kPrimary].count > 0);
  CHECK(g.ranges[kWater].count > 0);
  CHECK_EQ(g.ranges[kCasePrimary].first, g.ranges[kPrimary].first);  // casing reuses the road
  CHECK_EQ(g.ranges[kMinor].count, 0u);
  // The slip road's line is narrower.
  float maxN = 0;
  for (const auto& v : g.line)
    if (v.y > 0.7f) maxN = std::max(maxN, std::fabs(v.ny));
  CHECK_NEAR(maxN, kLinkWidth, 1e-5);
}

TEST(camera_centre_and_heading_up) {
  Camera c;
  c.width = 1000;
  c.height = 2000;
  c.zoom = 16;
  c.pitchDeg = 50;
  c.centerY = 0.7;
  c.bearingDeg = 0;
  c.update();
  double sx, sy;
  CHECK(c.project(c.cx, c.cy, &sx, &sy));
  CHECK_NEAR(sx, 500, 1e-6);
  CHECK_NEAR(sy, 1400, 1e-6);
  // North is up with bearing 0...
  CHECK(c.project(c.cx, c.cy - 100, &sx, &sy));
  CHECK_NEAR(sx, 500, 1e-6);
  CHECK(sy < 1400);
  // ...and east is up when heading east.
  c.bearingDeg = 90;
  c.update();
  CHECK(c.project(c.cx + 100, c.cy, &sx, &sy));
  CHECK_NEAR(sx, 500, 1e-6);
  CHECK(sy < 1400);
  // Screen -> ground -> screen.
  double wx, wy;
  CHECK(c.unproject(300, 900, &wx, &wy));
  CHECK(c.project(wx, wy, &sx, &sy));
  CHECK_NEAR(sx, 300, 1e-6);
  CHECK_NEAR(sy, 900, 1e-6);
  // Mercator round trip.
  CHECK_NEAR(Camera::latOf(Camera::mercY(51.5)), 51.5, 1e-9);
  CHECK_NEAR(Camera::lonOf(Camera::mercX(-3.2)), -3.2, 1e-9);
}

TEST(cover_tilted_view_uses_lower_zoom_far_away) {
  Camera c;
  c.zoom = 15;
  c.pitchDeg = 60;
  c.update();
  const auto tiles = coverTiles(c, CoverOptions{}, [](int, int, int) { return 14; });
  CHECK(!tiles.empty());
  int lo = 99, hi = 0;
  for (const auto& k : tiles) {
    lo = std::min(lo, k.z);
    hi = std::max(hi, k.z);
  }
  CHECK_EQ(hi, 14);  // deepest data where the car is
  CHECK(lo < 14);    // coarser towards the horizon
  // The tile under the car is first.
  const int n = 1 << 14;
  CHECK_EQ(tiles[0].z, 14);
  CHECK_EQ(tiles[0].x, static_cast<int>(Camera::mercX(c.lon) * n));
  CHECK_EQ(tiles[0].y, static_cast<int>(Camera::mercY(c.lat) * n));
  // Looking straight down: one zoom level only.
  c.pitchDeg = 0;
  c.update();
  const auto flat = coverTiles(c, CoverOptions{}, [](int, int, int) { return 14; });
  CHECK(flat.size() >= 4);
  for (const auto& k : flat) CHECK_EQ(k.z, 14);
}

TEST(labels_do_not_overlap_or_repeat) {
  Camera c;
  c.width = 1080;
  c.height = 2160;
  c.zoom = 16;
  c.pitchDeg = 0;
  c.update();
  // Tile containing the centre, at z16.
  const int n = 1 << 16;
  const double tx = Camera::mercX(c.lon) * n, ty = Camera::mercY(c.lat) * n;
  TileGeometry g;
  const float fx = static_cast<float>(tx - std::floor(tx)), fy = static_cast<float>(ty - std::floor(ty));
  for (int i = 0; i < 5; ++i)
    g.labels.push_back({TileLabel::Kind::Place, "Same Place", fx, fy, 0, 30.0f + i, 0});
  g.labels.push_back({TileLabel::Kind::Place, "Other Place", fx + 0.001f, fy, 0, 25, 0});
  g.labels.push_back({TileLabel::Kind::Place, "Far Enough", fx, fy + 0.3f, 0, 20, 0});
  const auto out = placeLabels(c, {{&g, 16, static_cast<int>(tx), static_cast<int>(ty)}}, LabelOptions{});
  CHECK_EQ(out.size(), 2u);
  CHECK_EQ(out[0].text, std::string("Same Place"));
  CHECK_EQ(out[1].text, std::string("Far Enough"));
}

// Road names by tier: a tier shows from its zoom, and not before.
TEST(road_names_show_by_tier_and_zoom) {
  auto shows = [](double zoom, uint8_t tier) {
    Camera c;
    c.width = 1080;
    c.height = 2160;
    c.zoom = zoom;
    c.pitchDeg = 0;
    c.update();
    const int n = 1 << 15;
    const double tx = Camera::mercX(c.lon) * n, ty = Camera::mercY(c.lat) * n;
    TileGeometry g;
    const float fx = static_cast<float>(tx - std::floor(tx)), fy = static_cast<float>(ty - std::floor(ty));
    g.labels.push_back({TileLabel::Kind::Road, "Named Road", fx, fy, 0, 12, 0, tier});
    const auto out = placeLabels(c, {{&g, 15, static_cast<int>(tx), static_cast<int>(ty)}}, LabelOptions{});
    return !out.empty();
  };
  CHECK(shows(6, 1));    // motorway and trunk: from far out
  CHECK(!shows(6, 2));   // A roads: only closer in
  CHECK(shows(10, 2));
  CHECK(!shows(10, 3));
  // A6: main roads only. Secondary and minor roads are not named at any zoom.
  CHECK(!shows(13, 3));
  CHECK(!shows(15, 4));
}

// Panning does not change which names show: the same names stay in the
// middle of the screen before and after a pan at the same zoom.
TEST(road_names_do_not_change_when_panning) {
  Camera c;
  c.width = 1080;
  c.height = 2160;
  c.zoom = 15;
  c.pitchDeg = 0;
  c.update();
  const int n = 1 << 15;
  const double tx = Camera::mercX(c.lon) * n, ty = Camera::mercY(c.lat) * n;
  const float fx = static_cast<float>(tx - std::floor(tx)), fy = static_cast<float>(ty - std::floor(ty));
  TileGeometry g;
  for (int i = -6; i <= 6; ++i)
    for (int j = -6; j <= 6; ++j)
      g.labels.push_back({TileLabel::Kind::Road, "Road " + std::to_string(i * 13 + j), fx + i * 0.4f,
                          fy + j * 0.12f, 0, static_cast<float>(10 + (i * j + 40) % 7), 0, 2});
  const std::vector<LabelInput> tiles{{&g, 15, static_cast<int>(tx), static_cast<int>(ty)}};
  // Pan east by a tenth of the screen: the map moves left by exactly that.
  const double shift = c.width / 10.0;
  Camera d = c;
  d.lon += shift / c.worldSize * 360.0;
  d.update();
  const auto a = placeLabels(c, tiles, LabelOptions{});
  const auto b = placeLabels(d, tiles, LabelOptions{});
  auto inB = [&](const std::string& t) {
    for (const auto& l : b)
      if (l.text == t) return true;
    return false;
  };
  int checked = 0;
  for (const auto& l : a) {
    // In the middle of the first view and still well inside the second one.
    const bool middleA = l.x > 200 && l.x < c.width - 200 && l.y > 200 && l.y < c.height - 200;
    const double xb = l.x - shift;
    const bool middleB = xb > 200 && xb < c.width - 200;
    if (!middleA || !middleB) continue;
    CHECK(inB(l.text));
    ++checked;
  }
  CHECK(checked >= 3);
  // Going back gives the same names as before.
  const auto a2 = placeLabels(c, tiles, LabelOptions{});
  CHECK_EQ(a.size(), a2.size());
}

// Cameras, lights and bumps on the road: only what is ahead and near enough,
// never under a card or on top of something more important.
TEST(route_markers_show_what_is_ahead) {
  Camera c;
  c.width = 1080;
  c.height = 2400;
  c.zoom = 17;
  c.pitchDeg = 25;
  c.centerY = 0.72;
  c.update();
  auto at = [&](double metres) { return dm::destination({c.lat, c.lon}, 0, metres); };
  const std::vector<RouteMarker> all{{MarkerKind::Camera, 1100, at(100), ""}, {MarkerKind::Signal, 1104, at(104), ""},
                                     {MarkerKind::Hump, 1200, at(200), ""},   {MarkerKind::Hump, 900, at(-100), ""},
                                     {MarkerKind::Camera, 4000, at(150), ""}};
  MarkerOptions o;
  o.carAlongM = 1000;
  auto count = [](const std::vector<ScreenMarker>& v, MarkerKind k) {
    return std::count_if(v.begin(), v.end(), [&](const auto& m) { return m.kind == k; });
  };
  auto out = placeMarkers(c, all, o);
  CHECK_EQ(count(out, MarkerKind::Camera), 1);  // the one 3 km off waits
  CHECK_EQ(count(out, MarkerKind::Signal), 0);  // under the camera: the camera matters more
  CHECK_EQ(count(out, MarkerKind::Hump), 1);    // the one behind is gone
  for (size_t i = 0; i < out.size(); ++i) {
    const auto a = markerBox(out[i]);
    for (size_t j = i + 1; j < out.size(); ++j) {
      const auto b = markerBox(out[j]);
      CHECK(!(a[0] < b[2] && b[0] < a[2] && a[1] < b[3] && b[1] < a[3]));
    }
  }
  o.keepClear.push_back({0, 0, 1080, 2400});
  CHECK(placeMarkers(c, all, o).empty());
}

// The driving tilt is the one in the settings above, not a steeper one, after looking around on Home.
// The lists kept from frame to frame give what fresh ones give, also after a frame with more or fewer in it.
TEST(kept_lists_place_the_same) {
  Camera c;
  c.width = 1080;
  c.height = 2160;
  c.zoom = 15;
  c.pitchDeg = 30;
  const int n = 1 << 15;
  const double tx = Camera::mercX(c.lon) * n, ty = Camera::mercY(c.lat) * n;
  TileGeometry g;
  for (int i = 0; i < 80; ++i)
    g.labels.push_back({i % 9 ? TileLabel::Kind::Road : TileLabel::Kind::Place, "A road with rather a long name " + std::to_string(i % 23),
                        static_cast<float>(tx - std::floor(tx)) + static_cast<float>(i % 10 - 5) * 0.3f,
                        static_cast<float>(ty - std::floor(ty)) + static_cast<float>(i / 10 - 4) * 0.2f, 0, static_cast<float>(i % 7), 0, 2});
  const std::vector<LabelInput> tiles{{&g, 15, static_cast<int>(tx), static_cast<int>(ty)}};
  std::vector<RouteMarker> marks;
  for (int i = 0; i < 12; ++i)
    marks.push_back({i % 3 ? MarkerKind::Signal : MarkerKind::Camera, 100.0 * (i / 2), dm::destination({c.lat, c.lon}, 0, 60.0 * i), i % 5 ? "" : "Some plate"});
  LabelPlacer placer;
  MarkerWork work;
  CoverWork cover;
  LabelFrame frame;
  size_t most = 0, least = 1000;
  for (int k = 0; k < 40; ++k) {
    c.zoom = 13.5 + (k * 7 % 40) * 0.1;
    c.bearingDeg = k * 31;
    c.update();
    const auto fresh = placeLabels(c, tiles, LabelOptions{});
    const auto& kept = placer.place(c, tiles, LabelOptions{});
    CHECK_EQ(kept.size(), fresh.size());
    for (size_t i = 0; i < std::min(kept.size(), fresh.size()); ++i) {
      CHECK_EQ(kept[i].text, fresh[i].text);
      CHECK(kept[i].kind == fresh[i].kind && kept[i].x == fresh[i].x && kept[i].y == fresh[i].y && kept[i].angle == fresh[i].angle &&
            kept[i].size == fresh[i].size && kept[i].alpha == fresh[i].alpha);
    }
    most = std::max(most, fresh.size());
    least = std::min(least, fresh.size());
    MarkerOptions mo;
    mo.carAlongM = k * 20;
    const auto one = placeMarkers(c, marks, mo);
    placeMarkers(c, marks, mo, work);
    CHECK_EQ(work.out.size(), one.size());
    for (size_t i = 0; i < std::min(one.size(), work.out.size()); ++i)
      CHECK(work.out[i].kind == one[i].kind && work.out[i].text == one[i].text && work.out[i].x == one[i].x && work.out[i].alpha == one[i].alpha);
    coverTiles(c, CoverOptions{}, [](int, int, int) { return 14; }, cover);
    CHECK(cover.tiles == coverTiles(c, CoverOptions{}, [](int, int, int) { return 14; }));
    frame.fill(kept, work.out);
    CHECK_EQ(static_cast<size_t>(frame.count()), kept.size() + work.out.size());
  }
  CHECK(most > least + 3);
}

TEST(label_texts_go_over_by_number) {
  auto label = [](const std::string& t) { return ScreenLabel{TileLabel::Kind::Road, t, 1, 2, 3, 4, 0.5f}; };
  auto id = [](const LabelFrame& f, int i) { return static_cast<int>(f.data()[static_cast<size_t>(i * LabelFrame::kStride + 6)]); };
  LabelFrame f;
  f.fill({label("A1"), label("High Street"), label("A1")}, {{MarkerKind::Camera, "", 5, 6, 7, 1}, {MarkerKind::NextRoad, "High Street", 8, 9, 10, 1}});
  CHECK_EQ(f.count(), 5);
  CHECK_EQ(id(f, 0), id(f, 2));
  CHECK_EQ(id(f, 1), id(f, 3));  // the markers follow, the most important last
  CHECK_EQ(static_cast<int>(f.data()[3 * LabelFrame::kStride]), 14);
  CHECK_EQ(static_cast<int>(f.data()[4 * LabelFrame::kStride]), 10);
  CHECK_EQ(f.text(id(f, 1)), std::string("High Street"));
  CHECK_EQ(f.text(id(f, 4)), std::string());
  const int was = id(f, 1);
  f.fill({label("High Street")}, {});
  CHECK_EQ(id(f, 0), was);
  // A long way on the old names are let go, and no number comes to mean another one.
  int most = was;
  for (int k = 0; k < 8000; ++k) {
    f.fill({label("Road " + std::to_string(k))}, {});
    CHECK(id(f, 0) > most);
    most = id(f, 0);
    CHECK_EQ(f.text(most), "Road " + std::to_string(k));
  }
  CHECK_EQ(f.text(was), std::string());
  CHECK_EQ(f.text(-1), std::string());
}

TEST(driving_tilt_comes_back_after_browsing) {
  FollowCamera f;
  f.setBrowse(true);
  FollowInput in;
  in.pos = {51.5, -0.1};
  f.update(in);
  FollowPose p;
  auto settle = [&](double from) {
    for (int k = 0; k < 100; ++k) {
      in.t = from + k * 0.1;
      f.update(in);
      p = f.frame(in.t);
    }
  };
  settle(0);
  CHECK(std::fabs(p.pitchDeg - 20) < 0.5);
  f.setBrowse(false);
  settle(10);
  CHECK(std::fabs(p.pitchDeg - dm::map::pitchForSpeed(0)) < 0.5);
}

// How a colour looks to an eye without red cones (1), without green ones (2) or without blue ones (3), and how far apart two are.
namespace {
using Colour = std::array<double, 3>;
double linear(double v) { return v <= 0.04045 ? v / 12.92 : std::pow((v + 0.055) / 1.055, 2.4); }
Colour seenBy(int eye, const dm::map::Rgba& c) {
  const Colour l = {linear(c.r), linear(c.g), linear(c.b)};
  // Machado, Oliveira and Fernandes 2009, whole loss of one kind of cone.
  static const double m[4][3][3] = {{{1, 0, 0}, {0, 1, 0}, {0, 0, 1}},
                                    {{0.152286, 1.052583, -0.204868}, {0.114503, 0.786281, 0.099216}, {-0.003882, -0.048116, 1.051998}},
                                    {{0.367322, 0.860646, -0.227968}, {0.280085, 0.672501, 0.047413}, {-0.011820, 0.042940, 0.968881}},
                                    {{1.255528, -0.076749, -0.178779}, {-0.078411, 0.930809, 0.147602}, {0.004733, 0.691367, 0.303900}}};
  Colour o{};
  for (size_t i = 0; i < 3; ++i)
    for (size_t k = 0; k < 3; ++k) o[i] += m[eye][i][k] * l[k];
  for (double& v : o) v = std::clamp(v, 0.0, 1.0);
  return o;
}
double brightness(const Colour& c) { return 0.2126 * c[0] + 0.7152 * c[1] + 0.0722 * c[2]; }
double contrast(const Colour& a, const Colour& b) { return (std::max(brightness(a), brightness(b)) + 0.05) / (std::min(brightness(a), brightness(b)) + 0.05); }
// CIE Lab distance: 2 can just be told apart side by side, 20 at a glance.
double apart(const Colour& a, const Colour& b) {
  const auto lab = [](const Colour& c) {
    const auto f = [](double t) { return t > 0.008856 ? std::cbrt(t) : 7.787 * t + 16.0 / 116; };
    const double x = f((0.4124 * c[0] + 0.3576 * c[1] + 0.1805 * c[2]) / 0.9505), y = f(brightness(c)), z = f((0.0193 * c[0] + 0.1192 * c[1] + 0.9505 * c[2]) / 1.089);
    return Colour{116 * y - 16, 500 * (x - y), 200 * (y - z)};
  };
  const Colour p = lab(a), q = lab(b);
  return std::sqrt((p[0] - q[0]) * (p[0] - q[0]) + (p[1] - q[1]) * (p[1] - q[1]) + (p[2] - q[2]) * (p[2] - q[2]));
}
}  // namespace

TEST(route_and_trouble_stand_out_from_every_road_to_every_eye) {
  using namespace dm::map;
  for (const Theme t : {Theme::Day, Theme::Night, Theme::Black, Theme::Sun}) {
    const RouteLook look = routeLook(t);
    for (int eye = 0; eye < 4; ++eye) {
      const Colour route = seenBy(eye, look.line), slow = seenBy(eye, look.slow), stopped = seenBy(eye, look.stopped);
      for (int b = kFirstRoad; b < kFirstRoad + kRoadClasses; ++b) {
        const Colour road = seenBy(eye, paint(static_cast<Bucket>(b), t, 16).color);
        const std::string where = "theme " + std::to_string(static_cast<int>(t)) + " eye " + std::to_string(eye) + " road " + std::to_string(b - kFirstRoad);
        if (std::getenv("DM_COLOURS")) std::printf("%s: route %.0f apart, contrast %.1f; slow %.0f %.1f; stopped %.0f %.1f\n", where.c_str(), apart(route, road), contrast(route, road), apart(slow, road), contrast(slow, road), apart(stopped, road), contrast(stopped, road));
        CHECK(apart(route, road) >= 40);
        CHECK(contrast(route, road) >= 2.0);
        const bool edged = contrast(seenBy(eye, look.troubleEdge), road) >= 3 && contrast(seenBy(eye, look.roadEdge), road) >= 3;
        CHECK(apart(slow, road) >= 20 || edged);
        CHECK(apart(stopped, road) >= 20 || edged);
      }
      // Slow from stopped, and both from the route they are drawn on.
      if (std::getenv("DM_COLOURS")) std::printf("theme %d eye %d: slow-stopped %.0f, slow-route %.0f, stopped-route %.0f\n", static_cast<int>(t), eye, apart(slow, stopped), apart(slow, route), apart(stopped, route));
      CHECK(apart(slow, stopped) >= 20);
      CHECK(apart(slow, route) >= 40 && apart(stopped, route) >= 40);
      // The arrows on the lanes to use, and the line against the land.
      CHECK(contrast(seenBy(eye, look.laneInk), seenBy(eye, look.lane)) >= 4.5);
      CHECK(contrast(route, seenBy(eye, background(t))) >= 4.5);
    }
  }
}

// Bright sun: the roads' edges stand out by a fifth more than on an ordinary day.
TEST(sun_edges_are_stronger) {
  using namespace dm::map;
  for (int k = 0; k < kRoadClasses; ++k) {
    const auto edge = [&](Theme t) {
      const auto road = seenBy(0, paint(static_cast<Bucket>(kFirstRoad + k), t, 16).color), side = seenBy(0, paint(static_cast<Bucket>(kFirstCasing + k), t, 16).color);
      return contrast(road, side);
    };
    CHECK(edge(Theme::Sun) >= 1.2 * edge(Theme::Day));
  }
}

// Arrow heads on the route: the same places however far the car is, pointing along it, none on a corner.
TEST(chevrons_stay_put_and_point_the_way) {
  std::vector<dm::LatLon> route;
  for (int i = 0; i <= 5; ++i) route.push_back(dm::destination({54.5, -1.5}, 0, i * 40.0));
  for (int i = 1; i <= 5; ++i) route.push_back(dm::destination(route[5], 90, i * 40.0));
  std::vector<double> cum(route.size(), 0.0);
  for (size_t i = 1; i < route.size(); ++i) cum[i] = cum[i - 1] + dm::distanceM(route[i - 1], route[i]);
  const auto a = dm::map::chevronsAhead(route, cum, 13, 100, 10), b = dm::map::chevronsAhead(route, cum, 17, 100, 10);
  CHECK_NEAR(a.front().alongM, 20, 1e-9);
  CHECK_EQ(a.size(), b.size());
  for (const auto& c : a) {
    CHECK(std::fabs(c.alongM - 200) > 3.9);
    CHECK_NEAR(c.bearingDeg, c.alongM < 200 ? 0 : 90, 0.5);
  }
  CHECK(a.back().alongM < 400);
  // Twice as far apart: every other one of the same.
  for (const auto& c : dm::map::chevronsAhead(route, cum, 13, 100, 20)) CHECK(std::any_of(a.begin(), a.end(), [&](const auto& d) { return d.alongM == c.alongM; }));
  CHECK(dm::map::chevronsAhead({}, {}, 0, 5, 10).empty());
}

// Further out and lower on faster roads; no bobbing in stop-and-go traffic; never past where it is going.
TEST(camera_settles_without_overshoot_and_waits_before_going_out) {
  CHECK(dm::map::pitchForSpeed(31) > dm::map::pitchForSpeed(9) + 8);
  // Driving along: 45 to 55 degrees (Redesign Guide 3.3). Below 20 mph the view rises as the car slows.
  for (double mph = 20; mph <= 80; mph += 5) CHECK(dm::map::pitchForSpeed(mph / 2.236936, 30) >= 45 && dm::map::pitchForSpeed(mph / 2.236936, 70) <= 55);
  for (double mph = 2; mph <= 20; mph += 2) CHECK(dm::map::pitchForSpeed(mph / 2.236936, 30) > dm::map::pitchForSpeed((mph - 2) / 2.236936, 30));
  CHECK(dm::map::pitchForSpeed(0, 30) < 40);
  CHECK(zoomForSpeed(5, 70) < zoomForSpeed(5, 20) - 1);  // a queue on a motorway is not a side street
  FollowCamera f;
  FollowInput in;
  in.pos = {51.5, -0.1};
  double t = 0;
  FollowPose p;
  auto go = [&](double v, double seconds, auto each) {
    in.speedMps = v;
    for (const double end = t + seconds; t < end; t += 0.05) {
      in.t = t;
      f.update(in);
      p = f.frame(t);
      each();
    }
  };
  go(9, 20, [] {});
  const double town = p.zoom;
  go(20, 2, [] {});  // a short burst
  CHECK(std::fabs(p.zoom - town) < 0.05);
  go(30, 12, [&] { CHECK(p.zoom >= zoomForSpeed(30) - 1e-3); });
  CHECK(std::fabs(p.zoom - zoomForSpeed(30)) < 0.05);
  go(9, 3, [&] { CHECK(p.zoom <= town + 1e-3); });
  CHECK(std::fabs(p.zoom - town) < 0.1);  // in again within three seconds
}

TEST(follow_glides_along_the_route_between_fixes) {
  // A straight road north, 1 km.
  std::vector<dm::LatLon> route;
  for (int i = 0; i <= 10; ++i) route.push_back(dm::destination({51.5, -0.1}, 0, i * 100.0));
  FollowCamera f;
  f.setRoute(route);
  FollowInput in;
  in.t = 10;
  in.pos = route[2];
  in.speedMps = 20;
  in.headingDeg = 0;
  in.onRoute = true;
  in.alongM = 200;
  f.update(in);
  // Frames at 60 per second for a second: the car moves on ~20 m, smoothly.
  FollowPose p;
  double last = 200;
  for (int i = 1; i <= 60; ++i) {
    p = f.frame(10 + i / 60.0);
    CHECK(p.alongM >= last - 1e-9);
    last = p.alongM;
  }
  CHECK_NEAR(p.alongM, 220, 2.0);
  CHECK_NEAR(dm::distanceM(p.pos, route[2]), 220 - 200, 2.5);
  CHECK_NEAR(p.bearingDeg, 0, 1e-6);
  // Never more than maxPredict past the last fix, however long the gap.
  for (int i = 0; i < 600; ++i) p = f.frame(11 + i / 60.0);
  CHECK(p.alongM <= 200 + 20 * FollowConfig{}.maxPredictS + 0.5);
  // Faster: further out.
  CHECK(zoomForSpeed(31) < zoomForSpeed(13));
  // A far jump (after a tunnel) snaps instead of sliding.
  in.t = 30;
  in.alongM = 900;
  in.pos = route[9];
  f.update(in);
  p = f.frame(30);
  CHECK_NEAR(p.alongM, 900, 0.5);
}

TEST(follow_neither_leaps_nor_runs_backwards) {
  std::vector<dm::LatLon> route;
  for (int i = 0; i <= 10; ++i) route.push_back(dm::destination({51.5, -0.1}, 0, i * 100.0));
  FollowCamera f;
  f.setRoute(route);
  FollowInput in;
  in.t = 10;
  in.pos = route[2];
  in.speedMps = 10;
  in.onRoute = true;
  in.alongM = 200;
  f.update(in);
  double last = f.frame(10.5).alongM;
  // A late fix corrects the same moment: 16 m on, and it glides there.
  in.alongM = 216;
  f.update(in);
  FollowPose p = f.frame(10.6);
  CHECK(p.alongM - last < 8);
  for (int i = 0; i < 20; ++i) p = f.frame(10.6 + i * 0.1);
  CHECK_NEAR(p.alongM, 241, 1.0);
  // The car has braked: the arrow waits for it.
  in.t = 12.6;
  in.alongM = 233;
  in.pos = dm::destination(route[0], 0, 233);
  in.speedMps = 2;
  f.update(in);
  last = p.alongM;
  for (int i = 0; i < 40; ++i) {
    p = f.frame(12.5 + i * 0.1);
    CHECK(p.alongM >= last - 1e-9);
    last = p.alongM;
  }
  // Another route: 200 m along the old one is not 200 m along the new one.
  std::vector<dm::LatLon> next;
  for (int i = 0; i <= 10; ++i) next.push_back(dm::destination(p.pos, 90, i * 100.0));
  const dm::LatLon before = p.pos;
  f.setRoute(next);
  CHECK(dm::distanceM(f.frame(16.5).pos, before) < 3);
}

TEST(follow_junction_zoom_is_lower_when_the_turn_is_far) {
  // Plan section 13: the view zooms in less for a turn 150 m away than for one 60 m away,
  // so the turn stays in view. Speed 0 keeps the cruise zoom fixed at 17.8.
  std::vector<dm::LatLon> route;
  for (int i = 0; i <= 10; ++i) route.push_back(dm::destination({51.5, -0.1}, 90, i * 100.0));
  auto zoomAtTurnDistance = [&](double alongM, double turnM) {
    FollowCamera f;
    f.setRoute(route);
    FollowInput in;
    in.t = 0;
    in.pos = route[static_cast<size_t>(alongM / 100.0)];
    in.speedMps = 0;
    in.headingDeg = 90;
    in.onRoute = true;
    in.alongM = alongM;
    in.nextTurnAtM = turnM;
    f.update(in);
    FollowPose p;
    for (int i = 1; i <= 400; ++i) p = f.frame(i / 60.0);
    return p;
  };
  const FollowPose far = zoomAtTurnDistance(400, 550);   // 150 m to the turn
  const FollowPose near = zoomAtTurnDistance(490, 550);  // 60 m to the turn
  CHECK(far.zoom <= 18.65);
  CHECK(near.zoom > far.zoom + 0.1);
  CHECK_NEAR(near.zoom, 18.8, 0.1);
}

TEST(follow_zoom_fits_the_road) {
  // The master plan's ranges (decision 9): motorway 14.1-14.6, A road 14.9-15.6, suburb 16.0-16.6, town 17.0-17.5, slow 18.0-18.2.
  auto z = [](double mph) { return zoomForSpeed(mph / 2.236936); };
  CHECK(z(70) >= 14.1 && z(70) <= 14.6);
  CHECK(z(57) >= 14.9 && z(57) <= 15.6);
  CHECK(z(42) >= 16.0 && z(42) <= 16.6);
  CHECK(z(28) >= 17.0 && z(28) <= 17.5);
  CHECK(z(8) >= 18.0 && z(8) <= 18.2);
  CHECK(zoomForSpeed(70 / 2.236936) < zoomForSpeed(30 / 2.236936));  // faster: further out
}

TEST(follow_turns_the_short_way_round) {
  FollowCamera f;
  FollowInput in;
  in.t = 0;
  in.pos = {51.5, -0.1};
  in.headingDeg = 350;
  f.update(in);
  in.headingDeg = 10;
  in.speedMps = 0;
  f.update(in);
  FollowPose p;
  for (int i = 1; i <= 120; ++i) p = f.frame(i / 60.0);
  // From 350 to 10 by way of 0, not 180.
  CHECK(p.bearingDeg < 15 || p.bearingDeg > 345);
}

// The route preview: both ends inside what the cards leave free, on a phone held upright and on one held sideways with its card on the left.
TEST(map_shows_a_box_clear_of_the_cards) {
  struct Room { int w, h; double top, bottom, left, right; };
  for (const Room r : {Room{1080, 2400, 368, 735, 126, 126}, Room{2400, 1080, 120, 84, 1226, 126}}) {
    for (const double span : {0.004, 0.08, 2.0}) {  // a village, a town, half the country
      Camera cam;
      cam.width = r.w;
      cam.height = r.h;
      dm::map::fitBox(cam, 54.0, -3.2, 54.0 + span / 3, -3.2 + span, r.top, r.bottom, r.left, r.right);
      cam.update();
      for (const auto& p : {dm::LatLon{54.0, -3.2}, dm::LatLon{54.0 + span / 3, -3.2 + span}}) {
        double x, y;
        CHECK(cam.project(Camera::mercX(p.lon) * cam.worldSize, Camera::mercY(p.lat) * cam.worldSize, &x, &y));
        CHECK(x > r.left - 1 && x < r.w - r.right + 1 && y > r.top - 1 && y < r.h - r.bottom + 1);
      }
    }
  }
}

TEST(map_pinch_preserves_the_ground_anchor) {
  Camera cam;
  cam.bearingDeg = 42;
  cam.update();
  double x, y, sx, sy;
  CHECK(cam.unproject(500, 1500, &x, &y));
  CHECK(transformView(cam, 500, 1500, 85, -60, 2));
  CHECK_NEAR(cam.zoom, 17, 0.001);
  CHECK(cam.project(x * 2, y * 2, &sx, &sy));
  CHECK_NEAR(sx, 585, 0.1);
  CHECK_NEAR(sy, 1440, 0.1);
  CHECK(!transformView(cam, 0, 0, 0, 0, 0));
}

TEST(follow_points_along_the_road_and_zooms_in_for_turns) {
  // A road east, 1 km.
  std::vector<dm::LatLon> route;
  for (int i = 0; i <= 10; ++i) route.push_back(dm::destination({51.5, -0.1}, 90, i * 100.0));
  FollowCamera f;
  f.setRoute(route);
  FollowInput in;
  in.t = 0;
  in.pos = route[1];
  in.speedMps = 0;      // stopped...
  in.headingDeg = 0;    // ...with the phone's heading meaningless (north)
  in.onRoute = true;
  in.alongM = 100;
  in.nextTurnAtM = 900;  // a turn far ahead
  f.update(in);
  FollowPose p;
  for (int i = 1; i <= 240; ++i) p = f.frame(i / 60.0);
  CHECK(std::fabs(p.headingDeg - 90) < 2);  // along the road, not north
  const double far = p.zoom;
  const double cruisePitch = p.pitchDeg;
  CHECK_NEAR(p.toTurnM, 800, 1);
  // 60 m from the turn: closer in.
  in.t = 5;
  in.alongM = 840;
  in.pos = route[8];
  f.update(in);
  for (int i = 1; i <= 300; ++i) p = f.frame(5 + i / 60.0);
  CHECK(p.zoom > far + 0.6);
  CHECK_NEAR(p.pitchDeg, 34, 0.5);  // the same tilt at every plain turn
  // Off the route (nearby, not on it): the car's own direction.
  in.t = 11;
  in.onRoute = false;
  in.headingDeg = 200;
  f.update(in);
  for (int i = 1; i <= 240; ++i) p = f.frame(11 + i / 60.0);
  CHECK(std::fabs(p.headingDeg - 200) < 3);
  CHECK_NEAR(p.pitchDeg, cruisePitch, 0.5);
  // The arrow's piece of route.
  const auto slice = f.routeSlice(870, 922);
  CHECK(slice.size() >= 2);
  CHECK_NEAR(dm::distanceM(slice.front(), slice.back()), 52, 1);
}

TEST(traffic_laid_onto_our_route) {
  // Our route: 2 km east in 100 m steps. The provider's: 9 points along the same road, slightly off.
  std::vector<dm::LatLon> ours, theirs;
  for (int i = 0; i <= 20; ++i) ours.push_back(dm::destination({51.5, -0.1}, 90, i * 100.0));
  for (int i = 0; i <= 8; ++i) theirs.push_back(dm::destination(dm::destination({51.5, -0.1}, 90, i * 250.0), 0, 4));
  // Slow from their point 2 (500 m) to 4 (1000 m); stopped 6 (1500 m) to 7 (1750 m).
  const auto s = dm::layTraffic(ours, theirs, {{6, 7, 2}, {2, 4, 1}});
  CHECK_EQ(s.size(), 2u);
  CHECK_NEAR(s[0].fromM, 500, 5);
  CHECK_NEAR(s[0].toM, 1000, 5);
  CHECK_EQ(s[0].level, 1);
  CHECK_NEAR(s[1].fromM, 1500, 5);
  CHECK_EQ(s[1].level, 2);
  // A point that went another way is dropped.
  theirs[3] = dm::destination(theirs[3], 0, 500);
  CHECK_EQ(dm::layTraffic(ours, theirs, {{3, 4, 1}}).size(), 0u);
  CHECK_EQ(dm::trafficLevel(1, 40, false), 1);
  CHECK_EQ(dm::trafficLevel(3, 40, false), 2);
  CHECK_EQ(dm::trafficLevel(0, 5, false), 2);
  CHECK_EQ(dm::trafficLevel(0, -1, true), 3);
}

// A deck lies on the road: as many lanes as arrows, the ones to use on their own side, and an arrow in each lane pointing its way.
TEST(lane_deck_lies_on_the_road) {
  using dm::map::DeckMesh;
  const std::vector<dm::LatLon> north = {{52.0, -1.0}, {52.0005, -1.0}, {52.001, -1.0}};  // 111 m, due north
  dm::LaneHint h;
  h.arrows = {"left", "through", "through;right"};
  h.use = {true, false, false};
  h.follow = {"left", "", ""};
  const DeckMesh m = dm::map::buildDeck(north, h);
  const auto across = [&](DeckMesh::Part p) {
    float lo = 1e9f, hi = -1e9f;
    for (const uint32_t i : m.idx[p]) lo = std::min(lo, m.verts[i].nx), hi = std::max(hi, m.verts[i].nx);
    return std::pair<double, double>{lo, hi};
  };
  CHECK_NEAR(across(DeckMesh::kRoad).first, -1.62, 0.01);
  CHECK_NEAR(across(DeckMesh::kRoad).second, 1.62, 0.01);
  CHECK_NEAR(across(DeckMesh::kUse).first, -1.5, 0.01);  // the left lane, and no other
  CHECK_NEAR(across(DeckMesh::kUse).second, -0.5, 0.01);
  // The lit arrow is in the left lane and reaches further left of its middle than right of it.
  const auto lit = across(DeckMesh::kArrowsUse);
  CHECK(lit.first >= -1.5 && lit.second <= -0.5 && -1.0 - lit.first > 0.3 && lit.second + 1.0 < 0.1);
  CHECK_NEAR(across(DeckMesh::kArrows).second, 1.42, 0.01);  // "right", in the right lane
  for (const auto& part : m.idx) for (const uint32_t i : part) CHECK(m.verts[i].y > -0.5f && m.verts[i].y < 112.0f);
  // Nothing to draw: too short, one lane, or a count that does not agree.
  CHECK(dm::map::buildDeck({{52.0, -1.0}, {52.0001, -1.0}}, h).verts.empty());
  h.use = {true};
  CHECK(dm::map::buildDeck(north, h).verts.empty());
}

TEST(lane_decks_survive_the_way_to_the_map) {
  dm::LaneDeck d;
  d.fromM = 120.5;
  d.toM = 260;
  d.lanes.arrows = {"left", "", "through;right"};
  d.lanes.use = {false, true, true};
  d.lanes.follow = {"", "", "through"};
  const auto back = dm::map::readDecks(dm::map::writeDecks({d, d}));
  CHECK_EQ(back.size(), static_cast<size_t>(2));
  if (back.size() == 2) {
    CHECK(back[1].lanes.arrows == d.lanes.arrows && back[1].lanes.use == d.lanes.use && back[1].lanes.follow == d.lanes.follow);
    CHECK_NEAR(back[1].fromM, 120.5, 0.01);
  }
  CHECK(dm::map::readDecks("").empty());
  CHECK(dm::map::readDecks("5\t9\tleft\nrubbish\n\t\t\n").empty());
}

// A slim tile draws the same with less in it: unread layers and properties go, and what looks alike is held together.
TEST(slim_tile_draws_the_same) {
  std::string extra;
  bytesField(extra, 1, "addresses");
  field(extra, 15, 0);
  varint(extra, 2);
  std::string full = testTile() + testTile();  // two of each layer
  bytesField(full, 3, extra);
  const std::string slim = dm::map::slimTile(full);
  CHECK(slim.size() < full.size());
  const Tile a = decodeTile(full), b = decodeTile(slim);
  CHECK(a.layer("addresses") != nullptr && b.layer("addresses") == nullptr);
  const TileGeometry g = buildTile(a, 14), h = buildTile(b, 14);
  CHECK_EQ(g.fillIdx.size(), h.fillIdx.size());
  CHECK_EQ(g.lineIdx.size(), h.lineIdx.size());
  for (int k = 0; k < dm::map::kBucketCount; ++k) CHECK_EQ(g.ranges[k].count, h.ranges[k].count);
  // The hole in the water is still a hole.
  const auto* water = b.layer("water_polygons");
  CHECK(water && !water->features.empty() && water->features[0].polygons.size() == 1 && water->features[0].polygons[0].size() == 2);
  CHECK(b.layer("streets")->features.size() == 2);  // the slip road is drawn narrower: held apart
  CHECK(dm::map::slimTile(slim) == slim);
  CHECK(dm::map::slimTile("").empty());
}
