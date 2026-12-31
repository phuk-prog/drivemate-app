#include "dm/map/tile_geometry.hpp"

#include <cmath>
#include <string_view>

namespace dm::map {
namespace {

struct Pending {
  std::vector<Vec2> fill;
  std::vector<uint32_t> fillIdx;
  std::vector<LineVertex> line;
  std::vector<uint32_t> lineIdx;
};

std::vector<Vec2> toVec(const Ring& r, float scale, bool closed) {
  std::vector<Vec2> v;
  v.reserve(r.size());
  for (const Point& p : r) v.push_back({p.x * scale, p.y * scale});
  if (closed && v.size() > 1 && v.front().x == v.back().x && v.front().y == v.back().y) v.pop_back();
  return v;
}

bool inside(float x, float y) { return x >= 0 && x < 1 && y >= 0 && y < 1; }

// A place on a line, `at` along it from its start.
Vec2 placeAt(const std::vector<Vec2>& v, float at) {
  for (size_t i = 1; i < v.size(); ++i) {
    const float dx = v[i].x - v[i - 1].x, dy = v[i].y - v[i - 1].y, l = std::hypot(dx, dy);
    if (at <= l && l > 0) return {v[i - 1].x + dx * std::max(at, 0.0f) / l, v[i - 1].y + dy * std::max(at, 0.0f) / l};
    at -= l;
  }
  return v.back();
}

// The point halfway along a line, its direction there and how it bends, over about the length of a name.
bool midpoint(const std::vector<Vec2>& v, float* x, float* y, float* angle, float* curve, float* length) {
  constexpr float kReach = 0.018f;
  float total = 0;
  for (size_t i = 1; i < v.size(); ++i) total += std::hypot(v[i].x - v[i - 1].x, v[i].y - v[i - 1].y);
  *length = total;
  if (total <= 0) return false;
  const float half = total / 2, reach = std::min(half, kReach);
  const Vec2 m = placeAt(v, half), a = placeAt(v, half - reach), b = placeAt(v, half + reach);
  *x = m.x;
  *y = m.y;
  *angle = std::atan2(b.y - a.y, b.x - a.x);
  // How far the two ends lie to one side of the middle.
  const float nx = -std::sin(*angle), ny = std::cos(*angle);
  const float off = (((a.x + b.x) / 2 - m.x) * nx + ((a.y + b.y) / 2 - m.y) * ny);
  *curve = std::hypot(b.x - a.x, b.y - a.y) > reach ? 2 * off / (reach * reach) : 0.0f;
  return true;
}

std::string_view nameOf(const Feature& f) {
  std::string_view n = f.str("name_en");
  if (n.empty()) n = f.str("name:en");
  if (n.empty()) n = f.str("name");
  return n;
}

float roadRank(std::string_view kind) {
  if (kind == "motorway") return 7;
  if (kind == "trunk") return 6;
  if (kind == "primary") return 5;
  if (kind == "secondary") return 4;
  if (kind == "tertiary") return 3;
  if (kind == "unclassified" || kind == "residential" || kind == "living_street") return 2;
  return -1;
}

// Which label tier a road belongs to (see TileLabel::tier); 0 for no name.
uint8_t roadTier(std::string_view kind) {
  if (kind == "motorway" || kind == "trunk") return 1;
  if (kind == "primary") return 2;
  if (kind == "secondary" || kind == "tertiary") return 3;
  if (kind == "unclassified" || kind == "residential" || kind == "living_street") return 4;
  return 0;
}

void addLabels(const Layer& layer, std::string_view name, float scale, int tileZoom, std::vector<TileLabel>& out) {
  const bool streets = name == "street_labels";
  const bool shortbreadPlaces = name == "place_labels";
  const bool protomapsPlaces = name == "places";
  if (name == "street_labels_points") {
    // The numbers of motorway junctions, as on the signs.
    for (const Feature& f : layer.features) {
      if (f.type != Feature::Geom::Point || !f.is("kind", "motorway_junction") || f.lines.empty() || f.lines[0].empty()) continue;
      const std::string_view ref = f.str("ref");
      const float x = static_cast<float>(f.lines[0][0].x) * scale, y = static_cast<float>(f.lines[0][0].y) * scale;
      if (ref.empty() || ref.size() > 5 || !inside(x, y)) continue;
      TileLabel l{TileLabel::Kind::Junction, (ref[0] >= '0' && ref[0] <= '9' ? "J" : "") + std::string(ref), x, y, 0, 24, 11};
      l.tier = 1;
      out.push_back(std::move(l));
    }
    return;
  }
  if (!streets && !shortbreadPlaces && !protomapsPlaces) return;
  for (const Feature& f : layer.features) {
    if (streets) {
      if (f.type != Feature::Geom::Line) continue;
      const std::string_view kind = f.str("kind");
      const float rank = roadRank(kind);
      if (rank < 0) continue;
      for (const Ring& r : f.lines) {
        const std::vector<Vec2> v = toVec(r, scale, false);
        float x, y, a, curve, len;
        if (!midpoint(v, &x, &y, &a, &curve, &len) || !inside(x, y)) continue;
        const std::string_view ref = f.str("ref");
        if (!ref.empty() && rank >= 5) {
          TileLabel l{TileLabel::Kind::RoadRef, std::string(ref), x, y, a, 20 + rank, 9};
          l.tier = roadTier(kind);
          if (rank < 6) l.curve = 1.0f;  // not a primary route: a white number
          out.push_back(std::move(l));
        }
        const std::string_view n = nameOf(f);
        if (!n.empty() && len > 0.022f) {
          TileLabel l{TileLabel::Kind::Road, std::string(n), x, y, a, 10 + rank + len, rank >= 4 ? 13.0f : 15.0f};
          l.curve = curve;
          l.tier = roadTier(kind);
          out.push_back(std::move(l));
        }
      }
      continue;
    }
    if (f.type != Feature::Geom::Point || f.lines.empty() || f.lines[0].empty()) continue;
    const std::string_view n = nameOf(f);
    if (n.empty()) continue;
    const float x = f.lines[0][0].x * scale, y = f.lines[0][0].y * scale;
    if (!inside(x, y)) continue;
    const std::string_view kind = shortbreadPlaces ? f.str("kind") : f.str("kind_detail");
    const double pop = f.get("population").num;
    float minZoom = 14, rank = 0;
    if (kind == "capital" || kind == "state_capital" || kind == "city") {
      minZoom = 5;
      rank = 40;
    } else if (kind == "town") {
      minZoom = 9;
      rank = 30;
    } else if (kind == "village" || kind == "suburb") {
      minZoom = 12;
      rank = 20;
    } else if (kind == "hamlet" || kind == "quarter" || kind == "neighbourhood" || kind == "locality") {
      minZoom = 14;
      rank = 10;
    } else if (protomapsPlaces && f.str("kind") == "locality") {
      minZoom = 6;
      rank = 25;
    } else {
      continue;
    }
    if (protomapsPlaces && tileZoom > 6) continue;
    rank += static_cast<float>(std::log10(pop + 1));
    out.push_back(TileLabel{TileLabel::Kind::Place, std::string(n), x, y, 0, rank, minZoom});
  }
}

}  // namespace

TileGeometry buildTile(const Tile& tile, int tileZoom) {
  Pending buckets[kBucketCount];
  TileGeometry g;
  for (const Layer& layer : tile.layers) {
    const float scale = 1.0f / static_cast<float>(layer.extent ? layer.extent : 4096);
    addLabels(layer, layer.name, scale, tileZoom, g.labels);
    for (const Feature& f : layer.features) {
      const Classified c = classify(f, layer.name);
      if (c.bucket == kNone) continue;
      if (isLineBucket(c.bucket)) {
        for (const Ring& r : f.lines) {
          const std::vector<Vec2> v = toVec(r, scale, false);
          const auto put = [&](Pending& p, bool caps) {
            const size_t before = p.line.size();
            extrudeLine(v, p.line, p.lineIdx, caps);
            if (c.width == 1.0f) return;
            for (size_t i = before; i < p.line.size(); ++i) {
              p.line[i].nx *= c.width;
              p.line[i].ny *= c.width;
            }
          };
          put(buckets[c.bucket], true);
          // The edge of a bridge runs along it, not across the road at its ends.
          if (c.bucket >= kFirstBridge && c.bucket < kFirstBridge + kRoadClasses) put(buckets[kFirstBridgeCasing + c.bucket - kFirstBridge], false);
        }
      } else {
        for (const auto& polygon : f.polygons) {
          std::vector<std::vector<Vec2>> rings;
          rings.reserve(polygon.size());
          for (const Ring& r : polygon) rings.push_back(toVec(r, scale, true));
          Pending& p = buckets[c.bucket];
          const uint32_t base = static_cast<uint32_t>(p.fill.size());
          for (const auto& r : rings) p.fill.insert(p.fill.end(), r.begin(), r.end());
          triangulate(rings, base, p.fillIdx);
          // The outlines of buildings and car parks: the rings again, as closed lines (street-level tiles only).
          if ((c.bucket == kBuilding || c.bucket == kParking) && tileZoom >= 14) {
            Pending& e = buckets[c.bucket == kParking ? kParkingEdge : kBuildingEdge];
            for (auto r : rings) {
              if (r.size() < 3) continue;
              r.push_back(r.front());
              extrudeLine(r, e.line, e.lineIdx);
            }
          }
        }
      }
    }
  }
  // Fills by bucket, then lines by bucket. A road's casing is drawn from the
  // road's own triangles, just wider, so casing buckets point at them. A bridge's has its own.
  for (int b = 0; b < kBucketCount; ++b) {
    Pending& p = buckets[b];
    if (!isLineBucket(b)) {
      const uint32_t base = static_cast<uint32_t>(g.fill.size());
      g.ranges[b].first = static_cast<uint32_t>(g.fillIdx.size());
      g.ranges[b].count = static_cast<uint32_t>(p.fillIdx.size());
      g.fill.insert(g.fill.end(), p.fill.begin(), p.fill.end());
      for (uint32_t i : p.fillIdx) g.fillIdx.push_back(base + i);
    } else if (b < kFirstCasing || b >= kFirstRoad) {
      const uint32_t base = static_cast<uint32_t>(g.line.size());
      g.ranges[b].first = static_cast<uint32_t>(g.lineIdx.size());
      g.ranges[b].count = static_cast<uint32_t>(p.lineIdx.size());
      g.line.insert(g.line.end(), p.line.begin(), p.line.end());
      for (uint32_t i : p.lineIdx) g.lineIdx.push_back(base + i);
    }
  }
  for (int cls = 0; cls < kRoadClasses; ++cls) {
    g.ranges[kFirstCasing + cls] = g.ranges[kFirstRoad + cls];
  }
  return g;
}

TileGeometry buildingAt(const Tile& tile, float x, float y) {
  TileGeometry g;
  for (const Layer& layer : tile.layers) {
    if (layer.name != "buildings") continue;
    const float scale = 1.0f / static_cast<float>(layer.extent ? layer.extent : 4096);
    for (const Feature& f : layer.features)
      for (const auto& polygon : f.polygons) {
        // Inside its outer ring and outside its holes: crossed an odd number of times in all.
        bool in = false;
        std::vector<std::vector<Vec2>> rings;
        for (const Ring& r : polygon) {
          rings.push_back(toVec(r, scale, true));
          const auto& v = rings.back();
          for (size_t i = 0, j = v.size() - 1; i < v.size(); j = i++)
            if ((v[i].y > y) != (v[j].y > y) && x < (v[j].x - v[i].x) * (y - v[i].y) / (v[j].y - v[i].y) + v[i].x) in = !in;
        }
        if (!in) continue;
        for (const auto& r : rings) g.fill.insert(g.fill.end(), r.begin(), r.end());
        triangulate(rings, 0, g.fillIdx);
        for (auto r : rings) {
          if (r.size() < 3) continue;
          r.push_back(r.front());
          extrudeLine(r, g.line, g.lineIdx);
        }
        g.ranges[kBuilding].count = static_cast<uint32_t>(g.fillIdx.size());
        g.ranges[kBuildingEdge].count = static_cast<uint32_t>(g.lineIdx.size());
        return g;
      }
  }
  return g;
}

}  // namespace dm::map
