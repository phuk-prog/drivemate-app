#pragma once
// Label placement: picks which place names, road names and road numbers to
// show this frame and where, without overlaps. The app draws the text itself
// (Android's text engine), so the engine only needs a size estimate.

#include <string>
#include <vector>

#include "dm/map/camera.hpp"
#include "dm/map/tile_geometry.hpp"

namespace dm::map {

struct ScreenLabel {
  TileLabel::Kind kind;
  std::string text;
  float x, y;      // centre, screen pixels
  float angle;     // radians, kept upright (-90..90 degrees)
  float size;      // text size, pixels
  float alpha;     // fades out towards the horizon
};

struct LabelInput {
  const TileGeometry* tile;
  int z, x, y;  // the data tile's key (anchors are in its coordinates)
};

struct LabelOptions {
  float density = 3.0f;     // screen pixels per dp
  float placeSize = 15.0f;  // dp
  float roadSize = 13.0f;   // dp
  float refSize = 13.0f;    // dp
  float charWidth = 0.58f;  // average character width, in text sizes
  // Keep clear of these screen rectangles (turn card, speed, the car): x0, y0, x1, y1.
  std::vector<std::array<float, 4>> keepClear;
};

std::vector<ScreenLabel> placeLabels(const Camera& cam, const std::vector<LabelInput>& tiles, const LabelOptions& opt);

}  // namespace dm::map
