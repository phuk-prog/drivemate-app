#pragma once
// The numbers that everything is measured with, once each. The app has the same in com.drivemate.app.data.Units.

namespace dm {

inline constexpr double kPi = 3.14159265358979323846;
inline constexpr double kRad = kPi / 180.0;  // degrees to radians

inline constexpr double kMetresPerYard = 0.9144;
inline constexpr double kMetresPerMile = 1609.344;
inline constexpr double kMpsPerMph = 0.44704;
inline constexpr double kMphPerMps = 2.236936;

inline constexpr double kMetresPerDegree = 111'195.0;  // of latitude; of longitude it is this times the cosine of the latitude
inline constexpr double kEquatorM = 40'075'016.7;      // round the world, as the map's tiles have it

}  // namespace dm
