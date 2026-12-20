#include "dm/map/mvt.hpp"

#include <cstring>
#include <stdexcept>

namespace dm::map {
namespace {

// A minimal protocol buffer reader: just what vector tiles use.
struct Pb {
  const uint8_t* p;
  const uint8_t* end;

  bool more() const { return p < end; }
  uint64_t varint() {
    uint64_t v = 0;
    for (int s = 0; s < 64; s += 7) {
      if (p >= end) throw std::runtime_error("Map tile is damaged");
      const uint8_t b = *p++;
      v |= static_cast<uint64_t>(b & 0x7F) << s;
      if (!(b & 0x80)) return v;
    }
    throw std::runtime_error("Map tile is damaged");
  }
  Pb bytes() {
    const uint64_t n = varint();
    if (n > static_cast<uint64_t>(end - p)) throw std::runtime_error("Map tile is damaged");
    Pb sub{p, p + n};
    p += n;
    return sub;
  }
  void skip(int wire) {
    switch (wire) {
      case 0: varint(); break;
      case 1: advance(8); break;
      case 2: bytes(); break;
      case 5: advance(4); break;
      default: throw std::runtime_error("Map tile is damaged");
    }
  }
  void advance(size_t n) {
    if (n > static_cast<size_t>(end - p)) throw std::runtime_error("Map tile is damaged");
    p += n;
  }
  std::string_view view() const { return {reinterpret_cast<const char*>(p), static_cast<size_t>(end - p)}; }
};

int32_t zigzag(uint32_t v) { return static_cast<int32_t>((v >> 1) ^ (~(v & 1) + 1)); }

Value readValue(Pb pb) {
  Value v;
  while (pb.more()) {
    const uint64_t key = pb.varint();
    const int field = static_cast<int>(key >> 3), wire = static_cast<int>(key & 7);
    switch (field) {
      case 1:
        v.type = Value::Type::String;
        v.str = pb.bytes().view();
        break;
      case 2: {
        float f;
        std::memcpy(&f, pb.p, 4);
        pb.advance(4);
        v.type = Value::Type::Number;
        v.num = f;
        break;
      }
      case 3: {
        double d;
        std::memcpy(&d, pb.p, 8);
        pb.advance(8);
        v.type = Value::Type::Number;
        v.num = d;
        break;
      }
      case 4:
        v.type = Value::Type::Number;
        v.num = static_cast<double>(static_cast<int64_t>(pb.varint()));
        break;
      case 5:
        v.type = Value::Type::Number;
        v.num = static_cast<double>(pb.varint());
        break;
      case 6: {
        const uint64_t u = pb.varint();
        v.type = Value::Type::Number;
        v.num = static_cast<double>(static_cast<int64_t>((u >> 1) ^ (~(u & 1) + 1)));
        break;
      }
      case 7:
        v.type = Value::Type::Bool;
        v.b = pb.varint() != 0;
        break;
      default: pb.skip(wire);
    }
  }
  return v;
}

std::vector<uint32_t> packed(Pb pb) {
  std::vector<uint32_t> out;
  while (pb.more()) out.push_back(static_cast<uint32_t>(pb.varint()));
  return out;
}

int64_t ringArea2(const Ring& r) {
  int64_t a = 0;
  for (size_t i = 0, j = r.size() - 1; i < r.size(); j = i++)
    a += static_cast<int64_t>(r[j].x) * r[i].y - static_cast<int64_t>(r[i].x) * r[j].y;
  return a;
}

void decodeGeometry(const std::vector<uint32_t>& g, Feature& f) {
  std::vector<Ring> rings;
  Ring cur;
  int32_t x = 0, y = 0;
  size_t i = 0;
  while (i < g.size()) {
    const uint32_t cmd = g[i] & 7, count = g[i] >> 3;
    ++i;
    if (cmd == 1 || cmd == 2) {
      if (i + 2 * static_cast<size_t>(count) > g.size()) throw std::runtime_error("Map tile is damaged");
      for (uint32_t k = 0; k < count; ++k) {
        x += zigzag(g[i++]);
        y += zigzag(g[i++]);
        if (cmd == 1 && f.type != Feature::Geom::Point) {
          if (!cur.empty()) rings.push_back(std::move(cur));
          cur.clear();
        }
        cur.push_back({x, y});
      }
    } else if (cmd == 7) {
      if (!cur.empty()) {
        rings.push_back(std::move(cur));
        cur.clear();
      }
    } else {
      throw std::runtime_error("Map tile is damaged");
    }
  }
  if (!cur.empty()) rings.push_back(std::move(cur));

  if (f.type == Feature::Geom::Polygon) {
    // Outer rings wind clockwise in tile coordinates (positive area); holes follow their outer ring.
    for (Ring& r : rings) {
      if (r.size() < 3) continue;
      const int64_t a = ringArea2(r);
      if (a > 0 || f.polygons.empty()) f.polygons.emplace_back();
      if (a != 0) f.polygons.back().push_back(std::move(r));
    }
  } else {
    f.lines = std::move(rings);
  }
}

}  // namespace

Value Feature::get(std::string_view key) const {
  for (size_t i = 0; i + 1 < tags.size(); i += 2) {
    if (tags[i] < layer->keys.size() && layer->keys[tags[i]] == key) {
      return tags[i + 1] < layer->values.size() ? layer->values[tags[i + 1]] : Value{};
    }
  }
  return Value{};
}

bool Feature::flag(std::string_view key) const {
  const Value v = get(key);
  switch (v.type) {
    case Value::Type::Bool: return v.b;
    case Value::Type::Number: return v.num != 0;
    case Value::Type::String: return v.str == "yes" || v.str == "true" || v.str == "1";
    default: return false;
  }
}

const Layer* Tile::layer(std::string_view name) const {
  for (const Layer& l : layers)
    if (l.name == name) return &l;
  return nullptr;
}

Tile decodeTile(std::string bytes) {
  Tile t;
  t.bytes = std::make_unique<std::string>(std::move(bytes));
  const auto* data = reinterpret_cast<const uint8_t*>(t.bytes->data());
  Pb pb{data, data + t.bytes->size()};
  while (pb.more()) {
    const uint64_t key = pb.varint();
    if ((key >> 3) != 3 || (key & 7) != 2) {
      pb.skip(static_cast<int>(key & 7));
      continue;
    }
    Pb lpb = pb.bytes();
    Layer layer;
    std::vector<Pb> features;
    while (lpb.more()) {
      const uint64_t k = lpb.varint();
      const int field = static_cast<int>(k >> 3), wire = static_cast<int>(k & 7);
      switch (field) {
        case 1: layer.name = lpb.bytes().view(); break;
        case 2: features.push_back(lpb.bytes()); break;
        case 3: layer.keys.push_back(lpb.bytes().view()); break;
        case 4: layer.values.push_back(readValue(lpb.bytes())); break;
        case 5: layer.extent = static_cast<uint32_t>(lpb.varint()); break;
        default: lpb.skip(wire);
      }
    }
    t.layers.push_back(std::move(layer));
    Layer& l = t.layers.back();
    l.features.reserve(features.size());
    for (Pb fpb : features) {
      Feature f;
      f.layer = &l;
      std::vector<uint32_t> geometry;
      while (fpb.more()) {
        const uint64_t k = fpb.varint();
        const int field = static_cast<int>(k >> 3), wire = static_cast<int>(k & 7);
        switch (field) {
          case 2: f.tags = packed(fpb.bytes()); break;
          case 3: f.type = static_cast<Feature::Geom>(fpb.varint()); break;
          case 4: geometry = packed(fpb.bytes()); break;
          default: fpb.skip(wire);
        }
      }
      decodeGeometry(geometry, f);
      l.features.push_back(std::move(f));
    }
  }
  // Layers moved into the vector above: point features at their final layers.
  for (Layer& l : t.layers)
    for (Feature& f : l.features) f.layer = &l;
  return t;
}

}  // namespace dm::map
