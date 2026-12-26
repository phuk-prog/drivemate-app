#pragma once
// How far, in words: one formatter for the turn card, "Then", the line at the
// screen's edge, the trip bar, the voice and the car's screen, so that no two of
// them can say different things.
//
// Miles are the default: 2.4 mi, 0.5 mi, 0.1 mi, and yards below a tenth of a
// mile (150 yds), rounded to tens. A driver can choose kilometres in Settings.
// Speeds stay in miles an hour, as on every sign in the UK.

#include <string>

namespace dm {

struct DisplayDistance {
  std::string value;  // "150", "0.4", "6.2"
  std::string unit;   // "yds" or "mi"; "m" or "km"
};

enum class DistanceUnits { Miles, Kilometres };

// For the whole app at once: set when the driver chooses, and read by every formatter below. Safe from any thread.
void setDistanceUnits(DistanceUnits u);
DistanceUnits distanceUnits();

// What the screen shows, in the units chosen.
DisplayDistance displayDistance(double metres);
// What the voice says after "In", in the units chosen.
std::string spokenDistance(double metres);

// The same in miles and yards, whatever is chosen: {"150","yds"}, {"0.4","mi"}, {"6.2","mi"}, {"14","mi"}.
DisplayDistance ukDisplayDistance(double metres);
// "80 yards", "300 yards", "half a mile", "three quarters of a mile", "1 mile", "1 and a half miles", "12 miles".
std::string ukSpokenDistance(double metres);

// The same in kilometres and metres: {"150","m"}, {"1.4","km"}; "150 metres", "1.5 kilometres", "12 kilometres".
DisplayDistance metricDisplayDistance(double metres);
std::string metricSpokenDistance(double metres);

inline constexpr double kMetresPerYard = 0.9144;
inline constexpr double kMetresPerMile = 1609.344;

}  // namespace dm
