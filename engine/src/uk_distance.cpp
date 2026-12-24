#include "dm/uk_distance.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace dm {
namespace {

// Preserve the existing short-range cadence. Beyond 400 yards use tens
// so familiar distances such as 440, 880 and 1320 are represented exactly.
long roundYards(double yards) {
  if (yards == 0) return 0;
  const double step = yards >= 100.0 && yards < 400.0 ? 50.0 : 10.0;
  return std::clamp(static_cast<long>(std::lround(yards / step) * step), 10L, 1750L);
}

}  // namespace

DisplayDistance ukDisplayDistance(double metres) {
  metres = std::max(0.0, metres);
  const double yards = metres / kMetresPerYard;
  const double miles = metres / kMetresPerMile;

  if (metres < kMetresPerMile) return {std::to_string(roundYards(yards)), "yds"};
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

  // As on signs and as people say it: nobody paces out 980 yards.
  if (yards < 95.0) return std::to_string(roundYards(yards)) + " yards";
  if (yards < 700.0) return std::to_string(std::lround(yards / 50.0) * 50) + " yards";
  if (yards < 1100.0) return "half a mile";
  if (yards < 1540.0) return "three quarters of a mile";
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
