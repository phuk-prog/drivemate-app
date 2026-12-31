#include <algorithm>
#include <array>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iterator>
#include <map>
#include <random>
#include <string>
#include <vector>

#include "check.hpp"
#include "dm/data_delta.hpp"
#include "dm/gzip_same.hpp"
#include "dm/map/pmtiles.hpp"
#include "dm/routing_core.hpp"

namespace {

std::string path(const char* name) { return std::string("/tmp/dm-delta-test-") + name; }
void write(const std::string& to, const std::string& bytes) { std::ofstream(to, std::ios::binary) << bytes; }
std::string read(const std::string& from) {
  std::ifstream f(from, std::ios::binary);
  return {std::istreambuf_iterator<char>(f), {}};
}
template <class T>
void put(std::string& s, T v) {
  s.append(reinterpret_cast<const char*>(&v), sizeof v);
}

struct Road {
  int64_t way;
  uint32_t cost;
  std::vector<std::array<int64_t, 3>> points;  // lat, lon (micro-degrees), node
  std::vector<int64_t> to;                     // the ways its arcs lead to
};

// A routing core of these roads, laid out as build_core.cpp writes it. The arcs
// mean nothing; they only have to follow the roads' numbers.
std::string core(const std::vector<Road>& roads, const std::vector<int64_t>& copies) {
  std::map<int64_t, uint32_t> number;
  std::vector<int64_t> ways;
  for (const Road& r : roads) {
    number[r.way] = static_cast<uint32_t>(number.size());
    ways.push_back(r.way);
  }
  std::sort(ways.begin(), ways.end());
  const auto nc = static_cast<uint32_t>(roads.size()), nx = static_cast<uint32_t>(copies.size());
  std::string seg, pts, arcs, firsts, moves, moveFirsts, cellKeys, cellFirst, cellSeg, parts;
  uint32_t points = 0, arcCount = 0, moveCount = 0;
  std::map<uint64_t, std::vector<uint32_t>> cells;
  for (uint32_t i = 0; i < nc; ++i) {
    const Road& r = roads[i];
    put(seg, points);
    put(seg, static_cast<uint32_t>(std::lower_bound(ways.begin(), ways.end(), r.way) - ways.begin()));
    put(seg, r.cost);
    put(seg, r.cost + 7);
    put(seg, uint32_t{3});
    for (const auto& p : r.points) {
      put(pts, static_cast<uint64_t>(p[0] - 50'000'000) | static_cast<uint64_t>(p[1] + 8'000'000) << 24 | static_cast<uint64_t>(p[2]) << 48);
      put(pts, static_cast<uint32_t>(p[2] >> 16));
      auto& c = cells[static_cast<uint64_t>(p[0] / 5000) << 32 | static_cast<uint32_t>((p[1] + 180'000'000) / 5000)];
      if (c.empty() || c.back() != i) c.push_back(i);
      ++points;
    }
  }
  put(seg, points);
  for (int i = 0; i < 4; ++i) put(seg, uint32_t{0});
  const uint32_t states = nc * 2 + nx;
  for (uint32_t s = 0; s < states; ++s) {
    put(parts, s % 3);
    put(firsts, arcCount);
    put(moveFirsts, moveCount);
    const Road& r = roads[s < nc * 2 ? s / 2 : number[copies[s - nc * 2]]];
    for (int64_t w : r.to) {
      const auto it = number.find(w);
      if (it == number.end()) continue;
      const uint32_t to = it->second * 2 + (s & 1);
      put(arcs, to);
      put(arcs, r.cost + static_cast<uint32_t>(w % 100));
      put(arcs, (w % 2 ? to + 1 : 0) | (static_cast<uint32_t>(w % 5) << 25));
      ++arcCount;
      put(moves, to);
      put(moves, r.cost);
      ++moveCount;
    }
  }
  put(firsts, arcCount);
  put(moveFirsts, moveCount);
  uint32_t entries = 0;
  for (const auto& [key, list] : cells) {
    put(cellKeys, key);
    put(cellFirst, entries);
    for (uint32_t i : list) put(cellSeg, i);
    entries += static_cast<uint32_t>(list.size());
  }
  put(cellFirst, entries);
  std::string out = "DMCORE04";
  for (uint32_t v : {nc, points, nc, arcCount, arcCount, static_cast<uint32_t>(cells.size()), entries, 5000u, nx}) put(out, v);
  put(out, int32_t{50'000'000});
  put(out, int32_t{-8'000'000});
  put(out, uint32_t{1});
  out += seg + pts;
  for (int64_t w : ways) put(out, w);
  for (int64_t c : copies) put(out, number[c] * 2);
  out += parts;
  put(out, uint32_t{3});
  for (uint32_t p = 0; p < 3; ++p) put(out, (states + 2 - p) / 3);
  for (int side = 0; side < 2; ++side) out += firsts + arcs;
  out += moveFirsts + moves + cellKeys + cellFirst + cellSeg;
  return out;
}

std::vector<Road> town(std::mt19937& g, int count) {
  std::vector<Road> roads;
  for (int i = 0; i < count; ++i) {
    Road r{1000 + i * 10, static_cast<uint32_t>(g() % 60000), {}, {}};
    int64_t lat = 53'000'000 + g() % 100'000, lon = -2'000'000 + static_cast<int64_t>(g() % 100'000);
    for (int k = 0, n = 2 + static_cast<int>(g() % 6); k < n; ++k)
      r.points.push_back({lat += g() % 900, lon += g() % 900, 9'000'000'000 + static_cast<int64_t>(g() % 1'000'000)});
    for (int k = 0, n = static_cast<int>(g() % 5); k < n; ++k) r.to.push_back(1000 + static_cast<int64_t>(g() % static_cast<unsigned>(count)) * 10);
    roads.push_back(r);
  }
  return roads;
}

bool throws(const std::function<void()>& f) {
  try {
    f();
  } catch (const dm::RoutingError&) {
    return true;
  }
  return false;
}

}  // namespace

TEST(delta_rebuilds_the_new_routing_core_exactly) {
  std::mt19937 g(11);
  auto roads = town(g, 3000);
  std::vector<int64_t> copies;
  for (int i = 0; i < 40; ++i) copies.push_back(roads[g() % roads.size()].way);
  write(path("old"), core(roads, copies));
  // A week: a road goes, one comes in the middle (so every later number moves), one slows, one is redrawn.
  auto later = roads;
  later[1500].cost += 900;
  later[2000].points[1][0] += 40;
  Road fresh = later[10];
  fresh.way = 555;
  fresh.to = {1000, 1010};
  later[20].to.push_back(555);
  later.insert(later.begin() + 700, fresh);
  later.erase(later.begin() + 100);
  std::erase(copies, roads[100].way);
  copies.push_back(555);
  write(path("new"), core(later, copies));
  dm::makeDelta(path("old"), path("new"), path("delta"));
  CHECK(dm::applyDelta(path("old"), path("delta"), path("out")));
  CHECK(read(path("out")) == read(path("new")));
  CHECK(read(path("delta")).size() * 100 < read(path("new")).size());

  // Stopping, a wrong old file and a damaged delta all leave no file behind.
  std::remove(path("out").c_str());
  CHECK(!dm::applyDelta(path("old"), path("delta"), path("out"), [](double) { return false; }));
  CHECK(read(path("out")).empty());
  CHECK(throws([] { dm::applyDelta(path("new"), path("delta"), path("out")); }));
  std::string cut = read(path("delta"));
  write(path("cut"), cut.substr(0, cut.size() / 2));
  CHECK(throws([] { dm::applyDelta(path("old"), path("cut"), path("out")); }));
  CHECK(read(path("out")).empty());
}

TEST(delta_rebuilds_a_map_pack_exactly) {
  // The built-in style of pack: a few squares, one changed, one new, one gone.
  std::mt19937 g(3);
  auto square = [&](int seed) {
    std::mt19937 s(static_cast<unsigned>(seed));
    std::string t;
    for (int i = 0; i < 20000; ++i) t.push_back(static_cast<char>(s() % 40));
    return t;
  };
  auto varint = [](std::string& s, uint64_t v) {
    for (; v >= 128; v >>= 7) s.push_back(static_cast<char>(v | 128));
    s.push_back(static_cast<char>(v));
  };
  auto pack = [&](const std::map<uint64_t, std::string>& tiles) {
    std::string dir, data;
    std::vector<size_t> size;
    for (const auto& [id, t] : tiles) {
      const auto z = dm::gzipSame(reinterpret_cast<const uint8_t*>(t.data()), t.size());
      data.append(z.begin(), z.end());
      size.push_back(z.size());
    }
    varint(dir, tiles.size());
    uint64_t last = 0;
    for (const auto& [id, t] : tiles) {
      varint(dir, id - last);
      last = id;
    }
    for (size_t i = 0; i < size.size(); ++i) varint(dir, 1);
    for (size_t s : size) varint(dir, s);
    for (size_t i = 0; i < size.size(); ++i) varint(dir, i == 0 ? 1 : 0);
    std::string out("PMTiles\x03", 8);
    const std::string meta = "{}";
    for (uint64_t v : {uint64_t{127}, uint64_t{dir.size()}, 127 + uint64_t{dir.size()}, uint64_t{2}, uint64_t{0}, uint64_t{0},
                       129 + uint64_t{dir.size()}, uint64_t{data.size()}, uint64_t{0}, uint64_t{0}, uint64_t{0}})
      put(out, v);
    out += std::string("\x01\x01\x02\x01\x00\x0e", 6);
    out.resize(127, '\0');
    return out + dir + meta + data;
  };
  std::map<uint64_t, std::string> tiles;
  for (int i = 0; i < 8; ++i) tiles[static_cast<uint64_t>(5 + i * 3)] = square(i);
  write(path("old"), pack(tiles));
  tiles[11].replace(7000, 3, "a new road");
  tiles[12] = square(99);
  tiles.erase(20);
  write(path("raw"), pack(tiles));
  dm::rewritePack(path("raw"), path("new"));
  const auto m = dm::map::PmTiles::open(path("new"));
  std::string got;
  CHECK(m->tile({2, 0, 0}, &got) && got == tiles[5]);
  dm::makeDelta(path("old"), path("new"), path("delta"));
  CHECK(dm::applyDelta(path("old"), path("delta"), path("out")));
  CHECK(read(path("out")) == read(path("new")));
  CHECK(read(path("delta")).size() < 20000);  // about the new square, not all eight
}

TEST(gzip_is_readable_and_never_changes) {
  std::mt19937 g(5);
  for (int i = 0; i < 200; ++i) {
    std::string s(g() % 3000, '\0');
    const unsigned most = 1 + g() % 255;
    for (char& c : s) c = static_cast<char>(g() % most);
    s += s.substr(0, s.size() / 2);
    const auto z = dm::gzipSame(reinterpret_cast<const uint8_t*>(s.data()), s.size());
    CHECK(dm::map::inflateBytes(z.data(), z.size()) == s);
  }
  // The bytes themselves: another result here means old and new phones would disagree about every map pack.
  std::string road;
  for (int i = 0; i < 500; ++i) road += "Stockport Road " + std::to_string(i * i) + ";";
  const auto z = dm::gzipSame(reinterpret_cast<const uint8_t*>(road.data()), road.size());
  uint32_t h = 2166136261u;
  for (uint8_t b : z) h = (h ^ b) * 16777619u;
  CHECK_EQ(z.size(), size_t{1682});
  CHECK_EQ(h, 2182184101u);
}
