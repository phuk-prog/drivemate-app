#pragma once
// What this vehicle may not or should not drive on: limits of height, width, length and weight, bans, timed closures, narrow
// roads; and what the way costs in charging zones and tolls. From uk-rules.tsv (tools/rules/build_rules.py).
//
// The router takes it in as it does live trouble: a road that is shut to this vehicle is only used when nothing else gets there, and
// then it is said. The map does not know every sign, so nothing here is a promise that a way is open.

#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

#include "dm/guidance.hpp"
#include "dm/routing_core.hpp"

namespace dm {

struct Vehicle {
  enum Class { Car = 1, Motorbike = 2, Van = 4, Caravan = 8, Lorry = 16 };
  Class kind = Car;
  double heightM = 0, widthM = 0, lengthM = 0, weightT = 0;  // 0: not checked
  bool clean = true;       // meets the standard of the clean air zones
  bool avoidZones = false;  // rather a longer way than pay to drive in a zone
  double axleT = 0;         // the most on one axle; 0: worked out from the weight
};

// The lower of the sign and what this kind of vehicle may do there (gov.uk/speed-limits). 0 stays 0: not known.
int vehicleLimitMph(const Vehicle& v, int signMph, bool motorway, bool dual, bool scotland);

// Whether a height, width or weight limit is something for this vehicle to look out for: it does not fit, or only just. Anything else: yes.
bool spotMatters(const Roadside::Passed& p, const Vehicle& v);

// Puts them on a route: what is shown, warned about and timed from then on.
void useVehicle(const Route& route, Guidance& g, const Vehicle& v);
// Scotland and Northern Ireland, where a heavy lorry may do less. By the border as a few straight lines.
bool lowerLorryLimits(LatLon p);

// Hours in a week: "31;495-555+31;885-945" (days Mo=1 ... Su=64; minutes). Empty: always.
class Hours {
 public:
  Hours() = default;
  explicit Hours(std::string_view text);
  bool always() const { return spans_.empty(); }
  // At any time from `from` to `to`, in minutes since Monday 00:00 (`to` may run into the next week).
  bool within(int from, int to) const;

 private:
  struct Span { int from, to; };
  std::vector<Span> spans_;
};

class RoadRules {
 public:
  struct Rule {
    int64_t way = 0;
    char kind = 0;  // H W L T A X S
    float value = 0;
    int classes = 0;
    bool endsThere = false;  // not for a journey that ends there
    Hours hours;
  };
  struct Charge {
    std::string name, note;
    int lowPence = 0, highPence = 0;  // -1: there is a charge, but how much is not known
    bool banned = false;              // kept out, not charged
    double atM = 0;                   // where on the route it begins
  };
  // A limit that the route goes through all the same.
  struct Passed {
    double atM = 0;
    char kind = 0;
    float value = 0;
    bool endsThere = false;
  };

  static std::shared_ptr<RoadRules> read(std::string_view text);  // null when it is not such a file
  const std::string& mapDate() const { return mapDate_; }
  const std::string& pricesDate() const { return pricesDate_; }
  size_t size() const { return rules_.size(); }

  // Finds the roads in this map. The first time the whole map is gone through; `cache` ("" for none) keeps the outcome.
  void bind(const RoutingCore& core, const std::string& cache);
  bool boundTo(const RoutingCore& core) const { return core_ == &core; }

  // The roads to keep off, starting `from` at `minute` of the week. Null when there are none.
  std::shared_ptr<const LiveRoads> roads(const Vehicle& v, LatLon from, int minute) const;

  // What the route costs, and which limits it goes through. `minute` of the week and `day` (month * 100 + day) at the start.
  std::vector<Charge> charges(const Route& r, const Vehicle& v, int minute, int day) const;
  std::vector<Passed> passed(const Route& r, const Vehicle& v, int minute) const;

 private:
  struct Zone {
    std::string name, kind, note;
    int low[4] = {}, high[4] = {};  // car, motorbike, van, lorry
    Hours hours;
    int offFrom = 0, offTo = 0;
    std::vector<std::vector<LatLon>> rings;
    double south = 90, north = -90, west = 180, east = -180;
    bool holds(LatLon p) const;
    bool open(int day) const;
  };
  struct Toll {
    std::string name, note;
    int low[4] = {}, high[4] = {};
    Hours hours;
  };
  static bool applies(const Rule& r, const Vehicle& v);

  std::string mapDate_, pricesDate_;
  std::vector<Rule> rules_;
  std::unordered_multimap<int64_t, int32_t> ofWay_;
  std::vector<Zone> zones_;
  std::vector<Toll> tolls_;
  std::unordered_map<int64_t, int> tollOf_;
  const RoutingCore* core_ = nullptr;
  std::vector<std::pair<int32_t, int32_t>> bound_;  // a piece of road, and its rule
  std::vector<std::vector<int32_t>> gates_;         // per zone: the directed roads into it
};

// Live trouble and the vehicle's rules as one. Either may be null.
std::shared_ptr<const LiveRoads> together(std::shared_ptr<const LiveRoads> live, std::shared_ptr<const LiveRoads> rules);

}  // namespace dm
