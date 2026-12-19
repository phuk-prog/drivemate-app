#pragma once
#include "dm/map_camera.hpp"
#include <cstdint>
#include <span>
#include <string>
#include <vector>
namespace dm::map {
enum class Kind { Land, Green, Water, Building, Path, Street, MainRoad, Motorway, Rail, Label, RoadLabel };
struct Feature {
  Kind kind = Kind::Land;
  int type = 0; // MVT point=1, line=2, polygon=3
  std::string name;
  double heightM = 0;
  bool bridge = false, tunnel = false;
  std::vector<XY> points;
  std::vector<int> parts; // vertex offsets, keeps polygon holes and disjoint lines
};
// Decompressed MVT v1/v2, Shortbread and OpenMapTiles layers. Rejects damaged
// geometry and bounded allocations; display geometry never feeds the router.
std::vector<Feature> decodeTile(std::span<const uint8_t> data, int z, int x, int y);
} // namespace dm::map
