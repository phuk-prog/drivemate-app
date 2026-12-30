#include "dm/turn_count.hpp"

#include <algorithm>
#include <cmath>

namespace dm {
namespace {

constexpr double kBackM = 420.0;      // how far before a turn the openings are counted
constexpr double kExitsBackM = 2400.0;
constexpr double kOneM = 15.0;        // two openings as near as this look like one: a side road with an island in its mouth

double turned(double a) { return std::remainder(a, 360.0); }
bool isLinkWay(const Tags* t) {
  if (!t) return false;
  const std::string& h = t->get("highway");
  return h.size() > 5 && h.compare(h.size() - 5, 5, "_link") == 0;
}

// The way on from point i of the route, over the same few metres as a side road's own.
double wayOn(const Route& r, size_t i) {
  LatLon out = r.points[i];
  double gone = 0;
  for (size_t k = i + 1; k < r.points.size() && gone < 12.0; ++k) {
    gone += distanceM(out, r.points[k]);
    out = r.points[k];
  }
  return bearingDeg(r.points[i], out);
}

void openingsBefore(const RoutingCore& core, const TagSource& tags, const Route& route, const Guidance& g, Step& s, double fromM) {
  const bool left = s.type == Maneuver::Left || s.type == Maneuver::SharpLeft || s.type == Maneuver::SlightLeft;
  const auto turn = static_cast<size_t>(s.point);
  size_t first = turn;
  while (first > 1 && g.pointAtM[first - 1] > fromM) --first;
  if (first < 1 || turn + 1 >= route.points.size()) return;
  // Over a dual carriageway the roads on the far side are no openings for this one.
  if (!left && g.pieces[turn - 1].oneWay) return;
  const std::vector<LatLon> line(route.points.begin() + static_cast<long>(first), route.points.begin() + static_cast<long>(turn) + 1);
  std::vector<Opening> all;
  bool doubt = false;
  for (const int32_t piece : core.piecesNear(line)) {
    RoutingCore::SegmentInfo info;
    if (!core.segment(piece, &info) || info.points.size() < 2) continue;
    for (const bool front : {true, false}) {
      const LatLon mouth = front ? info.points.front() : info.points.back();
      for (size_t i = first; i <= turn; ++i) {
        if (std::fabs(mouth.lat - route.points[i].lat) > 0.00001 || std::fabs(mouth.lon - route.points[i].lon) > 0.00002) continue;
        // Its direction over the first few metres, against the way in and the way on.
        LatLon out = mouth;
        double gone = 0;
        for (size_t k = 1; k < info.points.size() && gone < 12.0; ++k) {
          const LatLon p = front ? info.points[k] : info.points[info.points.size() - 1 - k];
          gone += distanceM(out, p);
          out = p;
        }
        const double way = bearingDeg(mouth, out);
        const double in = bearingDeg(route.points[i - 1], route.points[i]), on = wayOn(route, i);
        const double fromIn = turned(way - in), fromOn = turned(way - on);
        if (std::fabs(fromOn) < (info.way == route.ways[i] ? 40.0 : 12.0) || std::fabs(fromIn) > 168.0) continue;  // the route itself, or the way it came
        if (fromIn * fromOn < 0 && std::fabs(turned(on - in)) > 25.0 && i != turn) {
          doubt = true;  // on a corner of the road: which side is that?
          continue;
        }
        if ((fromIn < 0) != left || std::fabs(fromIn) < 25.0) continue;
        if (i == turn) {
          doubt = true;  // a second road to the same side at the turn itself
          continue;
        }
        const Tags* t = tags.way(info.way);
        const std::string kind = t ? t->get("highway") : "";
        const std::string service = t ? t->get("service") : "";
        if (service == "driveway" || service == "parking_aisle") continue;  // nobody counts these
        const bool open = front ? info.along : info.back;
        all.push_back({g.pointAtM[i], open && !kind.empty() && kind != "service" && kind != "track" && !isLinkWay(t)});
      }
    }
  }
  if (doubt) return;
  std::sort(all.begin(), all.end(), [](const Opening& a, const Opening& b) { return a.atM < b.atM; });
  for (const Opening& o : all) {
    if (s.atM - o.atM < kOneM) {
      s.openings.clear();
      return;  // the turn and this one look like one
    }
    if (!s.openings.empty() && o.atM - s.openings.back().atM < kOneM) s.openings.back().sure = s.openings.back().sure || o.sure;
    else s.openings.push_back(o);
  }
  s.countable = true;
}

}  // namespace

void countTurns(const RoutingCore& core, const TagSource& tags, const Route& route, Guidance& g) {
  double done = 0;  // where the instruction before was done
  for (Step& s : g.steps) {
    const double from = done;
    done = std::max(s.atM, s.leaveAtM);
    if (s.point < 1 || static_cast<size_t>(s.point) >= g.pieces.size()) continue;
    if (s.type == Maneuver::Left || s.type == Maneuver::Right || s.type == Maneuver::SharpLeft || s.type == Maneuver::SharpRight || s.type == Maneuver::SlightLeft || s.type == Maneuver::SlightRight) {
      if (std::fabs(s.turnDeg) >= 25.0) openingsBefore(core, tags, route, g, s, std::max(from, s.atM - kBackM));
    } else if (s.type == Maneuver::ExitLeft) {
      for (int i = s.point - 1; i > 0; --i) {
        const double at = g.pointAtM[static_cast<size_t>(i)];
        if (at < std::max(from, s.atM - kExitsBackM)) break;
        const auto e = route.exits.find(i);
        if (e == route.exits.end()) continue;
        const double in = bearingDeg(route.points[static_cast<size_t>(i) - 1], route.points[static_cast<size_t>(i)]);
        const bool slip = std::any_of(e->second.begin(), e->second.end(), [&](const RouteExit& x) { return isLinkWay(tags.way(x.way)) && turned(x.bearingDeg - in) < 0; });
        if (slip && s.atM - at > 60.0) s.openings.insert(s.openings.begin(), {at, true});
      }
      s.countable = true;
    }
  }
}

std::string withCount(const Step& s, const std::string& words, double fromM, double clearM) {
  if (!s.countable) return words;
  int ahead = 0;
  for (const Opening& o : s.openings) {
    if (o.atM < fromM - 10.0) continue;                 // well behind
    if (o.atM < fromM + clearM || !o.sure) return words;  // beside the car, or one that not everybody would count
    ++ahead;
  }
  if (s.type == Maneuver::ExitLeft) return ahead == 1 ? words + ", not the one before it" : words;
  if (ahead < 1 || ahead > 2 || s.atM - fromM > kBackM - 10.0) return words;
  const std::string side = s.type == Maneuver::Left ? "left" : "right", plain = "Turn " + side;
  if (words.rfind(plain, 0) != 0 || words.compare(plain.size(), 6, " again") == 0) return words;
  return std::string("Take the ") + (ahead == 1 ? "second " : "third ") + side + words.substr(plain.size());
}

}  // namespace dm
