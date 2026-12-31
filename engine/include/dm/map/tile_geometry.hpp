#pragma once
// One map tile, ready for the GPU: triangles grouped by style bucket, in tile
// coordinates 0..1 (x east, y south), plus label candidates.

#include <cstdint>
#include <string>
#include <vector>

#include "dm/map/mvt.hpp"
#include "dm/map/style.hpp"
#include "dm/map/tessellate.hpp"

namespace dm::map {

struct TileLabel {
  enum class Kind : uint8_t { Place, Road, RoadRef, Junction } kind = Kind::Place;
  std::string text;
  float x = 0, y = 0;    // anchor in tile coordinates (0..1)
  float angle = 0;       // road direction, radians from east (clockwise, y down)
  float rank = 0;        // higher shows first
  float minZoom = 0;     // hidden below this zoom
  // Road names and numbers only: 1 motorway and trunk, 2 primary (A roads),
  // 3 secondary and tertiary, 4 minor roads. Places leave it at 0.
  uint8_t tier = 0;
  float curve = 0;       // how fast the road turns there, radians in the width of a tile (clockwise on the screen is positive). Road numbers: 1 for a white one, as
                         // on the signs of an A road that is no primary route
};

struct TileGeometry {
  struct Range {
    uint32_t first = 0, count = 0;  // into fillIdx or lineIdx
  };
  std::vector<Vec2> fill;
  std::vector<uint32_t> fillIdx;
  std::vector<LineVertex> line;
  std::vector<uint32_t> lineIdx;
  Range ranges[kBucketCount];
  std::vector<TileLabel> labels;

  size_t bytes() const {
    return fill.size() * sizeof(Vec2) + fillIdx.size() * 4 + line.size() * sizeof(LineVertex) + lineIdx.size() * 4;
  }
};

// The building the point (tile coordinates) is in, as one filled shape in kBuilding and its outline in kBuildingEdge; empty when
// the point is in none: a place on a road or in a garden is not guessed at.
TileGeometry buildingAt(const Tile& tile, float x, float y);

// `tileZoom`: the tile's zoom level (decides which labels it offers).
TileGeometry buildTile(const Tile& tile, int tileZoom);

}  // namespace dm::map
