#pragma once
// Motorway junction numbers from the map packs (Shortbread's
// street_labels_points, kind motorway_junction), for guidance: the routing
// core's road details do not carry them. Reads only the tile under the
// exit, on demand, so it costs nothing until a route has a slip-road exit.

#include <memory>
#include <mutex>
#include <string>
#include <vector>

#include "dm/guidance.hpp"
#include "dm/map/pmtiles.hpp"

namespace dm::map {

class TileJunctions : public JunctionSource {
 public:
  // Adds a map pack (a file, or part of one). Returns false if it cannot be read.
  bool addFile(const std::string& path);
  bool addFd(int fd, int64_t offset, int64_t length);
  void clear();
  std::string junctionNear(LatLon at, double withinM) const override;

 private:
  mutable std::mutex mu_;
  std::vector<std::unique_ptr<PmTiles>> files_;
};

}  // namespace dm::map
