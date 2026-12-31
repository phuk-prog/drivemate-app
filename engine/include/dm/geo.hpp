#pragma once
// Geographic maths used by the GPS filter, routing and guidance.
// WGS84 coordinates in degrees; distances in metres; bearings in degrees
// clockwise from true north, in [0, 360).

#include "dm/units.hpp"

namespace dm {

struct LatLon {
  double lat = 0.0;
  double lon = 0.0;
};

// Mean Earth radius (IUGG), metres.
inline constexpr double kEarthRadiusM = 6371008.8;

// Great-circle distance between two points (haversine).
double distanceM(LatLon a, LatLon b);

// Initial bearing from a to b.
double bearingDeg(LatLon a, LatLon b);

// Point reached from `from` after `distanceM` metres on `bearingDeg`.
LatLon destination(LatLon from, double bearingDeg, double distanceM);

// Smallest absolute difference between two bearings, in [0, 180].
double bearingDiffDeg(double a, double b);

// Closest point on segment a-b to p. Uses a local flat projection, accurate
// to well under a metre for road segments (shorter than a few kilometres).
struct SegmentProjection {
  LatLon point;          // closest point on the segment
  double distanceM;      // from p to that point
  double fraction;       // 0 at a, 1 at b
};
SegmentProjection projectOntoSegment(LatLon p, LatLon a, LatLon b);

}  // namespace dm
