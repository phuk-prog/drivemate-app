#include "dm/route_summary.hpp"
#include "dm/guidance.hpp"
#include "dm/trip_time.hpp"

#include <algorithm>
#include <map>

namespace dm {

RouteSummary summarizeRoute(const Route& r, const TagSource& tags, const TripConditions& conditions, const Vehicle& vehicle, const Roadside* roadside) {
  RouteSummary s;
  s.metres = r.metres;
  s.seconds = s.quietSeconds = r.seconds;
  if (r.points.size() >= 2 && r.nodeIds.size() == r.points.size() && r.elapsedS.size() == r.points.size()) {
    auto g = buildGuidance(r, tags, r.points.back(), nullptr, roadside);
    useVehicle(r, g, vehicle);
    s.seconds = driveTiming(r, g, conditions).back();
    s.quietSeconds = driveTiming(r, g, {kQuietRoads, conditions.pace}).back();
    if (g.steps.size() >= 3 && g.steps[1].atM <= 30.0) s.firstAction = g.steps[1].text;
    s.cameras = static_cast<int>(g.camerasAtM.size());
    s.humps = static_cast<int>(g.humpsAtM.size());
    for (const Step& t : g.steps) {
      if (t.type == Maneuver::UTurn) ++s.hard;
      if ((t.type != Maneuver::Right && t.type != Maneuver::SharpRight) || t.atLights) continue;
      const auto main = [&](int i) { return i >= 0 && i < static_cast<int>(g.pieces.size()) && g.pieces[static_cast<size_t>(i)].kind != RoadKind::Minor; };
      s.hard += main(t.point - 1) || main(t.point);
    }
    // One big junction has several sets, one after the other: a driver counts it once.
    double last = -1e9;
    for (const double at : g.signalsAtM) {
      s.lights += at - last > 50.0;
      last = at;
    }
  }
  struct Use {
    double metres = 0;
    size_t first = 0;
  };
  std::map<std::string, Use> byRoad;
  for (size_t i = 0; i < r.ways.size() && i + 1 < r.points.size(); ++i) {
    const double m = distanceM(r.points[i], r.points[i + 1]);
    const Tags* t = tags.way(r.ways[i]);
    if (!t) continue;
    const std::string& hw = t->get("highway");
    if (hw == "motorway" || hw == "motorway_link") s.motorwayM += m;
    if (t->get("toll") == "yes") s.toll = true;
    if (t->get("route") == "ferry") s.ferry = true;
    // Road numbers first ("A38;A4" -> "A38"); a name for unnumbered roads.
    std::string key = t->get("ref");
    if (const auto semi = key.find(';'); semi != std::string::npos) key.resize(semi);
    if (key.empty()) key = t->get("name");
    if (key.empty()) continue;
    auto [it, fresh] = byRoad.try_emplace(key);
    if (fresh) it->second.first = i;
    it->second.metres += m;
  }
  std::vector<std::pair<std::string, Use>> roads(byRoad.begin(), byRoad.end());
  std::sort(roads.begin(), roads.end(), [](const auto& a, const auto& b) { return a.second.metres > b.second.metres; });
  if (roads.size() > 2) roads.resize(2);
  std::sort(roads.begin(), roads.end(), [](const auto& a, const auto& b) { return a.second.first < b.second.first; });
  for (const auto& [k, u] : roads) s.via.push_back(k);
  return s;
}

}  // namespace dm
