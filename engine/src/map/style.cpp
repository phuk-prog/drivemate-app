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
// streets stand out at a glance, and far below the brightness of the cyan route. A roads green as on UK signs.
constexpr RoadLook kRoads[kRoadClasses] = {
    {14.0, 0xFFFFFF, 0xA3ACBA, 0x38476A, 0x060B1A},
    {12.0, 0xFFFFFF, 0x929DAE, 0x41516F, 0x060B1A},
    {10.5, 0xFFFFFF, 0x8E99AB, 0x42516E, 0x060B1A},
    {9.5, 0xFFF7D6, 0xA99A66, 0x4E5A70, 0x060B1A},
    {8.0, 0xB9E2C0, 0x5F9E6C, 0x2F6D4E, 0x060B1A},
    {6.5, 0x9ED6A9, 0x4E8C5C, 0x2F6D4E, 0x060B1A},
    // Motorways: pale gold by day and bronze by night, never blue, so that no route is mistaken for one, and well apart from the amber of slow traffic.
    {5.0, 0xFBDF9D, 0x9A6A1E, 0x755927, 0x060B1A},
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
    case Theme::Day: return hex(0xF1F4F8);
    case Theme::Sun: return hex(0xFFFFFF);
    case Theme::Black: return hex(0x000000);
    default: return hex(0x0B132B);
  }
}

