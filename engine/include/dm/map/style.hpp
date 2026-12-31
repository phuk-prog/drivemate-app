#pragma once
// DriveMate map style: which features are drawn, in what order, colour and
// width, for the Day, Night Blue, Black and bright-sun themes. Works on both schemas in
// Drivemate-map: Shortbread (UK base and region packs) and Protomaps (the
// world overview).
//
// Tile geometry is sorted into "buckets" once, when a tile is loaded. Colours
// and widths are looked up per frame, so changing theme or zoom costs nothing.

#include <cstdint>
#include <string_view>

#include "dm/map/mvt.hpp"

namespace dm::map {

// Black: Night on true black, for screens that switch black off. Sun: Day with the most contrast, for bright sunshine.
enum class Theme { Day, Night, Black, Sun };
constexpr bool isDay(Theme t) { return t == Theme::Day || t == Theme::Sun; }

// Drawing order, bottom to top.
enum Bucket : uint8_t {
  kGreen,        // parks, woods, grass (fill)
  kUrban,        // built-up land use (fill)
  kWater,        // sea, lakes, wide rivers (fill)
  kRiver,        // rivers and canals (line)
  kStreetArea,   // pedestrian squares (fill)
  kParking,      // car parks (fill)
  kParkingEdge,  // and their outline (line)
  kTunnel,       // roads in tunnels (line): faint, and everything above ground is drawn over them
  kBuilding,     // buildings (fill)
  kBuildingEdge, // building outlines (line), so blocks read as separate buildings
  kRail,         // railways (line)
  // Roads: all casings first, then all fills, minor to major.
  kCaseService, kCaseMinor, kCaseTertiary, kCaseSecondary, kCasePrimary, kCaseTrunk, kCaseMotorway,
  kService, kMinor, kTertiary, kSecondary, kPrimary, kTrunk, kMotorway,
  // Roads on bridges, over every road on the ground: again casings first. A bridge's casing is its parapet, dark and wide.
  kBridgeCaseService, kBridgeCaseMinor, kBridgeCaseTertiary, kBridgeCaseSecondary, kBridgeCasePrimary, kBridgeCaseTrunk, kBridgeCaseMotorway,
  kBridgeService, kBridgeMinor, kBridgeTertiary, kBridgeSecondary, kBridgePrimary, kBridgeTrunk, kBridgeMotorway,
  kBucketCount,
  kNone = 255,
};

constexpr bool isLineBucket(int b) { return b == kRiver || b == kTunnel || b == kParkingEdge || b == kBuildingEdge || b >= kRail; }
constexpr int kFirstCasing = kCaseService, kFirstRoad = kService, kRoadClasses = 7,
              kFirstBridgeCasing = kBridgeCaseService, kFirstBridge = kBridgeService;

struct Rgba {
  float r, g, b, a;
};

struct Paint {
  Rgba color;
  float widthPx;  // full line width on screen near the car (lines only)
  bool visible;
};

// The look of a bucket at a (fractional) zoom level.
Paint paint(Bucket b, Theme t, double zoom);
// Background (land) colour.
Rgba background(Theme t);

// The route and what is drawn on it (Redesign Guide 3.3): cobalt by day with a light edge, glowing cyan by night. Amber is slow and
// coral is stopped or closed, nothing else.
struct RouteLook {
  Rgba line, edge, passed, passedEdge;
  Rgba glow;                   // a wide soft light under the line; alpha 0: none
  Rgba chevron;                // arrow heads along it, the way to go; alpha 0: none
  Rgba slow, stopped;          // where the traffic is
  Rgba troubleEdge;            // round those on the route: still the route
  Rgba roadEdge;               // round those on other roads: an eye without red sees dark roads and coral alike, but not the edge
  Rgba other, otherEdge;       // the other routes in the preview
  Rgba laneRoad, lane, laneInk;  // painted lanes: the road, a lane to use, and the arrow on it
  Rgba haze;                   // the sky the far map fades into
};
RouteLook routeLook(Theme t);

// Close up in the immersive view every road is what it is on the ground: grey, with a kerb, and as wide as a road of its class.
struct NearLook {
  Rgba road, kerb, paint;
  Rgba use;  // over the lanes to use
};
NearLook nearLook(Theme t);
Rgba nearRoad(Theme t, int cls);  // close up: the colour of a road of this class (0 service to 6 motorway)
constexpr double kKerbM = 0.45;
double roadMetres(int cls);  // a usual width, edge to edge, service road to motorway
// The look of a road on the way there: `near` 0 (as on the map) to 1. `pxPerM`: units of Paint::widthPx in a metre.
Paint nearPaint(Bucket b, Theme t, Paint far, double near, double pxPerM);

// The bucket a feature goes in, or kNone. `link`: slip roads (drawn narrower).
struct Classified {
  Bucket bucket = kNone;
  bool link = false;
  float width = 1;  // times the bucket's own
};
Classified classify(const Feature& f, std::string_view layer);

// Road width multiplier for slip roads.
constexpr float kLinkWidth = 0.6f;
// A tunnel's width beside a motorway's: one bucket holds them all.
float tunnelWidth(int cls);

}  // namespace dm::map
