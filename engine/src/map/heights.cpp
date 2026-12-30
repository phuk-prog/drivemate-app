#include "dm/map/heights.hpp"

#include <fcntl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <cmath>
#include <cstring>

#include "dm/map/tessellate.hpp"

namespace dm::map {
namespace {

template <class T>
T get(const uint8_t* p) {
  T v;
  std::memcpy(&v, p, sizeof v);
  return v;
}

constexpr float kLeastM = 2.5f;

void face(HighMesh& m, std::initializer_list<HighVertex> corners) {
  const auto b = static_cast<uint32_t>(m.verts.size());
  m.verts.insert(m.verts.end(), corners);
  for (uint32_t i = 1; i + 1 < corners.size(); ++i) m.idx.insert(m.idx.end(), {b, b + i, b + i + 1});
}

// The smallest box round a house that lies along one of its walls: middle, the way it runs, and half its length and width, in the tile's units.
struct Box {
  Vec2 mid{0, 0}, way{1, 0};
  float half = 0, wide = 0;
};
Box boxOf(const std::vector<Vec2>& ring) {
  Box best;
  float least = 1e9f;
  for (size_t i = 0, j = ring.size() - 1; i < ring.size(); j = i++) {
    const float dx = ring[i].x - ring[j].x, dy = ring[i].y - ring[j].y, len = std::hypot(dx, dy);
    if (len <= 0) continue;
    const Vec2 u{dx / len, dy / len};
    float a0 = 1e9f, a1 = -1e9f, b0 = 1e9f, b1 = -1e9f;
    for (const Vec2& p : ring) {
      const float a = p.x * u.x + p.y * u.y, b = p.y * u.x - p.x * u.y;
      a0 = std::min(a0, a), a1 = std::max(a1, a), b0 = std::min(b0, b), b1 = std::max(b1, b);
    }
    const float area = (a1 - a0) * (b1 - b0);
    if (area >= least) continue;
    least = area;
    const float a = (a0 + a1) / 2, b = (b0 + b1) / 2;
    best.mid = {a * u.x - b * u.y, a * u.y + b * u.x};
    if (a1 - a0 >= b1 - b0) best.way = u, best.half = (a1 - a0) / 2, best.wide = (b1 - b0) / 2;
    else best.way = {-u.y, u.x}, best.half = (b1 - b0) / 2, best.wide = (a1 - a0) / 2;
  }
  return best;
}

// How light a slope or wall that looks along (x, y) is, with the sun in the north-west.
float lightOf(float x, float y) {
  const float len = std::hypot(x, y);
  return len > 0 ? 0.98f - 0.14f * (x + y) * 0.7071f / len : 1.0f;
}

// Two slopes from the eaves up to a ridge along the house, with a gable at either end.
void pitchedRoof(HighMesh& m, const Box& b, float eaves, float ridge) {
  const Vec2 u = b.way, v{-u.y, u.x};
  const auto at = [&](float a, float c) { return Vec2{b.mid.x + u.x * a + v.x * c, b.mid.y + u.y * a + v.y * c}; };
  const Vec2 e0 = at(-b.half, 0), e1 = at(b.half, 0);
  for (const float s : {-1.0f, 1.0f}) {
    const Vec2 p = at(-b.half, s * b.wide), q = at(b.half, s * b.wide);
    const float l = lightOf(v.x * s, v.y * s);
    face(m, {{p.x, p.y, eaves, l, 1}, {q.x, q.y, eaves, l, 1}, {e1.x, e1.y, ridge, l, 1}, {e0.x, e0.y, ridge, l, 1}});
    const Vec2 g0 = at(s * b.half, -b.wide), g1 = at(s * b.half, b.wide), top = s < 0 ? e0 : e1;
    const float w = lightOf(u.x * s, u.y * s) - 0.08f;
    face(m, {{g0.x, g0.y, eaves, w, 0}, {g1.x, g1.y, eaves, w, 0}, {top.x, top.y, ridge, w, 0}});
  }
}

bool within(const std::vector<Ring>& polygon, double x, double y) {
  bool in = false;
  for (const Ring& v : polygon)
    for (size_t i = 0, j = v.size() - 1; i < v.size(); j = i++)
      if ((v[i].y > y) != (v[j].y > y) && x < static_cast<double>(v[j].x - v[i].x) * (y - v[i].y) / static_cast<double>(v[j].y - v[i].y) + v[i].x) in = !in;
  return in;
}

uint32_t mixed(uint32_t v) {
  v ^= v >> 16, v *= 0x7feb352dU, v ^= v >> 15, v *= 0x846ca68bU;
  return v ^ (v >> 16);
}

}  // namespace

Heights::~Heights() {
  if (map_ && map_ != MAP_FAILED) munmap(map_, size_);
  if (fd_ >= 0) close(fd_);
}

// "DMHIGH01", days since 1970, tiles; tile keys (int64, y << 32 | x), first entry of each (int32, tiles + 1), entries:
// uint32 x << 20 | y << 8 | height, places in 4096ths of the tile. Height: half metres to 100 m, then steps of 4 m.
std::shared_ptr<const Heights> Heights::open(const std::string& path) {
  auto h = std::shared_ptr<Heights>(new Heights());
  h->fd_ = ::open(path.c_str(), O_RDONLY | O_CLOEXEC);
  struct stat st {};
  if (h->fd_ < 0 || fstat(h->fd_, &st) != 0 || st.st_size < 20) return nullptr;
  h->size_ = static_cast<size_t>(st.st_size);
  h->map_ = mmap(nullptr, h->size_, PROT_READ, MAP_SHARED, h->fd_, 0);
  if (h->map_ == MAP_FAILED) return nullptr;
  const auto* b = static_cast<const uint8_t*>(h->map_);
  h->tiles_ = get<int32_t>(b + 12);
  if (std::memcmp(b, "DMHIGH01", 8) != 0 || h->tiles_ < 0) return nullptr;
  const uint64_t n = static_cast<uint64_t>(h->tiles_), head = 16 + n * 8 + (n + 1) * 4;
  if (head > h->size_) return nullptr;
  h->keys_ = b + 16;
  h->starts_ = h->keys_ + n * 8;
  h->known_ = b + head;
  if (head + static_cast<uint64_t>(static_cast<uint32_t>(get<int32_t>(h->starts_ + n * 4))) * 4 != h->size_) return nullptr;
  madvise(h->map_, h->size_, MADV_RANDOM);
  return h;
}

std::vector<Heights::Known> Heights::tile(int x, int y) const {
  const int64_t key = static_cast<int64_t>(y) << 32 | static_cast<uint32_t>(x);
  int32_t lo = 0, hi = tiles_;
  while (lo < hi) {
    const int32_t mid = lo + (hi - lo) / 2;
    if (get<int64_t>(keys_ + int64_t(mid) * 8) < key) lo = mid + 1;
    else hi = mid;
  }
  std::vector<Known> out;
  if (lo == tiles_ || get<int64_t>(keys_ + int64_t(lo) * 8) != key) return out;
  const uint32_t first = get<uint32_t>(starts_ + int64_t(lo) * 4), end = get<uint32_t>(starts_ + int64_t(lo) * 4 + 4), all = get<uint32_t>(starts_ + int64_t(tiles_) * 4);
  for (uint32_t i = first; i < end && i < all; ++i) {
    const uint32_t v = get<uint32_t>(known_ + size_t(i) * 4), h = v & 255;
    out.push_back({(static_cast<float>(v >> 20) + 0.5f) / 4096, (static_cast<float>((v >> 8) & 4095) + 0.5f) / 4096, h <= 200 ? static_cast<float>(h) * 0.5f : 100.0f + static_cast<float>(h - 200) * 4});
  }
  std::sort(out.begin(), out.end(), [](const Known& a, const Known& b) { return a.x < b.x; });
  return out;
}

float usualHeightM(double m2) {
  if (m2 < 12) return 0;       // a shed
  if (m2 < 45) return 2.6f;    // a garage
  if (m2 < 260) return 7.0f;   // a house of two floors with its roof
  if (m2 < 900) return 8.5f;   // a terrace, a block of a few shops
  return 9.5f;                 // a hall, a supermarket, a school
}

namespace {

void part(HighMesh& m, uint32_t first, float west, float east, float north, float south) {
  m.parts.push_back({first, static_cast<uint32_t>(m.idx.size()) - first, (west + east) / 2, (north + south) / 2, std::hypot(east - west, south - north) / 2, false});
}

// `only`: just the building there. The others are passed over.
HighMesh raiseSome(const Tile& tile, const std::vector<Heights::Known>& known, double tileM, const Ring* only) {
  HighMesh m;
  if (known.empty() && tileM <= 0) return m;
  for (const Layer& layer : tile.layers) {
    if (layer.name != "buildings") continue;
    const float scale = 1.0f / static_cast<float>(layer.extent ? layer.extent : 4096);
    for (const Feature& f : layer.features)
      for (const auto& polygon : f.polygons) {
        if (polygon.empty() || polygon[0].size() < 3 || (only && &polygon[0] != only)) continue;
        const auto first = static_cast<uint32_t>(m.idx.size());
        std::vector<std::vector<Vec2>> rings;
        float west = 2, east = -1, north = 2, south = -1;
        for (const Ring& r : polygon) {
          std::vector<Vec2> v;
          for (const Point& p : r) v.push_back({static_cast<float>(p.x) * scale, static_cast<float>(p.y) * scale});
          if (v.size() > 1 && v.front().x == v.back().x && v.front().y == v.back().y) v.pop_back();
          if (rings.empty())
            for (const Vec2& p : v) west = std::min(west, p.x), east = std::max(east, p.x), north = std::min(north, p.y), south = std::max(south, p.y);
          rings.push_back(std::move(v));
        }
        float high = 0;
        bool guessed = false;
        double groundM2 = 0;
        for (auto k = std::lower_bound(known.begin(), known.end(), west, [](const Heights::Known& a, float x) { return a.x < x; }); k != known.end() && k->x <= east; ++k) {
          if (k->y < north || k->y > south) continue;
          bool in = false;
          for (const auto& v : rings)
            for (size_t i = 0, j = v.size() - 1; i < v.size(); j = i++)
              if ((v[i].y > k->y) != (v[j].y > k->y) && k->x < (v[j].x - v[i].x) * (k->y - v[i].y) / (v[j].y - v[i].y) + v[i].x) in = !in;
          if (in) high = std::max(high, k->metres);
        }
        if (tileM > 0 && !rings.empty()) {
          double twice = 0;
          const auto& v = rings[0];
          for (size_t i = 0, j = v.size() - 1; i < v.size(); j = i++) twice += static_cast<double>(v[j].x) * v[i].y - static_cast<double>(v[i].x) * v[j].y;
          groundM2 = std::fabs(twice) / 2 * tileM * tileM;
          if (high <= 0) high = usualHeightM(groundM2), guessed = true;
        }
        if (high < kLeastM) continue;
        // A house: about a rectangle, not deep, and no higher than houses are. Its walls end at the eaves and a pitched roof stands on them.
        float eaves = high;
        Box house;
        if (tileM > 0 && rings.size() == 1 && groundM2 >= 30 && groundM2 < 900 && high < 12.5f) {
          house = boxOf(rings[0]);
          const double deepM = 2 * house.wide * tileM, boxM2 = 4 * house.half * house.wide * tileM * tileM;
          if (deepM > 3 && deepM < 13.5 && groundM2 > 0.78 * boxM2) eaves = std::max(high * 0.5f, high - static_cast<float>(std::min(3.2, 0.36 * deepM)));
        }
        const bool pitched = eaves < high;
        const bool windows = tileM > 0 && !(guessed && groundM2 < 45);
        for (const auto& v : rings) {
          float along = 0;
          for (size_t i = 0, j = v.size() - 1; i < v.size(); j = i++) {
            const float dx = v[i].x - v[j].x, dy = v[i].y - v[j].y, len = std::hypot(dx, dy);
            if (len <= 0) continue;
            // Lit from the north-west, whichever side of the wall is out.
            const float light = 0.80f + 0.14f * std::fabs((dy - dx) * 0.7071f / len);
            const auto b = static_cast<uint32_t>(m.verts.size());
            const float from = windows ? along : -1, to = windows ? along + len * static_cast<float>(tileM) : -1;
            if (windows) along = to;
            m.verts.insert(m.verts.end(), {{v[j].x, v[j].y, 0, light - 0.12f, 0, from}, {v[i].x, v[i].y, 0, light - 0.12f, 0, to}, {v[i].x, v[i].y, eaves, light, 0, to}, {v[j].x, v[j].y, eaves, light, 0, from}});
            m.idx.insert(m.idx.end(), {b, b + 1, b + 2, b, b + 2, b + 3});
          }
        }
        if (pitched) {
          pitchedRoof(m, house, eaves, high);
          part(m, first, west, east, north, south);
          continue;
        }
        const auto b = static_cast<uint32_t>(m.verts.size());
        for (const auto& v : rings)
          for (const Vec2& p : v) m.verts.push_back({p.x, p.y, high, 1.06f, 0});
        triangulate(rings, b, m.idx);
        part(m, first, west, east, north, south);
      }
  }
  return m;
}

}  // namespace

HighMesh raise(const Tile& tile, const std::vector<Heights::Known>& known, double tileM) { return raiseSome(tile, known, tileM, nullptr); }

HighMesh raiseOne(const Tile& tile, const std::vector<Heights::Known>& known, float x, float y, float reach, double tileM) {
  const Ring* best = nullptr;
  double least = reach;
  for (const Layer& layer : tile.layers) {
    if (layer.name != "buildings") continue;
    const double scale = 1.0 / static_cast<double>(layer.extent ? layer.extent : 4096);
    for (const Feature& f : layer.features)
      for (const auto& polygon : f.polygons) {
        if (polygon.empty() || polygon[0].size() < 3) continue;
        const Ring& r = polygon[0];
        bool in = false;
        double near = 1e9;
        for (size_t i = 0, j = r.size() - 1; i < r.size(); j = i++) {
          const double ax = r[i].x * scale, ay = r[i].y * scale, bx = r[j].x * scale, by = r[j].y * scale;
          if ((ay > y) != (by > y) && x < (bx - ax) * (y - ay) / (by - ay) + ax) in = !in;
          near = std::min(near, std::hypot(ax - x, ay - y));
        }
        if (in) near = 0;
        if (near < least) least = near, best = &r;
      }
  }
  return best ? raiseSome(tile, known, tileM, best) : HighMesh{};
}

void addTrees(HighMesh& m, const Tile& tile, double tileM) {
  if (tileM <= 0) return;
  constexpr double kCellM = 11.0, kReachM = 75.0;
  constexpr size_t kMost = 2500;
  const int n = static_cast<int>(tileM / kCellM);
  if (n < 1 || n > 1000) return;
  // Which cells have a road, and which are near enough to one to be seen from it.
  std::vector<uint8_t> cell(static_cast<size_t>(n) * static_cast<size_t>(n), 0);
  bool woods = false;
  for (const Layer& layer : tile.layers) {
    if (layer.name == "land") {
      for (const Feature& f : layer.features) woods = woods || f.str("kind") == "forest" || f.str("kind") == "wood";
    }
  }
  if (!woods) return;
  const auto mark = [&](double cx, double cy, double reachM, uint8_t as) {
    const int r = static_cast<int>(std::ceil(reachM / kCellM));
    const int x = static_cast<int>(cx * n), y = static_cast<int>(cy * n);
    for (int j = std::max(0, y - r); j <= std::min(n - 1, y + r); ++j)
      for (int i = std::max(0, x - r); i <= std::min(n - 1, x + r); ++i) {
        const double d = std::hypot((i + 0.5) / n - cx, (j + 0.5) / n - cy) * tileM;
        uint8_t& c = cell[static_cast<size_t>(j) * static_cast<size_t>(n) + static_cast<size_t>(i)];
        if (d <= reachM) c = std::max(c, as);
      }
  };
  for (const Layer& layer : tile.layers) {
    if (layer.name != "streets") continue;
    const double scale = 1.0 / static_cast<double>(layer.extent ? layer.extent : 4096);
    for (const Feature& f : layer.features) {
      if (f.type != Feature::Geom::Line || f.flag("tunnel")) continue;
      const auto kind = f.str("kind");
      const bool road = kind == "motorway" || kind == "trunk" || kind == "primary" || kind == "secondary" || kind == "tertiary" || kind == "unclassified" || kind == "residential";
      const double clearM = kind == "motorway" ? 22 : kind == "trunk" || kind == "primary" ? 17 : 13;
      for (const auto& line : f.lines)
        for (size_t i = 0; i + 1 < line.size(); ++i) {
          const double x0 = line[i].x * scale, y0 = line[i].y * scale, x1 = line[i + 1].x * scale, y1 = line[i + 1].y * scale;
          const double lenM = std::hypot(x1 - x0, y1 - y0) * tileM;
          const int steps = std::max(1, static_cast<int>(lenM / 8));
          for (int k = 0; k <= steps; ++k) {
            const double x = x0 + (x1 - x0) * k / steps, y = y0 + (y1 - y0) * k / steps;
            mark(x, y, clearM, 2);
            if (road && k % 4 == 0) mark(x, y, kReachM, 1);
          }
        }
    }
  }
  size_t trees = 0;
  for (const Layer& layer : tile.layers) {
    if (layer.name != "land") continue;
    const double ext = static_cast<double>(layer.extent ? layer.extent : 4096);
    for (const Feature& f : layer.features) {
      const auto kind = f.str("kind");
      if (kind != "forest" && kind != "wood") continue;
      for (const auto& polygon : f.polygons) {
        if (polygon.empty() || polygon[0].size() < 3) continue;
        double x0 = 1e9, y0 = 1e9, x1 = -1e9, y1 = -1e9;
        for (const Point& p : polygon[0]) x0 = std::min<double>(x0, p.x), x1 = std::max<double>(x1, p.x), y0 = std::min<double>(y0, p.y), y1 = std::max<double>(y1, p.y);
        for (int j = std::max(0, static_cast<int>(y0 / ext * n)); j <= std::min(n - 1, static_cast<int>(y1 / ext * n)); ++j)
          for (int i = std::max(0, static_cast<int>(x0 / ext * n)); i <= std::min(n - 1, static_cast<int>(x1 / ext * n)); ++i) {
            uint8_t& c = cell[static_cast<size_t>(j) * static_cast<size_t>(n) + static_cast<size_t>(i)];
            if (c != 1) continue;
            const uint32_t h = mixed(static_cast<uint32_t>(j) * 4099U + static_cast<uint32_t>(i) + 1U);
            const double x = (i + 0.3 + 0.4 * (h & 255) / 255) / n, y = (j + 0.3 + 0.4 * ((h >> 8) & 255) / 255) / n;
            if (!within(polygon, x * ext, y * ext)) continue;
            if (++trees > kMost) return;
            c = 3;  // taken
            // A crown of two cones, one on the other, the sunny side lighter.
            const float top = 7.0f + 6.0f * static_cast<float>((h >> 16) & 255) / 255, r = static_cast<float>((2.6 + top * 0.12) / tileM);
            const auto fx = static_cast<float>(x), fy = static_cast<float>(y);
            const float tint = 0.92f + 0.16f * static_cast<float>(h >> 24) / 255;
            constexpr int kSides = 6;
            const auto b = static_cast<uint32_t>(m.verts.size());
            m.verts.push_back({fx, fy, top, 1.08f * tint, 2});
            m.verts.push_back({fx, fy, 1.2f, 0.62f * tint, 2});
            for (int k = 0; k < kSides; ++k) {
              const float a = 6.2831853f * static_cast<float>(k) / kSides, cx = std::cos(a), cy = std::sin(a);
              m.verts.push_back({fx + cx * r, fy + cy * r, top * 0.42f, (lightOf(cx, cy) - 0.12f) * tint, 2});
            }
            m.parts.push_back({static_cast<uint32_t>(m.idx.size()), 6 * kSides, fx, fy, r, true});
            for (uint32_t k = 0; k < kSides; ++k) {
              const uint32_t p = b + 2 + k, q = b + 2 + (k + 1) % kSides;
              m.idx.insert(m.idx.end(), {b, p, q, b + 1, q, p});
            }
          }
      }
    }
  }
}

}  // namespace dm::map
