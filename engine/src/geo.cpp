#include "dm/geo.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace dm {
namespace {

constexpr double kDegToRad = std::numbers::pi / 180.0;
constexpr double kRadToDeg = 180.0 / std::numbers::pi;

double normaliseDeg(double d) {
  d = std::fmod(d, 360.0);
  return d < 0.0 ? d + 360.0 : d;
}

}  // namespace

double distanceM(LatLon a, LatLon b) {
  const double p1 = a.lat * kDegToRad;
  const double p2 = b.lat * kDegToRad;
  const double dp = (b.lat - a.lat) * kDegToRad;
  const double dl = (b.lon - a.lon) * kDegToRad;
  const double h = std::sin(dp / 2) * std::sin(dp / 2) +
                   std::cos(p1) * std::cos(p2) * std::sin(dl / 2) * std::sin(dl / 2);
  return 2.0 * kEarthRadiusM * std::asin(std::min(1.0, std::sqrt(h)));
}

double bearingDeg(LatLon a, LatLon b) {
  const double p1 = a.lat * kDegToRad;
  const double p2 = b.lat * kDegToRad;
  const double dl = (b.lon - a.lon) * kDegToRad;
  const double y = std::sin(dl) * std::cos(p2);
  const double x = std::cos(p1) * std::sin(p2) - std::sin(p1) * std::cos(p2) * std::cos(dl);
  return normaliseDeg(std::atan2(y, x) * kRadToDeg);
}

LatLon destination(LatLon from, double bearing, double distance) {
  const double d = distance / kEarthRadiusM;
  const double t = bearing * kDegToRad;
  const double p1 = from.lat * kDegToRad;
  const double l1 = from.lon * kDegToRad;
  const double p2 = std::asin(std::sin(p1) * std::cos(d) + std::cos(p1) * std::sin(d) * std::cos(t));
  const double l2 = l1 + std::atan2(std::sin(t) * std::sin(d) * std::cos(p1),
                                    std::cos(d) - std::sin(p1) * std::sin(p2));
  double lon = l2 * kRadToDeg;
  lon = std::fmod(lon + 540.0, 360.0) - 180.0;
  return {p2 * kRadToDeg, lon};
}

double bearingDiffDeg(double a, double b) {
  const double d = std::fabs(normaliseDeg(a) - normaliseDeg(b));
  return d > 180.0 ? 360.0 - d : d;
}

SegmentProjection projectOntoSegment(LatLon p, LatLon a, LatLon b) {
  // Local equirectangular frame centred on a, in metres.
  const double cosLat = std::cos(a.lat * kDegToRad);
  const double mPerDegLat = kEarthRadiusM * kDegToRad;
  const double mPerDegLon = mPerDegLat * cosLat;
  const double bx = (b.lon - a.lon) * mPerDegLon;
  const double by = (b.lat - a.lat) * mPerDegLat;
  const double px = (p.lon - a.lon) * mPerDegLon;
  const double py = (p.lat - a.lat) * mPerDegLat;
  const double len2 = bx * bx + by * by;
  double t = len2 > 0.0 ? (px * bx + py * by) / len2 : 0.0;
  t = std::clamp(t, 0.0, 1.0);
  const LatLon q{a.lat + (b.lat - a.lat) * t, a.lon + (b.lon - a.lon) * t};
  return {q, distanceM(p, q), t};
}

}  // namespace dm
