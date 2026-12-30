#pragma once
// How high buildings are, where OpenStreetMap says so: uk-heights.dmhigh (Drivemate-map/tools/routing_core/building_heights.py).
// The map pictures have only the outlines. A building that is not in the file is drawn flat: its height is not known.

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "dm/map/mvt.hpp"

namespace dm::map {

// A corner of a building in space: place in the tile (0..1), metres above the ground, and how light that side is. `part`: a wall (0),
// a pitched roof (1) or a tree (2). `along`: metres along the wall, for its windows; below 0: a wall without any.
struct HighVertex {
  float x, y, up, light;
  float part = 0, along = -1;
};
struct HighMesh {
  std::vector<HighVertex> verts;
  std::vector<uint32_t> idx;
  // One building or tree of it: its triangles, its middle in the tile (0..1) and how far it reaches from there.
  struct Part {
    uint32_t first, count;
    float x, y, reach;
    bool tree;
  };
  std::vector<Part> parts;
};

class Heights {
 public:
  struct Known {
    float x, y;  // a point in the building, in the tile (0..1)
    float metres;
  };
  static std::shared_ptr<const Heights> open(const std::string& path);  // null when it is missing or damaged
  ~Heights();
  Heights(const Heights&) = delete;
  Heights& operator=(const Heights&) = delete;
  // For a tile of zoom 14, by x.
  std::vector<Known> tile(int x, int y) const;

 private:
  Heights() = default;
  int fd_ = -1;
  void* map_ = nullptr;
  size_t size_ = 0;
  const uint8_t *keys_ = nullptr, *starts_ = nullptr, *known_ = nullptr;
  int32_t tiles_ = 0;
};

// Walls and roofs of the buildings of a tile that have a height. `tileM`: how many metres the tile is across; above 0, buildings without a
// height get one that is usual in Britain for their size on the ground (the immersive view), and houses get a pitched roof. It is a guess, for
// the look of a street.
HighMesh raise(const Tile& tile, const std::vector<Heights::Known>& known, double tileM = 0);

// Only the building at a place in the tile (0..1), or else the nearest with a corner within `reach` of it: a landmark. Empty when there is none.
HighMesh raiseOne(const Tile& tile, const std::vector<Heights::Known>& known, float x, float y, float reach, double tileM);

// Trees in the woods and forests the map has, beside the roads only and never on one. Where each stands is not known: only that it is a wood.
void addTrees(HighMesh& mesh, const Tile& tile, double tileM);

// What is usual for a building of so many square metres; 0: too small to be one.
float usualHeightM(double groundM2);

}  // namespace dm::map
