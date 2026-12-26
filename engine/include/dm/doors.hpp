#pragma once
// Ways in at large places, where OpenStreetMap has them (uk-doors.tsv, Drivemate-map/tools/routing_core/doors.py): the main door of a
// hospital, or its car park's entrance, instead of the middle of its grounds. A place that is not in the file is left as it is.

#include <memory>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

#include "dm/geo.hpp"

namespace dm {

struct Door {
  enum Kind : char { Main = 'm', Public = 'd', Cars = 'c' };
  LatLon pos;
  Kind kind = Public;
};

class Doors {
 public:
  static std::shared_ptr<const Doors> parse(const std::string& text);
  // The ways in of the place of this name whose middle is near `at`; empty when it is not known. The best first.
  std::vector<Door> of(std::string_view name, LatLon at) const;
  size_t size() const { return places_.size(); }

 private:
  struct Place {
    LatLon middle;
    std::string name;  // folded
    std::vector<Door> doors;
  };
  std::vector<Place> places_;
  std::unordered_map<int64_t, std::vector<uint32_t>> cells_;
};

}  // namespace dm
