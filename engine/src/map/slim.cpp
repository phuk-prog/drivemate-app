#include "dm/map/slim.hpp"

#include <array>
#include <cstdint>
#include <cstring>
#include <map>
#include <utility>
#include <vector>

#include "dm/map/mvt.hpp"
#include "dm/map/style.hpp"

namespace dm::map {
namespace {

void num(std::string& out, uint64_t v) {
  for (; v >= 0x80; v >>= 7) out += static_cast<char>(v | 0x80);
  out += static_cast<char>(v);
}
void field(std::string& out, int id, const std::string& bytes) {
  num(out, static_cast<uint64_t>(id) << 3 | 2);
  num(out, bytes.size());
  out += bytes;
}

std::string valueBytes(const Value& v) {
  std::string out;
  if (v.type == Value::Type::String) field(out, 1, std::string(v.str));
  else if (v.type == Value::Type::Bool) out = std::string("\x38") + (v.b ? '\1' : '\0');
  else if (v.num >= 0 && v.num == static_cast<double>(static_cast<uint64_t>(v.num))) {
    out = "\x28";
    num(out, static_cast<uint64_t>(v.num));
  } else {
    out = "\x19";
    char raw[8];
    std::memcpy(raw, &v.num, 8);
    out.append(raw, 8);
  }
  return out;
}

int64_t area2(const Ring& r) {
  int64_t a = 0;
  for (size_t i = 0, j = r.size() - 1; i < r.size(); j = i++) a += static_cast<int64_t>(r[j].x) * r[i].y - static_cast<int64_t>(r[i].x) * r[j].y;
  return a;
}

struct Shape {
  std::vector<uint32_t> tags;
  Feature::Geom type;
  std::vector<uint32_t> geometry;
  Point at;

  void move(const Point& p) {
    const auto zig = [](int32_t v) { return (static_cast<uint32_t>(v) << 1) ^ static_cast<uint32_t>(v >> 31); };
    geometry.push_back(zig(p.x - at.x));
    geometry.push_back(zig(p.y - at.y));
    at = p;
  }
  void add(const Ring& r, bool closed) {
    geometry.push_back(1 << 3 | 1);
    move(r[0]);
    if (r.size() > 1) geometry.push_back(static_cast<uint32_t>(r.size() - 1) << 3 | 2);
    for (size_t i = 1; i < r.size(); ++i) move(r[i]);
    if (closed) geometry.push_back(1 << 3 | 7);
  }
};

// The properties the app reads (style.cpp, tile_geometry.cpp, junctions.cpp); false: it does nothing with this feature.
bool wanted(const Feature& f, std::string_view layer, std::vector<std::string_view>& keep) {
  keep = {"kind"};
  const auto names = [&] {
    keep.push_back("name");
    if (!f.str("name_en").empty() && f.str("name_en") != f.str("name")) keep.push_back("name_en");
  };
  if (layer == "street_labels") {
    if (f.type != Feature::Geom::Line) return false;
    names();
    keep.push_back("ref");
    return !f.str("name").empty() || !f.str("name_en").empty() || !f.str("ref").empty();
  }
  if (layer == "place_labels") {
    names();
    keep.push_back("population");
    return f.type == Feature::Geom::Point;
  }
  if (layer == "street_labels_points") {
    keep.push_back("ref");
    return f.is("kind", "motorway_junction");
  }
  if (classify(f, layer).bucket == kNone) return false;
  if (layer == "streets")
    for (const char* k : {"rail", "tunnel", "bridge", "link"})
      if (f.flag(k)) keep.push_back(k);
  if (layer == "buildings" || layer == "ocean" || layer == "water_polygons") keep.clear();  // all drawn alike
  return true;
}

}  // namespace

std::string slimTile(const std::string& bytes) {
  const Tile t = decodeTile(bytes);
  std::string out;
  for (const Layer& layer : t.layers) {
    std::vector<std::string> keys, values;
    std::map<std::string, uint32_t> keyAt, valueAt;
    const auto index = [](std::vector<std::string>& all, std::map<std::string, uint32_t>& at, std::string s) {
      const auto [it, fresh] = at.emplace(s, static_cast<uint32_t>(all.size()));
      if (fresh) all.push_back(std::move(s));
      return it->second;
    };
    std::vector<Shape> shapes;
    std::map<std::pair<int, std::vector<uint32_t>>, size_t> alike;
    std::vector<std::string_view> keep;
    // Labels stand each for itself: which one is shown first goes by their order.
    const bool label = layer.name == "street_labels" || layer.name == "place_labels" || layer.name == "street_labels_points";
    for (const Feature& f : layer.features) {
      if (!wanted(f, layer.name, keep)) continue;
      std::vector<uint32_t> tags;
      for (const std::string_view k : keep) {
        const Value v = f.get(k);
        if (v.type == Value::Type::None || (v.type == Value::Type::String && v.str.empty())) continue;
        tags.push_back(index(keys, keyAt, std::string(k)));
        tags.push_back(index(values, valueAt, valueBytes(v)));
      }
      const auto put = [&](Feature::Geom type, const std::vector<Ring>& rings, bool alone) {
        size_t at = shapes.size();
        if (!alone && !label) at = alike.emplace(std::pair{static_cast<int>(type), tags}, at).first->second;
        if (at == shapes.size()) shapes.push_back({tags, type, {}, {}});
        for (const Ring& r : rings) shapes[at].add(r, type == Feature::Geom::Polygon);
      };
      if (f.type == Feature::Geom::Polygon) {
        for (const auto& polygon : f.polygons)
          if (!polygon.empty()) put(f.type, polygon, area2(polygon[0]) <= 0);  // wound the wrong way: beside others it would be a hole
      } else if (f.type == Feature::Geom::Point) {
        if (!f.lines.empty() && !f.lines[0].empty()) put(f.type, {{f.lines[0][0]}}, false);
      } else {
        std::vector<Ring> lines;
        for (const Ring& r : f.lines)
          if (r.size() > 1) lines.push_back(r);
        if (!lines.empty()) put(f.type, lines, false);
      }
    }
    if (shapes.empty()) continue;
    std::string l;
    num(l, 15 << 3);
    num(l, 2);
    field(l, 1, std::string(layer.name));
    for (const Shape& s : shapes) {
      std::string f, part;
      for (const uint32_t v : s.tags) num(part, v);
      if (!part.empty()) field(f, 2, part);
      num(f, 3 << 3);
      num(f, static_cast<uint64_t>(s.type));
      part.clear();
      for (const uint32_t v : s.geometry) num(part, v);
      field(f, 4, part);
      field(l, 2, f);
    }
    for (const std::string& k : keys) field(l, 3, k);
    for (const std::string& v : values) field(l, 4, v);
    num(l, 5 << 3);
    num(l, layer.extent);
    field(out, 3, l);
  }
  return out;
}

}  // namespace dm::map
