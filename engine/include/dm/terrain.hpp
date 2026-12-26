#pragma once
// How high the ground is in Great Britain: uk-terrain.dmhill (Drivemate-map/tools/routing_core/terrain.py, from OS Terrain 50), a height
// about every 200 m. For the shade of hills on the map and for what a climb costs. Northern Ireland is not in it.

#include <cmath>
#include <cstdint>
#include <memory>
#include <string>

#include "dm/geo.hpp"

namespace dm {

class Terrain {
 public:
  static std::shared_ptr<const Terrain> open(const std::string& path);  // null when it is missing or damaged
  ~Terrain();
  Terrain(const Terrain&) = delete;
  Terrain& operator=(const Terrain&) = delete;

  // Metres above the sea, between the places it knows; NaN where it knows none.
  double heightM(LatLon p) const;

 private:
  Terrain() = default;
  double at(int64_t row, int64_t col) const;
  int fd_ = -1;
  void* map_ = nullptr;
  size_t size_ = 0;
  double south_ = 0, west_ = 0, stepN_ = 1, stepE_ = 1;
  int32_t rows_ = 0, cols_ = 0, side_ = 0, across_ = 0, blocks_ = 0;
  const uint8_t *index_ = nullptr, *data_ = nullptr;
};

}  // namespace dm