RouteLook routeLook(Theme t) {
  const Rgba none = hex(0, 0);
  if (isDay(t)) {
    const bool sun = t == Theme::Sun;
    return {hex(sun ? 0x1A45C4 : 0x1D4ED8), hex(0xFFFFFF), hex(0xB7C0CC), hex(0x8E99A8), none, none,
            hex(0xF59E0B), hex(0xEF4444), hex(0x163A9E), hex(0xFFFFFF), hex(0xAAA4D2), hex(0x6D64A8),
            hex(0x5B6675), hex(sun ? 0x1A45C4 : 0x1D4ED8), hex(0xFFFFFF), hex(sun ? 0xFFFFFF : 0xE6EDF6)};
  }
  // (White arrows would be lost on cyan: near-black ones there.)
  return {hex(0x22D3EE), hex(0x0B4A5E), hex(0x46557A), hex(0x26324F), hex(0x22D3EE, 0.16f), hex(0xF0FDFF, 0.92f),
          hex(0xF59E0B), hex(0xEF4444), hex(0x22D3EE), hex(0xE2E8F5), hex(0x6B65A3), hex(0x2C2855),
          hex(t == Theme::Black ? 0x232C3D : 0x2A3552), hex(0x22D3EE), hex(0x06182C), hex(t == Theme::Black ? 0x000000 : 0x101C3D)};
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
      case kBuilding: return {hex(0xDDE3EC), 0, z >= 16};
      default: break;
    }
  switch (b) {
    case kGreen: return {day ? hex(0xCDE8C6) : hex(0x11302C), 0, true};
    case kUrban: return {day ? hex(0xE7ECF3) : hex(0x0F1A38), 0, z >= 9};
    case kWater: return {day ? hex(0xA5D3F2) : hex(0x0A2A4E), 0, true};
    case kRiver: return {day ? hex(0xA5D3F2) : hex(0x0D3158), stops(z, {{12, 0.8f}, {15, 2.0f}, {18, 6.0f}}), z >= 12};
    case kStreetArea: return {day ? hex(0xFBFCFE) : hex(0x18254A), 0, z >= 15};
    case kParking: return {t == Theme::Sun ? hex(0xDCE4FA) : day ? hex(0xDFE5F6) : t == Theme::Black ? hex(0x0C1424) : hex(0x1B2A55), 0, z >= 14.5};
    case kParkingEdge: return {t == Theme::Sun ? hex(0x6F86C6) : day ? hex(0xA3B2DD) : t == Theme::Black ? hex(0x33456E) : hex(0x4560A3), stops(z, {{15, 0.8f}, {17, 1.4f}, {19, 2.0f}}), z >= 15};
    case kTunnel: return {t == Theme::Sun ? hex(0xC9C9C9) : day ? hex(0xCFD6E0) : t == Theme::Black ? hex(0x141D29) : hex(0x1A2747), roadWidth(6, z), z >= 12};
    case kBuilding: return {day ? hex(0xD8DEE8) : hex(0x1A2850), 0, z >= 15};
    case kBuildingEdge: return {day ? hex(0xB3BDCB) : hex(0x33466F), stops(z, {{15, 0.6f}, {17, 1.0f}, {18, 1.4f}}), z >= 15.5};
    case kRail: return {day ? hex(0xB2B9C4) : hex(0x2A3860), stops(z, {{11, 0.6f}, {14, 1.5f}, {18, 3.5f}}), z >= 11};
    default: break;
  }
  if (b >= kFirstBridge && b < kBucketCount) return paint(static_cast<Bucket>(kFirstRoad + (b - kFirstBridge)), t, z);
  if (b >= kFirstBridgeCasing && b < kFirstBridge) {
    const int cls = b - kFirstBridgeCasing;
    Paint p = paint(static_cast<Bucket>(kFirstCasing + cls), t, z);
    p.color = t == Theme::Sun ? hex(0x1E1E1E) : day ? hex(0x646E7E) : t == Theme::Black ? hex(0x2B3645) : hex(0x05090F);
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
  // From the file of car parks (map_tiles.cpp), not from the map's own.
  if (layer == "car_parks") {
    if (f.type == G::Polygon) c.bucket = kParking;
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

double roadMetres(int cls) {
  static constexpr double kM[kRoadClasses] = {4.2, 6.2, 6.8, 7.4, 8.0, 8.4, 12.0};
  return kM[std::clamp(cls, 0, kRoadClasses - 1)];
}

NearLook nearLook(Theme t) {
  if (isDay(t)) return {hex(t == Theme::Sun ? 0x8E98A6 : 0xA3ADBB), hex(0xEEF1F5), hex(0xFFFFFF), hex(t == Theme::Sun ? 0x1A45C4 : 0x1D4ED8, 0.42f)};
  return {hex(t == Theme::Black ? 0x202834 : 0x34415E), hex(t == Theme::Black ? 0x3C4757 : 0x5A6A8E), hex(0xC4D0E4), hex(0x22D3EE, 0.34f)};
}

Rgba nearRoad(Theme t, int cls) {
  const Rgba plain = nearLook(t).road;
  if (cls < 3 || cls >= kRoadClasses) return plain;
  // Main roads keep their colour of the map, on the grey of the others: pale yellow, green, and gold for motorways.
  const Rgba own = hex(isDay(t) ? kRoads[cls].day : kRoads[cls].night);
  const float f = cls == 3 ? 0.35f : isDay(t) ? 0.60f : 0.50f;
  return {plain.r + (own.r - plain.r) * f, plain.g + (own.g - plain.g) * f, plain.b + (own.b - plain.b) * f, plain.a};
}

Paint nearPaint(Bucket b, Theme t, Paint p, double near, double pxPerM) {
  if (near <= 0 || b < kFirstCasing || b >= kBucketCount) return p;
  const bool bridge = b >= kFirstBridgeCasing;
  const int k = b - (bridge ? kFirstBridgeCasing : kFirstCasing);
  const bool edge = k < kRoadClasses;
  const NearLook n = nearLook(t);
  const Rgba to = edge ? n.kerb : nearRoad(t, k % kRoadClasses);
  const double metres = roadMetres(k % kRoadClasses) + (edge ? 2 * kKerbM * (bridge ? 2.0 : 1.0) : 0.0);
  const auto mix = [&](float a, float c) { return static_cast<float>(a + (c - a) * near); };
  p.color = {mix(p.color.r, to.r), mix(p.color.g, to.g), mix(p.color.b, to.b), mix(p.color.a, to.a)};
  p.widthPx = mix(p.widthPx, static_cast<float>(metres * pxPerM));
  return p;
}

}  // namespace dm::map
