#pragma once
// What stands on the road and over it in the immersive view: traffic lights, zebra and signal crossings, stop lines, and the bridges that
// go over the route. Simple shapes in metres, from what the map has: where it says nothing, nothing stands.
//
// The lamps of a traffic light are all lit alike: the app does not know which one is on.

#include <cstdint>
#include <vector>

#include "dm/geo.hpp"
#include "dm/guidance.hpp"

namespace dm::map {

struct SceneVertex {
  float x, y, up;  // metres east, south and above the origin
  uint8_t r, g, b, a;
};

struct SceneMesh {
  std::vector<SceneVertex> verts;
  std::vector<uint32_t> paint;    // flat on the road
  std::vector<uint32_t> solid;    // standing on it
  std::vector<uint32_t> bridges;  // over it: drawn see-through
  std::vector<uint32_t> glow;     // light: hides nothing behind it
  LatLon origin;
  bool empty() const { return paint.empty() && solid.empty() && bridges.empty() && glow.empty(); }
};

struct SceneItem {
  enum Kind { Signal, Zebra, SignalCrossing };
  Kind kind = Signal;
  LatLon at;
  double bearingDeg = 0;  // the way the car goes there
  double halfM = 3.2;     // from the middle of the road to its edge
  bool oneWay = false;    // all of the road goes that way: the stop line is across the whole of it
  // Lanes are drawn there: the lights stand this far from the route's line, on its left and its right, and no line is painted. 0: they are not.
  double leftM = 0, rightM = 0;
};

// How big things are drawn. The route is drawn wider than the road is, and from up there a light as high as it really is would be a dot.
struct SceneScale {
  double leastHalfM = 0;  // the road is drawn at least this wide, from its middle: the lights stand clear of the route's line
  double larger = 1.5;    // how many times their own size
};
// For a camera that sees `metrePx` pixels to the metre on the ground, at so many pixels to the dp.
SceneScale sceneScale(double metrePx, double density, double routePx);

SceneMesh buildScene(const std::vector<SceneItem>& items, LatLon origin, SceneScale scale = {});

// Lane guidance in space, over the lanes that lane_deck.hpp paints: a wall of light along the lanes to use, and over the end of each lane
// a board with its arrow, lit for those to use. The boards hang in the air on purpose: they are the app's, not a sign that is there.
// `laneM`: how wide a lane is drawn. `light`: the route's colour as 0xRRGGBB.
void addLanes(SceneMesh& mesh, const std::vector<LatLon>& line, const LaneHint& lanes, bool twoWay, double laneM, uint32_t light);

// A road on a bridge near the route, in metres from the mesh's origin (east, south).
struct BridgeLine {
  struct Point {
    double x, y;
  };
  std::vector<Point> points;
  double halfM = 3.0;
};

// Raises the bridges that cross over the route, and gives those that the route is on a wall on either side. A bridge that only touches the
// route, or runs beside it, is left as it is on the map.
void addBridges(SceneMesh& mesh, const std::vector<BridgeLine>& bridges, const std::vector<BridgeLine::Point>& route);

}  // namespace dm::map
