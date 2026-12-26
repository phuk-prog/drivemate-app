#pragma once
// Bends in the road that a driver may have to slow down for, from the shape of the route alone.
//
// The map says nothing of camber, surface, sight or weather, so this never gives a speed: only "sharp bend", with its side.

#include <vector>

#include "dm/geo.hpp"

namespace dm {

struct Bend {
  enum Kind { Moderate = 1, Sharp = 2, Hairpin = 3 };
  double atM = 0.0, endM = 0.0;  // along the route
  double radiusM = 0.0;          // the tightest part
  double turnDeg = 0.0;          // all of it; right is positive
  Kind kind = Moderate;
  bool right() const { return turnDeg > 0; }
  // Faster than this it is felt: 2.5 m/s2 to the side. Only to decide whether to warn, never shown.
  double easyMps() const;
};

struct Span { double fromM, toM; };

// In order along the route. `skip`: junctions, where the turn is told anyway.
std::vector<Bend> bendsOn(const std::vector<LatLon>& points, const std::vector<double>& pointAtM, const std::vector<Span>& skip);

}  // namespace dm
