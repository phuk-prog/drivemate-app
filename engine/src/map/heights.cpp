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

HighMesh raise(const Tile& tile, const std::vector<Heights::Known>& known, double tileM) {
  HighMesh m;
  if (known.empty() && tileM <= 0) return m;
  for (const Layer& layer : tile.layers) {
    if (layer.name != "buildings") continue;
    const float scale = 1.0f / static_cast<float>(layer.extent ? layer.extent : 4096);
    for (const Feature& f : layer.features)
      for (const auto& polygon : f.polygons) {
        if (polygon.empty() || polygon[0].size() < 3) continue;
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
        for (auto k = std::lower_bound(known.begin(), known.end(), west, [](const Heights::Known& a, float x) { return a.x < x; }); k != known.end() && k->x <= east; ++k) {
          if (k->y < north || k->y > south) continue;
          bool in = false;
          for (const auto& v : rings)
            for (size_t i = 0, j = v.size() - 1; i < v.size(); j = i++)
              if ((v[i].y > k->y) != (v[j].y > k->y) && k->x < (v[j].x - v[i].x) * (k->y - v[i].y) / (v[j].y - v[i].y) + v[i].x) in = !in;
          if (in) high = std::max(high, k->metres);
        }
        if (high <= 0 && tileM > 0 && !rings.empty()) {
          double twice = 0;
          const auto& v = rings[0];
          for (size_t i = 0, j = v.size() - 1; i < v.size(); j = i++) twice += static_cast<double>(v[j].x) * v[i].y - static_cast<double>(v[i].x) * v[j].y;
          high = usualHeightM(std::fabs(twice) / 2 * tileM * tileM);
        }
        if (high < kLeastM) continue;
        for (const auto& v : rings) {
          for (size_t i = 0, j = v.size() - 1; i < v.size(); j = i++) {
            const float dx = v[i].x - v[j].x, dy = v[i].y - v[j].y, len = std::hypot(dx, dy);
            if (len <= 0) continue;
            // Lit from the north-west, whichever side of the wall is out.
            const float light = 0.80f + 0.14f * std::fabs((dy - dx) * 0.7071f / len);
            const auto b = static_cast<uint32_t>(m.verts.size());
            m.verts.insert(m.verts.end(), {{v[j].x, v[j].y, 0, light - 0.12f}, {v[i].x, v[i].y, 0, light - 0.12f}, {v[i].x, v[i].y, high, light}, {v[j].x, v[j].y, high, light}});
            m.idx.insert(m.idx.end(), {b, b + 1, b + 2, b, b + 2, b + 3});
          }
        }
        const auto b = static_cast<uint32_t>(m.verts.size());
        for (const auto& v : rings)
          for (const Vec2& p : v) m.verts.push_back({p.x, p.y, high, 1.06f});
        triangulate(rings, b, m.idx);
      }
  }
  return m;
}

}  // namespace dm::map
