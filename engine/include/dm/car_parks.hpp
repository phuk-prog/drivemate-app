#pragma once
// Car parks: their outlines (uk-parks.dmpark, Drivemate-map/tools/routing_core/car_parks.py) and where a car goes in. Few entrances are
// mapped as such, so they are found: wherever a road that a car may drive crosses the outline from outside. Most are in the file, from all the
// roads there are; the routing core has no lanes of private car parks. A way that only leads out is no way in, and a passage from one half of
// a car park to the other is neither.

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "dm/geo.hpp"
#include "dm/routing_core.hpp"

namespace dm {

struct CarPark {
  enum Who : uint8_t { Open, Customers, Private };
  enum Kind : uint8_t { Ground, Storeys, Under, Street };
  Who who = Open;
  Kind kind = Ground;
  int fee = 0;            // 0 not known, 1 free, 2 to be paid
  bool entrance = false;  // not a car park, but a way into one: mapped as such (one corner), or found when the file was made (two: on the outline, and within)
  bool in = true, out = true;  // of an entrance
  double leadsM = -1;     // of an entrance: how much road in the car park it leads to, -1 not known
  std::string name;
  std::vector<LatLon> corners;  // once each; a single one: only where it is, not how large
  double groundM2 = 0;
  bool holds(LatLon p) const;
  double offM(LatLon p) const;  // from its edge; 0 inside
};

// Where a car goes into a car park, or out of it.
struct ParkGate {
  LatLon at;              // on the outline
  LatLon within;          // some metres further on, on the road inside: where to drive to
  double bearingDeg = 0;  // going in
  bool in = false, out = false;
  double leadsM = 0;      // how much road there is in the car park that it leads to
  bool sure = true;       // a road crosses the outline there; else only the road that comes closest
};

class CarParks {
 public:
  static std::shared_ptr<const CarParks> open(const std::string& path);  // null when it is missing or damaged
  ~CarParks();
  CarParks(const CarParks&) = delete;
  CarParks& operator=(const CarParks&) = delete;

  std::vector<CarPark> in(double south, double west, double north, double east) const;  // with any part in it
  // The ways into and out of `park`; `core`: the roads.
  std::vector<ParkGate> gates(const RoutingCore& core, const CarPark& park) const;

  // Where to drive to for a place: the car parks that are likely its own, and public ones a short walk away, each with its ways in, the
  // quickest from `from` first.
  struct Choice {
    CarPark park;
    double offM = 0;       // from the place to the edge of the car park
    bool own = false;      // the place stands in it or right beside it
    std::vector<ParkGate> ways;
  };
  std::vector<Choice> forPlace(const RoutingCore& core, LatLon place, LatLon from, double maxM = 250.0) const;

 private:
  CarParks() = default;
  int fd_ = -1;
  void* map_ = nullptr;
  size_t size_ = 0;
  const uint8_t *keys_ = nullptr, *starts_ = nullptr, *blob_ = nullptr;
  int32_t cells_ = 0, cell_ = 1;
};

}  // namespace dm
