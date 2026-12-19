#pragma once
// UK distance wording for the turn card and the voice, as on UK road signs:
// yards under a quarter of a mile, then fractions and miles.

#include <string>

namespace dm {

struct DisplayDistance {
  std::string value;  // "300", "½", "6.2"
  std::string unit;   // "yds" or "mi"
};

// What the screen shows, e.g. {"300","yds"}, {"½","mi"}, {"6.2","mi"}, {"14","mi"}.
DisplayDistance ukDisplayDistance(double metres);

// What the voice says after "In", e.g. "300 yards", "a quarter of a mile",
// "half a mile", "1 mile", "1 and a half miles", "12 miles".
std::string ukSpokenDistance(double metres);

inline constexpr double kMetresPerYard = 0.9144;
inline constexpr double kMetresPerMile = 1609.344;

}  // namespace dm
