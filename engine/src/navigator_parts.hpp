#pragma once
// Shared by the three parts of the navigator: navigator.cpp (the drive), navigator_follow.cpp (is the car on the route) and
// navigator_say.cpp (what is said). Not for anybody else.

#include <algorithm>
#include <cctype>
#include <cmath>
#include <string>
#include <utility>

#include "dm/call_timing.hpp"
#include "dm/navigator.hpp"
#include "dm/spoken_line.hpp"
#include "dm/trip_time.hpp"
#include "dm/turn_count.hpp"
#include "dm/uk_distance.hpp"

namespace dm::nav {

inline constexpr int kFar = 1, kHalf = 2, kPrepare = 4, kAct = 8, kLanes = 16, kNow = 32;

inline std::string lowerFirst(std::string s) {
  if (!s.empty()) s[0] = static_cast<char>(std::tolower(static_cast<unsigned char>(s[0])));
  return s;
}

// "turn right onto Hibel Road, the A537" said after another instruction: the name will do, the number comes in its turn.
inline std::string withoutNumber(const std::string& s) {
  const size_t p = s.rfind(", the ");
  if (p == std::string::npos || p + 7 >= s.size() || (s[p + 6] != 'A' && s[p + 6] != 'B') ||
      !std::isdigit(static_cast<unsigned char>(s[p + 7])) || s.find(' ', p + 6) != std::string::npos || s.find(" onto ") > p) return s;
  return s.substr(0, p);
}

// A turn in two words, for the last few yards.
inline const char* shortTurn(Maneuver m) {
  switch (m) {
    case Maneuver::Left: return "Turn left";
    case Maneuver::Right: return "Turn right";
    case Maneuver::SlightLeft: return "Bear left";
    case Maneuver::SlightRight: return "Bear right";
    case Maneuver::SharpLeft: return "Sharp left";
    case Maneuver::SharpRight: return "Sharp right";
    default: return nullptr;
  }
}

inline bool fastRoad(const RoadPiece& r) { return r.motorway || r.speedLimitMph >= 60; }

inline std::string asSaid(std::string text) {
  for (size_t at; (at = text.find(" & ")) != std::string::npos;) text.replace(at, 3, " and ");
  return text;
}

// "Turn right onto Gloucester Row, the B3129": "Turn right".
inline std::string withoutRoad(const std::string& text) { return text.substr(0, std::min(text.find(" onto "), text.find(" to stay on "))); }

}  // namespace dm::nav
