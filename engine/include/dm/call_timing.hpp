#pragma once
// When a turn is said, worked out from how fast the car goes, the road, what has to be done there and how long the words take.
// What counts is where the LAST word is out: from there the driver has to brake gently to the speed of the turn, or change lanes.

#include <string>
#include <vector>

#include "dm/guidance.hpp"

namespace dm {

constexpr double kLettersPerS = 14.0;  // a phone's normal voice, about 165 words a minute

// Seconds from the start of a line to the end of its last word.
double sayingS(const std::string& words, double lettersPerS = kLettersPerS);

// The speed to be down to at a turn, or -1 where nobody has to slow down for it (keeping to a side, a slip road, joining).
double turnMps(const Step& s);

// How far before the turn the last word of the final call should be out, at `v` metres a second.
double lastWordM(const Step& s, double v, bool fast);

// How far before the turn the final call begins. `lateS`: the car plays sound this much late, and any sound before the words.
// `more`: the driver's own time to react, 1 as usual, above it sooner, below it later (but never too late to brake gently).
double finalCallM(const Step& s, const std::string& words, double v, bool fast, double lateS, double more = 1.0, double lettersPerS = kLettersPerS);

// A way off a fast road: the driver has to be in the lane for it well before the roads part. How much sooner than at atM everything is said:
// from where that lane opens on the map; where the map does not say, the hatching before the parting is reckoned with.
double leadM(const Step& s, double v);

// The pace to reckon with: the car's, but not less than the road will soon allow. A narrow country lane has a 60 sign and is driven at 30.
double paceMps(const RoadPiece& road, int speedLimitMph, double v);

// Roads with signs a mile and half a mile before each way off: there the calls go with the signs.
bool signedAhead(const RoadPiece& road);

// How far off the early call is made on every other road.
double earlyCallM(double paceMps, bool fast, double more = 1.0);

// The lanes are shown from this far off: about 35 seconds.
double laneRangeM(const RoadPiece& road, int speedLimitMph, double v, double more = 1.0);

// How far ahead a lower limit is told: time to hear it, then slowing down gently by about 20 mph.
double lowerLimitReachM(double v, double lateS, double more = 1.0);

// Other roads to the same side that the car passes before a turn.
struct Before {
  int count = 0;        // still ahead of the car
  bool sure = true;     // everybody would count each of them
  double firstM = 0.0;  // to the nearest, from the car
  double lastM = 0.0;   // to the last
  double lastGapM = 0.0;  // from the last but one to the last (large when there is only one)
};
Before roadsBefore(const Step& s, double alongM);

// What to do about them when the final call is due.
enum class PastCall {
  Plain,     // none in the way: the turn as it is
  Wait,      // not now: once the car is past it, there is still time to say it, and nobody can mistake it
  GoPast,    // "Go past the next left, then turn left onto ..."
  NotThis,   // too late for that: "Not this left, the next one"
  Distance,  // one that not everybody would count: no number can be trusted, so how far it is
};
// `toTurnM`: from the car to the turn. `callM`: finalCallM. `told`: the early call has been made.
PastCall pastCall(const Before& b, double toTurnM, double callM, double v, double lateS, bool told);

}  // namespace dm
