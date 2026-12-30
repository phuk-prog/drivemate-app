#pragma once
// Things pinned to the route on the map: speed cameras, traffic lights, speed
// bumps, the destination, and a plate naming the road after the next turn.
// The engine picks which show and where; the app draws the pictures.

#include <array>
#include <string>
#include <vector>

#include "dm/geo.hpp"
#include "dm/map/camera.hpp"

namespace dm::map {

// The numbers go to the app with the labels, after TileLabel::Kind.
enum class MarkerKind { Camera = 10, Signal = 11, Hump = 12, Destination = 13, NextRoad = 14,
                        Differs = 18,    // where a provider's map and ours disagree
                        Limit = 19,      // the speed limit changes; the text is the new one
                        // Places round about, not on the route. The text, if any, is a price.
                        Fuel = 20, Parking = 21, Charging = 22, Food = 23, Services = 24,
                        WayIn = 25 };    // where a car goes into a car park
constexpr bool isPlace(MarkerKind k) { return k >= MarkerKind::Fuel && k <= MarkerKind::WayIn; }

struct RouteMarker {
  MarkerKind kind = MarkerKind::Camera;
  double alongM = 0;  // distance along the route
  LatLon pos;
  std::string text;   // NextRoad: the road's name
};

struct ScreenMarker {
  MarkerKind kind;
  std::string text;
  float x, y;   // where it touches the road, screen pixels
  float size;   // height of the picture, pixels
  float alpha;
};

struct MarkerOptions {
  float density = 3.0f;    // screen pixels per dp
  double carAlongM = 0;    // markers already passed are not shown
  // Not under the cards: x0, y0, x1, y1.
  std::vector<std::array<float, 4>> keepClear;
};

// Most important first where they would overlap: destination, camera, the
// road plate, lights, then bumps. Cameras show for a mile, lights for half a
// mile and bumps for 500 m; the destination whenever it is in view.
std::vector<ScreenMarker> placeMarkers(const Camera& cam, const std::vector<RouteMarker>& markers,
                                       const MarkerOptions& opt);
// The same into lists that are kept from frame to frame, so that a frame asks for no memory.
struct MarkerWork {
  std::vector<const RouteMarker*> order;
  std::vector<std::array<float, 4>> taken;
  std::vector<ScreenMarker> out;  // the answer
};
void placeMarkers(const Camera& cam, const std::vector<RouteMarker>& markers, const MarkerOptions& opt, MarkerWork& work);

// The space a marker covers on screen, for keeping road names off it.
std::array<float, 4> markerBox(const ScreenMarker& m);

// Arrow heads on the route: `count` of them from `fromM` on, every `stepM` metres measured from the route's start, so that the same ones
// come back frame after frame. `cumM`: how far along each point is. Those on a sharp corner are left out: they would point into the wall.
struct Chevron {
  double alongM;
  LatLon at;
  double bearingDeg;
};
std::vector<Chevron> chevronsAhead(const std::vector<LatLon>& route, const std::vector<double>& cumM, double fromM, int count, double stepM);
// The same into `out`, whose room is used again: for every frame.
void chevronsAhead(const std::vector<LatLon>& route, const std::vector<double>& cumM, double fromM, int count, double stepM, std::vector<Chevron>& out);

}  // namespace dm::map
