#pragma once
// Speed cameras, average-speed zones and the turn lanes of two-way roads for the
// whole UK, from OpenStreetMap. Most cameras are mapped beside the road, not on
// it, so the road details file does not have them, and it does not say which way
// a two-way road was drawn, so not which lanes face the driver. Two small files
// do, and ship inside the app: cameras pinned to their road
// and lanes.

#include <cstdint>
#include <memory>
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
  // The same from files, comma separated (for the tools). Throws RoutingError if one cannot be read.
  static Roadside read(const std::string& paths);

  // What the route passes, in metres along it (`pointAtM`: distance at each point).
  std::vector<double> camerasOn(const Route& route, const std::vector<double>& pointAtM) const;
  std::vector<std::pair<double, double>> zonesOn(const Route& route, const std::vector<double>& pointAtM) const;

  // What to look out for (uk-spots.tsv has the same numbers).
  struct Spot {
    enum Kind : uint8_t { Crossing, RedLight, School, Hump, Pedestrian, Narrowing, Rumble, Ford, CattleGrid, Steep, HumpBridge, Animals, Height, Width, Weight };
    static constexpr int kKinds = 15;
    LatLon pos;
    float value = 0;       // metres, tonnes, or per cent (up is above zero)
    int16_t bearing = -1;  // only for those who drive that way; -1: both ways
    Kind kind = Crossing;
  };
  // One that a route or a road passes.
  struct Passed {
    Spot::Kind kind = Spot::Crossing;
    double atM = 0;  // along it
    double value = 0;
    LatLon place;
    double offM = 0;  // how far beside the line it is mapped
  };
  // Those the route passes, in order.
  std::vector<Passed> spotsOn(const Route& route, const std::vector<double>& pointAtM) const;
  size_t spotCount() const;

  // The spots are nine tenths of the text, and reading it takes a while. So they are written once as a file that is used where it lies
  // on the disk (only the few pages around the car are ever read), and from then on parse() is given the rest alone.
  // `stamp` says what they were made from: a file with another one is not used.
  bool writeSpots(const std::string& path, uint64_t stamp) const;
  bool useSpots(const std::string& path, uint64_t stamp);

  // The turn lanes (as in OpenStreetMap's turn:lanes) facing a driver who comes
  // to `node` along the two-way road `way`; "" when not known.
  const std::string& lanesTowards(int64_t way, int64_t node) const;

  // The same for a one-way road with a bus or cycle lane: the arrows as they are for a car, a bus lane as "bus". Null when
  // the road details have it right.
  const std::string* oneWayLanes(int64_t way) const {
    const auto it = oneWay_.find(way);
    return it == oneWay_.end() ? nullptr : &it->second;
  }

  // Which of the `count` lanes of a one-way road lead into another one (OpenStreetMap's connectivity relations), from 1 on the left.
  struct Link {
    int count = 0;
    std::vector<int> lanes;
  };
  const Link* link(int64_t from, int64_t to) const {
    const auto it = links_.find(pairKey(from, to));
    return it == links_.end() ? nullptr : &it->second;
  }
  // The road sign for a road, as it stands at the end of another one (destination_sign relations): "A501" and "Ring Road (W), West End".
  struct Sign {
    std::string ref, places;
  };
  const Sign* signFor(int64_t from, int64_t to) const {
    const auto it = roadSigns_.find(pairKey(from, to));
    return it == roadSigns_.end() ? nullptr : &it->second;
  }
  size_t linkCount() const { return links_.size(); }
  size_t signCount() const { return roadSigns_.size(); }

  // Whether the signs over the lanes of a one-way road (destination:lanes) send the first `from` of its `count` lanes to other
  // places than the rest: 1 yes, -1 no, one place is over lanes of both, 0 not known.
  int signsPart(int64_t way, int count, int from) const;

  // The number of lanes of a one-way road where the map's is wrong (uk-lanes-checked.tsv, each with its source). Only while
  // the map still says `was`, and only for the last metres of the road where `lastM` is not 0.
  struct LaneCount {
    int64_t lastNode = 0;
    int was = 0, lanes = 0;
    double lastM = 0.0;
  };
  const LaneCount* checkedCount(int64_t way) const {
    const auto it = counts_.find(way);
    return it == counts_.end() ? nullptr : &it->second;
  }

  // Arrows or a lane count that a person has checked and put right (uk-lanes-reviewed.tsv).
  // Lines without a source, a date or a reviewer are not read. Used only while the map still
  // says `was`; the two-way ones are already in lanesTowards, the counts in checkedCount.
  struct Reviewed {
    std::string was, now;
  };
  const Reviewed* reviewedOneWay(int64_t way) const {
    const auto it = reviewed_.find(way);
    return it == reviewed_.end() ? nullptr : &it->second;
  }

  size_t laneRoadCount() const { return lanes_.size(); }
  size_t cameraCount() const { return cameras_.size(); }
  size_t zoneCount() const { return zones_.size(); }

 private:
  struct Lanes {
    int64_t first = 0, last = 0;
    std::string forward, backward;
  };
  std::unordered_map<int64_t, Lanes> lanes_;
  std::unordered_map<int64_t, std::string> oneWay_;
  std::unordered_map<int64_t, std::pair<int, std::vector<int>>> signs_;  // lanes, and after which of them the signs part
  // Two roads as one number; way ids have 31 bits and will do for long.
  static uint64_t pairKey(int64_t a, int64_t b) { return static_cast<uint64_t>(a) * 0x9E3779B97F4A7C15ull ^ static_cast<uint64_t>(b); }
  std::unordered_map<uint64_t, Link> links_;
  std::unordered_map<uint64_t, Sign> roadSigns_;
  std::unordered_map<int64_t, LaneCount> counts_;
  std::unordered_map<int64_t, Reviewed> reviewed_;
  std::vector<Camera> cameras_;
  std::vector<Zone> zones_;
  std::unordered_map<int64_t, std::vector<int>> cells_;  // cameras by 0.01 degree square
  struct Spots;  // sorted by square: in memory, or a file
  std::shared_ptr<const Spots> spots_;
};

// How far `p` is from the piece a-b, and where along it (0..1) the nearest point is.
double distanceToPieceM(LatLon p, LatLon a, LatLon b, double* f);

}  // namespace dm
