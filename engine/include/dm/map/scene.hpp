#pragma once
// What stands on the road and over it in the immersive view: traffic lights, zebra and signal crossings, stop lines, and the bridges that
// go over the route. Simple shapes in metres, from what the map has: where it says nothing, nothing stands.
//
// The lamps of a traffic light are all lit alike: the app does not know which one is on.

#include <cstdint>
#include <vector>

#include "dm/geo.hpp"

namespace dm::map {

struct SceneVertex {
  float x, y, up;  // metres east, south and above the origin
  uint8_t r, g, b, a;
};

struct SceneMesh {
  std::vector<SceneVertex> verts;
  std::vector<uint32_t> kerb, surface;  // the road of the route (road_view.hpp)
  std::vector<uint32_t> paint;    // flat on the road
  std::vector<uint32_t> solid;    // standing on it
  std::vector<uint32_t> bridges;  // over it: drawn see-through
  LatLon origin;
  bool empty() const { return paint.empty() && solid.empty() && bridges.empty() && surface.empty(); }
};

struct SceneItem {
  enum Kind { Signal, Zebra, SignalCrossing, SpeedCamera };
  Kind kind = Signal;
  LatLon at;
  double bearingDeg = 0;  // the way the car goes there
  double halfM = 3.2;     // from the middle of the road to its edge
  bool oneWay = false;    // all of the road goes that way: the stop line is across the whole of it
};

// How big things are drawn. The route is drawn wider than the road is, and from up there a light as high as it really is would be a dot.
struct SceneScale {
  double leastHalfM = 0;  // the road is drawn at least this wide, from its middle: the lights stand clear of the route's line
  double larger = 1.5;    // how many times their own size
};
// For a camera that sees `metrePx` pixels to the metre on the ground, at so many pixels to the dp.
SceneScale sceneScale(double metrePx, double density, double routePx);

SceneMesh buildScene(const std::vector<SceneItem>& items, LatLon origin, SceneScale scale = {});

// A road on a bridge near the route, in metres from the mesh's origin (east, south).
struct BridgeLine {
  struct Point {
    double x, y;
  };
  std::vector<Point> points;
  double halfM = 3.0;
};

// The line down the middle of the other roads round about, so that the route's road is not the only one with paint on it. In metres from
// the mesh's origin; `route`: where the route runs, which has its own.
void addMiddles(SceneMesh& mesh, const std::vector<std::vector<BridgeLine::Point>>& roads, const std::vector<BridgeLine::Point>& route, uint32_t paint);

// Raises the bridges that cross over the route, and gives those that the route is on a wall on either side. A bridge that only touches the
// route, or runs beside it, is left as it is on the map.
void addBridges(SceneMesh& mesh, const std::vector<BridgeLine>& bridges, const std::vector<BridgeLine::Point>& route);

}  // namespace dm::map
