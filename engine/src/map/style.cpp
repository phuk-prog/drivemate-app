#include "dm/map/style.hpp"

#include <algorithm>
#include <cmath>
#include <initializer_list>
#include <utility>

namespace dm::map {
namespace {

constexpr Rgba hex(uint32_t c, float a = 1.0f) {
  return {((c >> 16) & 0xFF) / 255.0f, ((c >> 8) & 0xFF) / 255.0f, (c & 0xFF) / 255.0f, a};
}

// Width in pixels by zoom: straight lines between stops, flat beyond them.
float stops(double z, std::initializer_list<std::pair<double, float>> s) {
  auto it = s.begin();
  if (z <= it->first) return it->second;
  for (auto prev = it++; it != s.end(); prev = it++) {
    if (z <= it->first) {
      const double f = (z - prev->first) / (it->first - prev->first);
      // Interpolate the logarithm: widths roughly double per zoom level.
      return static_cast<float>(std::exp(std::log(prev->second) * (1 - f) + std::log(it->second) * f));
    }
  }
  return (s.end() - 1)->second;
}

struct RoadLook {
  double minZoom;
  uint32_t day, dayCase, night, nightCase;
};

// service, minor, tertiary, secondary, primary, trunk, motorway
// Night Blue: roads clearly lighter than the land, with near-black edges, so
// streets stand out at a glance; A roads green and motorways blue as on UK signs.
constexpr RoadLook kRoads[kRoadClasses] = {
    {14.0, 0xFFFFFF, 0xAFA698, 0x485F80, 0x08111F},
    {12.0, 0xFFFFFF, 0xA09280, 0x566E94, 0x08111F},
    {10.5, 0xFFFFFF, 0xA99E89, 0x52698F, 0x08111F},
    {9.5, 0xFFF0B8, 0xC9A94E, 0x5E7499, 0x08111F},
    {8.0, 0xB9E2C0, 0x5F9E6C, 0x4E9A6B, 0x08111F},
    {6.5, 0x9ED6A9, 0x4E8C5C, 0x4E9A6B, 0x08111F},
    // Motorways: amber, so the blue route line is never mistaken for one.
    {5.0, 0xF2B45C, 0xA8661A, 0xE0A84A, 0x08111F},
};

float roadWidth(int cls, double z) {
  // Plan section 13: primary, trunk and motorway 30% wider at zoom 14 and 16, so they stand out zoomed out.
  constexpr double kBig = 1.3;
  switch (cls) {
    case 0: return stops(z, {{14, 1.0f}, {16, 3.5f}, {18, 9.0f}});
    case 1: return stops(z, {{12, 0.6f}, {14, 2.5f}, {16, 7.0f}, {18, 17.0f}});
    case 2: return stops(z, {{10, 0.6f}, {12, 1.6f}, {14, 4.5f}, {16, 10.0f}, {18, 23.0f}});
    case 3: return stops(z, {{9, 0.6f}, {12, 2.0f}, {14, 5.0f}, {16, 11.0f}, {18, 25.0f}});
    case 4: return stops(z, {{7, 0.6f}, {10, 1.4f}, {12, 2.6f}, {14, float(6.0 * kBig)}, {16, float(12.5 * kBig)}, {18, 27.0f}});
    case 5: return stops(z, {{6, 0.6f}, {10, 1.6f}, {12, 2.8f}, {14, float(6.5 * kBig)}, {16, float(13.0 * kBig)}, {18, 28.0f}});
    default: return stops(z, {{5, 0.7f}, {8, 1.2f}, {10, 1.9f}, {12, 3.2f}, {14, float(7.0 * kBig)}, {16, float(14.0 * kBig)}, {18, 30.0f}});
  }
}

int shortbreadRoadClass(std::string_view k) {
  if (k == "motorway") return 6;
  if (k == "trunk") return 5;
  if (k == "primary") return 4;
  if (k == "secondary") return 3;
  if (k == "tertiary") return 2;
  if (k == "unclassified" || k == "residential" || k == "living_street") return 1;
  if (k == "service" || k == "busway" || k == "bus_guideway") return 0;
  return -1;  // tracks, paths, footways: not on a driving map
}

bool isRail(std::string_view k) {
  return k == "rail" || k == "light_rail" || k == "narrow_gauge" || k == "subway" || k == "tram" ||
         k == "monorail" || k == "funicular";
}

bool isGreen(std::string_view k) {
  return k == "forest" || k == "wood" || k == "park" || k == "grass" || k == "meadow" || k == "village_green" ||
         k == "recreation_ground" || k == "golf_course" || k == "garden" || k == "playground" || k == "pitch" ||
         k == "nature_reserve" || k == "heath" || k == "scrub" || k == "grassland" || k == "allotments" ||
         k == "cemetery" || k == "grave_yard" || k == "national_park" || k == "wetland" || k == "orchard" ||
         k == "vineyard";
}

bool isUrban(std::string_view k) {
  return k == "residential" || k == "commercial" || k == "industrial" || k == "retail" || k == "railway" ||
         k == "military" || k == "brownfield" || k == "construction" || k == "garages" || k == "hospital" ||
         k == "school" || k == "university" || k == "college" || k == "urban_area";
}

Bucket roadBucket(int cls) { return static_cast<Bucket>(kService + cls); }

}  // namespace

float tunnelWidth(int cls) { return roadWidth(cls, 16) / roadWidth(6, 16); }

Rgba background(Theme t) {
  switch (t) {
    case Theme::Day: return hex(0xF1EEE8);
    case Theme::Sun: return hex(0xFFFFFF);
    case Theme::Black: return hex(0x000000);
    default: return hex(0x0E1A2B);
  }
}

Paint paint(Bucket b, Theme t, double z) {
  const bool day = isDay(t);
  // Black: nothing but roads and water on the black. Sun: no soft shades that sunshine washes out, and dark road edges.
  if (t == Theme::Black) switch (b) {
      case kGreen: return {hex(0x06140C), 0, true};
      case kUrban: return {hex(0x000000), 0, false};
      case kWater: return {hex(0x04182C), 0, true};
      case kStreetArea: return {hex(0x101820), 0, z >= 15};
      case kBuilding: return {hex(0x0D1420), 0, z >= 15.5};
      default: break;
    }
  if (t == Theme::Sun) switch (b) {
      case kGreen: return {hex(0xD5F0C2), 0, true};
      case kUrban: return {hex(0xFFFFFF), 0, false};
      case kWater: return {hex(0x7CC0F2), 0, true};
      case kBuilding: return {hex(0xE6E0D4), 0, z >= 16};
      default: break;
    }
  switch (b) {
    case kGreen: return {day ? hex(0xCFE5C0) : hex(0x163828), 0, true};
    case kUrban: return {day ? hex(0xEBE6DE) : hex(0x112036), 0, z >= 9};
    case kWater: return {day ? hex(0xA7D0EE) : hex(0x08233F), 0, true};
    case kRiver: return {day ? hex(0xA7D0EE) : hex(0x0B2A4A), stops(z, {{12, 0.8f}, {15, 2.0f}, {18, 6.0f}}), z >= 12};
    case kStreetArea: return {day ? hex(0xFBFAF7) : hex(0x1A2A40), 0, z >= 15};
    case kTunnel: return {t == Theme::Sun ? hex(0xC9C9C9) : day ? hex(0xD9D3C8) : t == Theme::Black ? hex(0x141D29) : hex(0x1D2C43), roadWidth(6, z), z >= 12};
    case kBuilding: return {day ? hex(0xDDD6CA) : hex(0x1C2D47), 0, z >= 15};
    case kBuildingEdge: return {day ? hex(0xBFB5A5) : hex(0x33496D), stops(z, {{15, 0.6f}, {17, 1.0f}, {18, 1.4f}}), z >= 15.5};
    case kRail: return {day ? hex(0xB9B5AE) : hex(0x2A3A52), stops(z, {{11, 0.6f}, {14, 1.5f}, {18, 3.5f}}), z >= 11};
    default: break;
  }
  if (b >= kFirstBridge && b < kBucketCount) return paint(static_cast<Bucket>(kFirstRoad + (b - kFirstBridge)), t, z);
  if (b >= kFirstBridgeCasing && b < kFirstBridge) {
    const int cls = b - kFirstBridgeCasing;
    Paint p = paint(static_cast<Bucket>(kFirstCasing + cls), t, z);
    p.color = t == Theme::Sun ? hex(0x1E1E1E) : day ? hex(0x6E6A62) : t == Theme::Black ? hex(0x2B3645) : hex(0x05090F);
    p.widthPx += z >= 15 ? 2.4f : 1.0f;
    p.visible = z >= kRoads[cls].minZoom && z >= 13;
    return p;
  }
  if (b >= kFirstRoad && b < kFirstBridgeCasing) {
    const int cls = b - kFirstRoad;
    return {day ? hex(kRoads[cls].day) : hex(kRoads[cls].night), roadWidth(cls, z), z >= kRoads[cls].minZoom};
  }
  if (b >= kFirstCasing && b < kFirstRoad) {
    const int cls = b - kFirstCasing;
    const float w = roadWidth(cls, z);
    // A casing only once the road is wide enough to show one.
    const float edge = z >= 15 ? 2.6f : z >= 13 ? 2.0f : 1.2f;
    return {t == Theme::Sun ? hex(0x3A3A3A) : day ? hex(kRoads[cls].dayCase) : t == Theme::Black ? hex(0x000000) : hex(kRoads[cls].nightCase), w + edge,
            z >= kRoads[cls].minZoom && z >= 11.5};
  }
  return {hex(0), 0, false};
}

Classified classify(const Feature& f, std::string_view layer) {
  Classified c;
  using G = Feature::Geom;
  const std::string_view kind = f.str("kind");
  // --- Shortbread (UK packs)
  if (layer == "streets") {
    if (f.type != G::Line) return c;
    if (f.flag("rail") || isRail(kind)) {
      if (!f.flag("tunnel")) c.bucket = kRail;
      return c;
    }
    const int cls = shortbreadRoadClass(kind);
    if (cls < 0) return c;
    c.link = f.flag("link");
    c.width = c.link ? kLinkWidth : 1.0f;
    if (f.flag("tunnel")) {
      c.bucket = kTunnel;
      c.width *= tunnelWidth(cls);
    } else {
      c.bucket = f.flag("bridge") ? static_cast<Bucket>(kFirstBridge + cls) : roadBucket(cls);
    }
    return c;
  }
  if (layer == "ocean" || layer == "water_polygons") {
    if (f.type == G::Polygon) c.bucket = kWater;
    return c;
  }
  if (layer == "water_lines") {
    if (f.type == G::Line && (kind == "river" || kind == "canal")) c.bucket = kRiver;
    return c;
  }
  if (layer == "land" || layer == "sites") {
    if (f.type != G::Polygon) return c;
    if (isGreen(kind)) c.bucket = kGreen;
    else if (isUrban(kind)) c.bucket = kUrban;
    return c;
  }
  if (layer == "street_polygons") {
    if (f.type == G::Polygon && kind == "pedestrian") c.bucket = kStreetArea;
    return c;
  }
  if (layer == "buildings") {
    if (f.type == G::Polygon) c.bucket = kBuilding;
    return c;
  }
  // --- Protomaps (world overview)
  if (layer == "water") {
    if (f.type == G::Polygon) c.bucket = kWater;
    return c;
  }
  if (layer == "landcover" || layer == "landuse") {
    if (f.type != G::Polygon) return c;
    if (isGreen(kind) || kind == "grassland" || kind == "barren") c.bucket = kGreen;
    else if (isUrban(kind)) c.bucket = kUrban;
    return c;
  }
  if (layer == "roads") {
    if (f.type != G::Line) return c;
    if (kind == "highway") c.bucket = roadBucket(6);
    else if (kind == "major_road") c.bucket = roadBucket(4);
    return c;
  }
  return c;
}

}  // namespace dm::map
