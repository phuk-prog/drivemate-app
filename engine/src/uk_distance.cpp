#include "dm/uk_distance.hpp"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>

namespace dm {
namespace {

std::atomic<DistanceUnits> unitsNow{DistanceUnits::Miles};

// Tens of yards: a step a driver can see go by, and never one that flickers between fixes a metre apart.
long roundYards(double yards) {
  if (yards <= 0) return 0;
  return std::max(10L, std::lround(yards / 10.0) * 10);
}

// "6.2", "14": a tenth below ten, whole from there, and never "3.0".
std::string tenths(double v) {
  if (v >= 9.95) return std::to_string(std::lround(v));
  char buf[16];
  std::snprintf(buf, sizeof buf, "%.1f", std::round(v * 10.0) / 10.0);
  std::string s = buf;
  if (s.size() > 2 && s.compare(s.size() - 2, 2, ".0") == 0) s.resize(s.size() - 2);
  return s;
}

}  // namespace

void setDistanceUnits(DistanceUnits u) { unitsNow = u; }
DistanceUnits distanceUnits() { return unitsNow; }
DisplayDistance displayDistance(double m) { return unitsNow == DistanceUnits::Miles ? ukDisplayDistance(m) : metricDisplayDistance(m); }
std::string spokenDistance(double m) { return unitsNow == DistanceUnits::Miles ? ukSpokenDistance(m) : metricSpokenDistance(m); }

DisplayDistance ukDisplayDistance(double metres) {
  metres = std::max(0.0, metres);
  // Yards up to a tenth of a mile, which is 176 of them.
  if (metres < 0.1 * kMetresPerMile) return {std::to_string(std::min(170L, roundYards(metres / kMetresPerYard))), "yds"};
  return {tenths(metres / kMetresPerMile), "mi"};
}

DisplayDistance metricDisplayDistance(double metres) {
  metres = std::max(0.0, metres);
  if (metres < 1000.0) {
    const double step = metres >= 200.0 ? 50.0 : 10.0;
    const long m = metres <= 0 ? 0 : std::max(10L, std::lround(metres / step) * static_cast<long>(step));
    if (m < 1000) return {std::to_string(m), "m"};
  }
  return {tenths(metres / 1000.0), "km"};
}

std::string metricSpokenDistance(double metres) {
  metres = std::max(0.0, metres);
  if (metres < 95.0) return std::to_string(std::max(10L, std::lround(metres / 10.0) * 10)) + " metres";
  if (metres < 975.0) return std::to_string(std::lround(metres / 50.0) * 50) + " metres";
  const double km = metres / 1000.0;
  if (km >= 9.75) return std::to_string(std::lround(km)) + " kilometres";
  const std::string v = tenths(std::round(km * 2.0) / 2.0);
  return v + (v == "1" ? " kilometre" : " kilometres");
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
