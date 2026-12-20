#pragma once
// Sunrise and sunset, offline (NOAA's simplified solar position), for the
// Auto theme: Day map from sunrise to sunset, Night Blue otherwise.

#include <cstdint>

namespace dm {

struct SunTimes {
  bool polarDay = false;    // the sun does not set that day
  bool polarNight = false;  // the sun does not rise
  int64_t riseMs = 0, setMs = 0;  // Unix milliseconds (UTC), when neither polar case
};

// For the UTC calendar day containing `unixMs`, at lat/lon (degrees, east positive).
// Uses the standard -0.833 degree altitude (sun's upper edge on the horizon).
SunTimes sunTimes(double lat, double lon, int64_t unixMs);

// True between sunrise and sunset.
bool isDaylight(double lat, double lon, int64_t unixMs);

}  // namespace dm
