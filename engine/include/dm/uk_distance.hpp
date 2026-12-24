#pragma once
// UK distance wording for the turn card and the voice, as on UK road signs:
// yards below one mile, then miles.

#include <string>

namespace dm {

struct DisplayDistance {
  std::string value;  // "300", "880", "6.2"
  std::string unit;   // "yds" or "mi"
};

// What the screen shows, e.g. {"300","yds"}, {"880","yds"}, {"6.2","mi"}, {"14","mi"}.
DisplayDistance ukDisplayDistance(double metres);

// What the voice says after "In", e.g. "80 yards", "300 yards", "half a mile",
// "three quarters of a mile", "1 mile", "1 and a half miles", "12 miles".
std::string ukSpokenDistance(double metres);

inline constexpr double kMetresPerYard = 0.9144;
inline constexpr double kMetresPerMile = 1609.344;

}  // namespace dm
