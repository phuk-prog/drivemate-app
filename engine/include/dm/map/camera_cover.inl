// Tile cover for dm::map::Camera (included by camera.hpp).
#include <algorithm>
#include <cmath>

namespace dm::map {
namespace detail {

// Separating-axis test: convex polygon vs axis-aligned box.
inline bool polygonHitsBox(const std::vector<std::array<double, 2>>& poly, double x0, double y0, double x1,
                           double y1) {
  double minX = 1e300, minY = 1e300, maxX = -1e300, maxY = -1e300;
  for (const auto& p : poly) {
    minX = std::min(minX, p[0]);
    maxX = std::max(maxX, p[0]);
    minY = std::min(minY, p[1]);
    maxY = std::max(maxY, p[1]);
  }
  if (maxX < x0 || minX > x1 || maxY < y0 || minY > y1) return false;
  const double bx[4] = {x0, x1, x1, x0}, by[4] = {y0, y0, y1, y1};
  for (size_t i = 0; i < poly.size(); ++i) {
    const auto& a = poly[i];
    const auto& b = poly[(i + 1) % poly.size()];
    const double nx = b[1] - a[1], ny = a[0] - b[0];
    double pmin = 1e300, pmax = -1e300, qmin = 1e300, qmax = -1e300;
    for (const auto& p : poly) {
      const double d = p[0] * nx + p[1] * ny;
      pmin = std::min(pmin, d);
      pmax = std::max(pmax, d);
    }
    for (int k = 0; k < 4; ++k) {
      const double d = bx[k] * nx + by[k] * ny;
      qmin = std::min(qmin, d);
      qmax = std::max(qmax, d);
    }
    if (pmax < qmin || qmax < pmin) return false;
  }
  return true;
}

template <class MaxZoomFn>
void coverVisit(const Camera& cam, const CoverOptions& opt, MaxZoomFn& maxZoomAt,
                const std::vector<std::array<double, 2>>& poly, int z, int x, int y, std::vector<TileKey>& out) {
  const double size = cam.worldSize / static_cast<double>(1 << z);
  const double x0 = x * size, y0 = y * size, x1 = x0 + size, y1 = y0 + size;
  if (!polygonHitsBox(poly, x0, y0, x1, y1)) return;
  // Distance from the eye to the nearest point of the tile.
  const double nx = std::clamp(cam.eyeX, x0, x1), ny = std::clamp(cam.eyeY, y0, y1);
  const double dist = std::sqrt((nx - cam.eyeX) * (nx - cam.eyeX) + (ny - cam.eyeY) * (ny - cam.eyeY) +
                                cam.eyeZ * cam.eyeZ);
  const double wanted = cam.zoom + std::log2(cam.cameraDistance / std::max(dist, 1.0));
  const int deepest = std::min(opt.maxZoom, maxZoomAt(z, x, y));
  if (z >= deepest || z >= std::floor(wanted + 0.3)) {
    out.push_back({z, x, y});
    return;
  }
  for (int i = 0; i < 4; ++i) coverVisit(cam, opt, maxZoomAt, poly, z + 1, 2 * x + (i & 1), 2 * y + (i >> 1), out);
}

}  // namespace detail

template <class MaxZoomFn>
std::vector<TileKey> coverTiles(const Camera& cam, const CoverOptions& opt, MaxZoomFn maxZoomAt) {
  CoverWork work;
  coverTiles(cam, opt, maxZoomAt, work);
  return std::move(work.tiles);
}

template <class MaxZoomFn>
void coverTiles(const Camera& cam, const CoverOptions& opt, MaxZoomFn maxZoomAt, CoverWork& work) {
  std::vector<TileKey>& out = work.tiles;
  out.clear();
  groundFootprint(cam, opt.farLimit, work);
  const auto& poly = work.area;
  if (poly.size() < 3) return;
  detail::coverVisit(cam, opt, maxZoomAt, poly, 0, 0, 0, out);
  // Nearest first, so loading and drawing favour what the driver sees most.
  auto key = [&](const TileKey& k) {
    const double size = cam.worldSize / static_cast<double>(1 << k.z);
    const double mx = (k.x + 0.5) * size - cam.cx, my = (k.y + 0.5) * size - cam.cy;
    return mx * mx + my * my;
  };
  std::sort(out.begin(), out.end(), [&](const TileKey& a, const TileKey& b) { return key(a) < key(b); });
  if (static_cast<int>(out.size()) > opt.maxTiles) out.resize(static_cast<size_t>(opt.maxTiles));
}

}  // namespace dm::map
