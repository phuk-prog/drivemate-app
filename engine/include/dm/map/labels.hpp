#pragma once
// Label placement: picks which place names, road names and road numbers to
// show this frame and where, without overlaps. The app draws the text itself
// (Android's text engine), so the engine only needs a size estimate.

#include <array>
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
  float curve = 0; // a name along a bend: how far its ends lie below its middle (above: less than 0), in halves of its length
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
  // Road names by tier (index 1..4, see TileLabel::tier): a tier shows at and
  // above its zoom. Set by zoom only, so panning never adds or removes names.
  // Minor roads (tiers 3 and 4) are named only close up, and only when the driver wants that (setStreetNames).
  std::array<float, 5> roadTierMinZoom{0.0f, 5.5f, 9.5f, 999.0f, 999.0f};
  void setStreetNames(bool on) { roadTierMinZoom[3] = on ? 14.6f : 999.0f, roadTierMinZoom[4] = on ? 15.6f : 999.0f; }
  // Keep clear of these screen rectangles (turn card, speed, the car): x0, y0, x1, y1.
  std::vector<std::array<float, 4>> keepClear;
};

std::vector<ScreenLabel> placeLabels(const Camera& cam, const std::vector<LabelInput>& tiles, const LabelOptions& opt);

// The same into lists that are kept from frame to frame, so that a frame asks for no memory.
class LabelPlacer {
 public:
  const std::vector<ScreenLabel>& place(const Camera& cam, const std::vector<LabelInput>& tiles, const LabelOptions& opt);

  struct Candidate {
    const TileLabel* label;
    float x, y, angle, size, alpha, curve;
    double wx, wy;  // world anchor: a fixed place on the map, for a stable order
  };
  struct Box {
    float x0, y0, x1, y1;
    bool hits(const Box& o) const { return x0 < o.x1 && o.x0 < x1 && y0 < o.y1 && o.y0 < y1; }
  };
  struct Shown {  // a name already placed, and where
    size_t hash;
    const std::string* text;
    float x, y;
  };

 private:
  std::vector<Candidate> cands_;
  std::vector<Box> taken_;
  std::vector<Shown> shown_;
  std::vector<ScreenLabel> out_;
};

}  // namespace dm::map
