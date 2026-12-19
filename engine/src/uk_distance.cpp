#include "dm/uk_distance.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace dm {
namespace {

// Under a quarter mile we use yards. Rounded to 10 yd below 100 yd and to
// 50 yd above, so the number on screen does not flicker while driving.
constexpr double kQuarterMileYards = 440.0;

long roundYards(double yards) {
  const double step = yards < 100.0 ? 10.0 : 50.0;
  return std::max(10L, static_cast<long>(std::lround(yards / step) * step));
}

}  // namespace

DisplayDistance ukDisplayDistance(double metres) {
  metres = std::max(0.0, metres);
  const double yards = metres / kMetresPerYard;
  const double miles = metres / kMetresPerMile;

  if (yards < kQuarterMileYards - 25.0) {
    return {std::to_string(roundYards(yards)), "yds"};
  }
  if (miles < 0.875) {
    const long quarters = std::clamp(std::lround(miles * 4.0), 1L, 3L);
    static constexpr const char* kFractions[] = {"", "¼", "½", "¾"};
    return {kFractions[quarters], "mi"};
  }
  if (miles < 9.95) {
    char buf[16];
    std::snprintf(buf, sizeof buf, "%.1f", std::round(miles * 10.0) / 10.0);
    std::string s = buf;
    if (s.size() > 2 && s.compare(s.size() - 2, 2, ".0") == 0) s.resize(s.size() - 2);
    return {s, "mi"};
  }
  return {std::to_string(std::lround(miles)), "mi"};
}

std::string ukSpokenDistance(double metres) {
  metres = std::max(0.0, metres);
  const double yards = metres / kMetresPerYard;
  const double miles = metres / kMetresPerMile;

  if (yards < kQuarterMileYards - 25.0) {
    return std::to_string(roundYards(yards)) + " yards";
  }
  if (miles < 0.875) {
    switch (std::clamp(std::lround(miles * 4.0), 1L, 3L)) {
      case 1: return "a quarter of a mile";
      case 2: return "half a mile";
      default: return "three quarters of a mile";
    }
  }
  if (miles < 9.75) {
    const long halves = std::lround(miles * 2.0);
    const long whole = halves / 2;
    const bool half = (halves % 2) != 0;
    if (whole == 1 && !half) return "1 mile";
    return std::to_string(whole) + (half ? " and a half miles" : " miles");
  }
  return std::to_string(std::lround(miles)) + " miles";
}

}  // namespace dm
