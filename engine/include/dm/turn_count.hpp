#pragma once
// "Take the second left", "go past this exit, then take the next one": the openings a driver passes before a turn, on the side it goes to.

#include "dm/guidance.hpp"
#include "dm/routing_core.hpp"
#include "dm/way_tags.hpp"

namespace dm {

// Fills Step::openings for the turns and the exits of the route. Every road that is there counts, not only those a car may take.
void countTurns(const RoutingCore& core, const TagSource& tags, const Route& route, Guidance& g);

// The words for step `s` when they are said at `fromM` along the route: "Turn left onto X" becomes "Take the second left onto X" when
// that is certain, else they stay as they are. `clearM`: an opening nearer than this may be behind the car before the words are out.
std::string withCount(const Step& s, const std::string& words, double fromM, double clearM);

}  // namespace dm
