#pragma once
// The lanes painted on the road, drawn on the road: the last stretch before a junction as it lies there, lane by lane, with the lines
// between them, the arrows, and the lanes to be in filled in the colour of the route. Only for a one-way road whose every lane the map
// knows (Guidance::decks); the panel at the top says the same everywhere else.

#include <cstdint>
#include <string>
#include <vector>

#include "dm/geo.hpp"
#include "dm/guidance.hpp"

namespace dm::map {

struct DeckVertex {
  float x, y;    // metres east and south of the deck's end
  float nx, ny;  // sideways: metres to move for each metre that a lane is drawn wide
};

struct DeckMesh {
  enum Part { kRoad, kUse, kLines, kArrows, kArrowsUse, kParts };
  std::vector<DeckVertex> verts;
  std::vector<uint32_t> idx[kParts];  // triangles, drawn in this order
  LatLon origin;
};

// `line`: the route from the start of the deck to its end, as driven; its middle is the middle of the road. Empty when there is too little.
// Two-way: the lanes to use lie on the route's line, with the rest of the road beside them, or the car would drive between the lanes and
// the traffic that comes the other way.
DeckMesh buildDeck(const std::vector<LatLon>& line, const LaneHint& lanes, bool twoWay = false);

// The left edge of the first lane, in lanes from the route's line (below zero: to its left).
double deckLeft(const LaneHint& lanes, bool twoWay);

// The decks of a route as text, to hand from the guidance to the map; reading back anything else gives none.
std::string writeDecks(const std::vector<LaneDeck>& decks);
std::vector<LaneDeck> readDecks(const std::string& text);

}  // namespace dm::map
