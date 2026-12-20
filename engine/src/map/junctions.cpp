#include "dm/map/junctions.hpp"

#include <cmath>

#include "dm/map/mvt.hpp"

namespace dm::map {

bool TileJunctions::addFile(const std::string& path) {
  try {
    auto f = PmTiles::open(path);
    std::lock_guard<std::mutex> lock(mu_);
    files_.push_back(std::move(f));
    return true;
  } catch (const std::exception&) {
    return false;
  }
}

bool TileJunctions::addFd(int fd, int64_t offset, int64_t length) {
  try {
    auto f = PmTiles::openFd(fd, offset, length);
    std::lock_guard<std::mutex> lock(mu_);
    files_.push_back(std::move(f));
    return true;
  } catch (const std::exception&) {
    return false;
  }
}

void TileJunctions::clear() {
  std::lock_guard<std::mutex> lock(mu_);
  files_.clear();
}

std::string TileJunctions::junctionNear(LatLon at, double withinM) const {
  std::lock_guard<std::mutex> lock(mu_);
  std::string best;
  double bestM = withinM;
  for (const auto& f : files_) {
    if (at.lon < f->bounds(0) || at.lat < f->bounds(1) || at.lon > f->bounds(2) || at.lat > f->bounds(3)) continue;
    const int z = std::min(14, f->maxZoom());
    if (z < 12) continue;  // overview packs have no junction labels
    const double n = std::ldexp(1.0, z);
    const double r = at.lat * M_PI / 180.0;
    const double fx = (at.lon + 180.0) / 360.0 * n;
    const double fy = (1.0 - std::log(std::tan(r) + 1.0 / std::cos(r)) / M_PI) / 2.0 * n;
    std::string bytes;
    if (!f->tile({z, static_cast<int>(fx), static_cast<int>(fy)}, &bytes)) continue;
    Tile t;
    try {
      t = decodeTile(std::move(bytes));
    } catch (const std::exception&) {
      continue;
    }
    const Layer* l = t.layer("street_labels_points");
    if (!l) continue;
    for (const Feature& ft : l->features) {
      if (!ft.is("kind", "motorway_junction") || ft.lines.empty() || ft.lines[0].empty()) continue;
      const std::string_view ref = ft.str("ref");
      if (ref.empty() || ref.size() > 6) continue;
      const Point p = ft.lines[0][0];
      const double px = std::floor(fx) + p.x / static_cast<double>(l->extent);
      const double py = std::floor(fy) + p.y / static_cast<double>(l->extent);
      const double lon = px / n * 360.0 - 180.0;
      const double lat = std::atan(std::sinh(M_PI * (1.0 - 2.0 * py / n))) * 180.0 / M_PI;
      const double d = distanceM(at, {lat, lon});
      if (d < bestM) {
        bestM = d;
        best = std::string(ref);
      }
    }
  }
  return best;
}

}  // namespace dm::map
