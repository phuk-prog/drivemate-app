#pragma once
#include "dm/geo.hpp"
#include <array>

namespace dm::map {
struct XY { double x = 0, y = 0; };
struct ScreenPoint { double x = 0, y = 0; bool visible = false; };
XY mercator(LatLon p);
LatLon latLon(XY p);
struct Pose { LatLon centre; double bearing = 0; };
// Visual smoothing only; never changes the GPS estimate, matched position or route.
Pose smoothPose(Pose previous, Pose target, double dt);

// Own perspective camera. Coordinates are world-normalised Mercator; height is metres.
// The car's anchor stays below centre, leaving space to see the road ahead.
class Camera {
 public:
  Camera(LatLon centre, double zoom, double bearing, double pitch,
         double width, double height, double anchor = .72);
  ScreenPoint project(XY p, double heightM = 0) const;
  XY ground(double screenX, double screenY) const;
  double metresPerPixel() const { return metresPerPixel_; }
 private:
  XY centre_;
  double scale_, cosB_, sinB_, cosP_, sinP_, focal_, width_, height_, anchor_, metresPerPixel_;
};
} // namespace dm::map
