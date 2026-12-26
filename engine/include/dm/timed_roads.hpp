#pragma once
// Roads that are shut to cars only at set times (school streets, bus gates, market streets), and turns that are banned
// only at set times. From uk-timed.tsv (Drivemate-map/tools/routing_core/timed_roads.py): a small file beside the routing
// core, which leaves these roads out. Without the file, or without a time to go by, they stay shut, as they always were.
//
// A road is used only when it is open for the whole of the time in which the car could be on it. The phone does not know
// the school holidays, so a school street is taken to be shut on every school-day morning of the year.

#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include "dm/geo.hpp"

namespace dm {

// The clock on the wall in the United Kingdom, whatever the phone is set to: summer time from the last Sunday of March to
// the last Sunday of October, 01:00 UTC.
struct UkTime {
  int64_t day = 0;  // since 1970-01-01
  int minute = 0;   // of that day
  static UkTime at(int64_t utcS);
};
int64_t dayOf(int year, int month, int day);  // since 1970-01-01

enum class Holiday { No, Some, All };  // Some: a bank holiday in a part of the United Kingdom only
Holiday bankHoliday(int64_t day);

// When a road is shut. Text as in uk-timed.tsv: shut spans "/" open spans.
class ShutHours {
 public:
  // What is not understood makes it shut always.
  static ShutHours read(std::string_view text);
  // Open for all of the time from one moment to the other (UTC seconds).
  bool open(int64_t fromUtc, int64_t toUtc) const;

 private:
  struct Span {
    int days = 0, from = 0, to = 0, first = 0, last = 0;  // first, last: mmdd, 0 for all year
  };
  static bool readSpans(std::string_view text, std::vector<Span>* out);
  std::vector<Span> shut_, open_;
  bool always_ = true;
};

class TimedRoads {
 public:
  struct Piece {
    int64_t way = 0;
    int dirs = 0;            // 1 along the points, 2 back
    bool endsThere = false;  // for a trip that starts or ends on it the times do not count
    int avoid = 0;           // as RouteOptions, as bits
    int32_t realMs = 0, costMs = 0;
    int hours = 0;           // into hours
    int group = 0;           // pieces that can be reached from one another
    std::vector<LatLon> points;
    std::vector<int64_t> nodes;
    std::vector<double> alongM;
    bool cutA = false, cutB = false;  // a barrier or a gate at that end: no way through it
  };
  struct Turn {
    int64_t node = 0, from = 0, to = 0;
    LatLon place;
    int hours = 0;
  };

  static std::shared_ptr<TimedRoads> read(std::string_view text);  // null when it is not such a file

  const std::vector<Piece>& pieces() const { return pieces_; }
  const std::vector<Turn>& turns() const { return turns_; }
  const std::vector<int32_t>& at(int64_t node) const;  // the pieces that start or end there
  const std::vector<int32_t>& group(int g) const { return groups_[static_cast<size_t>(g)]; }
  int groups() const { return static_cast<int>(groups_.size()); }
  const ShutHours& hours(int h) const { return hours_[static_cast<size_t>(h)]; }
  bool allowed(int64_t node, int64_t fromWay, int64_t toWay) const;  // by the rules in the file, for moves on to or off a timed road
  std::vector<int32_t> near(LatLon p, double maxM) const;            // pieces that may be that near
  bool has(int64_t way) const { return ways_.count(way) != 0; }

 private:
  int addHours(std::string_view text);
  std::vector<Piece> pieces_;
  std::vector<Turn> turns_;
  std::vector<ShutHours> hours_;
  std::unordered_map<std::string, int> hoursOf_;
  std::unordered_map<int64_t, std::vector<int32_t>> at_;
  std::vector<std::vector<int32_t>> groups_;
  std::unordered_set<int64_t> ways_;
  struct Rule { int64_t node, to; bool only; };
  std::unordered_map<int64_t, std::vector<Rule>> rules_;  // by the road they start from
  std::unordered_map<int64_t, std::vector<int32_t>> cells_;
};

// Where a route goes over one of them: from point to point, and what it is by.
struct TimedStretch {
  int fromPoint = 0, toPoint = 0;  // the same for a turn
  int hours = 0;
  bool free = false;  // the trip starts or ends there, and may
};

}  // namespace dm
