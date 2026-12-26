#pragma once
// The map camera: a 3D heading-up view of the Web Mercator plane.
//
// World coordinates are Mercator pixels at the camera's zoom (x east, y south,
// the world is 512 * 2^zoom pixels wide). The camera
// looks at `center`, which appears at `centerY` down the screen (the car sits
// low on screen so more road ahead is visible), tilted by `pitch` and turned so
// `bearing` points up.

#include <array>
#include <vector>

#include "dm/map/pmtiles.hpp"

namespace dm::map {

using Mat4 = std::array<double, 16>;  // column-major

Mat4 multiply(const Mat4& a, const Mat4& b);
bool invert(const Mat4& m, Mat4* out);
Mat4 translateMatrix(double x, double y, double z);
Mat4 scaleMatrix(double x, double y, double z);
Mat4 rotateZMatrix(double radians);

struct Camera {
  double lat = 51.5074, lon = -0.1278;
  double zoom = 16;
  double bearingDeg = 0;  // direction at the top of the screen, clockwise from north
  double pitchDeg = 55;   // 0 = looking straight down
  int width = 1080, height = 2400;  // pixels
  double centerX = 0.50;  // and of the width
  double centerY = 0.70;  // where `lat, lon` appears, as a fraction of the height
  double fovDeg = 36.87;

  // Filled by update().
  double worldSize = 0;  // pixels
  double cx = 0, cy = 0;  // centre in world pixels
  Mat4 matrix{};          // world pixels -> clip
  Mat4 inverse{};
  double eyeX = 0, eyeY = 0, eyeZ = 0;  // camera position, world pixels
  double cameraDistance = 0;

  void update();

  // Mercator 0..1 <-> degrees.
  static double mercX(double lon);
  static double mercY(double lat);
  static double lonOf(double mx);
  static double latOf(double my);

  // World pixels -> screen pixels. False when behind the camera.
  bool project(double wx, double wy, double* sx, double* sy) const;
  // Screen pixels -> point on the ground (world pixels). False above the horizon.
  bool unproject(double sx, double sy, double* wx, double* wy) const;

  // Matrix for a tile at (z, x, y): tile coordinates 0..1 -> clip.
  Mat4 tileMatrix(int z, int x, int y) const;
  // Pixels on screen per tile unit at the camera's zoom: the scale for line widths.
  double tilePixels(int z) const;
};

// A flat, north-up view showing the box south..north, west..east inside the
// screen less the given margins (pixels), e.g. above a list of routes.
void fitBox(Camera& cam, double south, double west, double north, double east, double topPx, double bottomPx,
            double leftPx, double rightPx);

// Tiles covering the view: nearer tiles at higher zoom, farther ones lower.
// `maxZoomAt(z, x, y)` returns the deepest zoom any map file has there.
struct CoverOptions {
  int maxZoom = 14;
  int maxTiles = 160;
  double farLimit = 12;  // ground distance shown, in multiples of the camera distance
};
template <class MaxZoomFn>
std::vector<TileKey> coverTiles(const Camera& cam, const CoverOptions& opt, MaxZoomFn maxZoomAt);
// The same into lists that are kept from frame to frame, so that a frame asks for no memory.
struct CoverWork {
  std::vector<std::array<double, 2>> edge, area;
  std::vector<TileKey> tiles;  // the answer
};
template <class MaxZoomFn>
void coverTiles(const Camera& cam, const CoverOptions& opt, MaxZoomFn maxZoomAt, CoverWork& work);

// Move a point on the ground with the fingers, including during a pinch.
bool transformView(Camera& cam, double x, double y, double dx, double dy, double scale);

// The visible ground area (convex, world pixels, clockwise).
void groundFootprint(const Camera& cam, double farLimit, CoverWork& work);  // into work.area

}  // namespace dm::map

#include "dm/map/camera_cover.inl"
