#pragma once
// Speed cameras and average-speed zones for the whole UK, from OpenStreetMap,
// each pinned to its road. Most cameras are mapped beside the road, not on it,
// so the road details file does not have them; this small file (built by
// tools/roadside_build.cpp) does, and ships inside the app.

#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

#include "dm/geo.hpp"
#include "dm/routing_core.hpp"

namespace dm {

class Roadside {
 public:
  struct Camera {
    LatLon pos;               // on the road's centre line
    double bearingDeg = 0.0;  // the road's direction there
    bool oneWay = false;      // only for traffic going that way; else both ways
    int limitMph = 0;         // 0 when not known
  };
  struct Zone {
    LatLon from, to;
    int limitMph = 0;
  };
  // Reads the file's text. Lines it does not know are skipped (a newer file).
  static Roadside parse(const std::string& text);

  // What the route passes, in metres along it (`pointAtM`: distance at each point).
  std::vector<double> camerasOn(const Route& route, const std::vector<double>& pointAtM) const;
  std::vector<std::pair<double, double>> zonesOn(const Route& route, const std::vector<double>& pointAtM) const;

  size_t cameraCount() const { return cameras_.size(); }
  size_t zoneCount() const { return zones_.size(); }

 private:
  std::vector<Camera> cameras_;
  std::vector<Zone> zones_;
  std::unordered_map<int64_t, std::vector<int>> cells_;  // cameras by 0.01 degree square
};

// How far `p` is from the piece a-b, and where along it (0..1) the nearest point is.
double distanceToPieceM(LatLon p, LatLon a, LatLon b, double* f);

}  // namespace dm
