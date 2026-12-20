#pragma once
// Mapbox Vector Tile (v2) decoder: layers of points, lines and polygons in
// tile coordinates (0..extent, y down), with their properties.
// https://github.com/mapbox/vector-tile-spec/tree/master/2.1

#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace dm::map {

struct Point {
  int32_t x = 0, y = 0;
};

using Ring = std::vector<Point>;

struct Value {
  enum class Type { None, String, Number, Bool } type = Type::None;
  std::string_view str;  // points into the tile's bytes
  double num = 0;
  bool b = false;
};

class Layer;

struct Feature {
  enum class Geom { Unknown = 0, Point = 1, Line = 2, Polygon = 3 } type = Geom::Unknown;
  // Points: one ring of points. Lines: one ring per line.
  // Polygons: rings grouped by polygon, outer ring first, then its holes.
  std::vector<std::vector<Ring>> polygons;  // polygons only
  std::vector<Ring> lines;                  // lines and points
  std::vector<uint32_t> tags;               // key index, value index, ...
  const Layer* layer = nullptr;

  // The property `key`, or a None value.
  Value get(std::string_view key) const;
  std::string_view str(std::string_view key) const { return get(key).str; }
  bool is(std::string_view key, std::string_view value) const { return get(key).str == value; }
  bool flag(std::string_view key) const;  // true for true, "yes", 1
};

class Layer {
 public:
  std::string_view name;
  uint32_t extent = 4096;
  std::vector<std::string_view> keys;
  std::vector<Value> values;
  std::vector<Feature> features;
};

struct Tile {
  // Owns the data the string views point into (on the heap, so moving the tile keeps them valid).
  std::unique_ptr<std::string> bytes;
  std::vector<Layer> layers;
  const Layer* layer(std::string_view name) const;
};

// Decodes `bytes` (moved into the result). Throws std::runtime_error when damaged.
Tile decodeTile(std::string bytes);

}  // namespace dm::map
