#pragma once
// Ways on foot, offline: from where the car is left to the door, and back to the car. The footpaths, steps and pedestrian
// streets come from uk-walk.dmwalk (Drivemate-map/tools/routing_core/walk_paths.py), the roads from the routing core.
//
// Never along a motorway, a road where walking is forbidden, a main road with fast traffic and no pavement (as the map
// has it), or a way that is private; a private road only close to either end. Without the file there is no walking route.

#include <cstdint>
#include <memory>
#include <string>
#include <unordered_set>
#include <vector>

#include "dm/geo.hpp"
#include "dm/routing_core.hpp"
#include "dm/way_tags.hpp"

namespace dm {

struct WalkStep {
  double atM = 0;
  double turnDeg = 0;  // positive: to the right
  std::string text;    // "Turn left onto High Street", "Go down or up the steps"
};

struct WalkRoute {
  std::vector<LatLon> points;
  std::vector<WalkStep> steps;  // the first is how to set off, the last is the end
  double metres = 0, seconds = 0;
  double startShortM = 0, endShortM = 0;  // how far it starts and stops from the places asked for: straight there, the map has no way
  bool stairs = false;
};

class WalkPaths {
 public:
  static std::unique_ptr<WalkPaths> open(const std::string& path);  // null when it is missing or damaged
  ~WalkPaths();
  WalkPaths(const WalkPaths&) = delete;
  WalkPaths& operator=(const WalkPaths&) = delete;

  static constexpr double kFurthestM = 5000.0;  // in a straight line

  struct Options {
    bool noStairs = false;
  };
  // The quickest way on foot. False when there is none, or it is too far. `tags` may be null: then the roads have no names.
  bool route(const RoutingCore& core, const TagSource* tags, LatLon from, LatLon to, const Options& o, WalkRoute* out) const;
  bool route(const RoutingCore& core, const TagSource* tags, LatLon from, LatLon to, WalkRoute* out) const { return route(core, tags, from, to, Options{}, out); }

  size_t bytes() const { return size_; }

 private:
  WalkPaths() = default;
  struct Graph;
  void load(Graph& g, const RoutingCore& core, double south, double west, double north, double east) const;
  int fd_ = -1;
  void* map_ = nullptr;
  size_t size_ = 0;
  const uint8_t *keys_ = nullptr, *starts_ = nullptr, *notOnFoot_ = nullptr, *blob_ = nullptr;
  int32_t cells_ = 0, notOnFootCount_ = 0, cell_ = 1;
};

}  // namespace dm
