// guide_eval CORE WAYS JOURNEYS.tsv OUT.tsv
//
// Plans each journey (id, band, from lat, from lon, to lat, to lon) and writes
// its guidance, one step per line: id, at metres, type, roundabout exit, road,
// ref, towards, lanes (arrows with * on lanes to use), text, lat, lon.

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <sstream>
#include <string>

#include "dm/guidance.hpp"
#include "dm/roadside.hpp"
#include "dm/routing_core.hpp"
#include "dm/way_tags.hpp"

namespace {
const char* typeName(dm::Maneuver m) {
  switch (m) {
    case dm::Maneuver::Depart: return "depart";
    case dm::Maneuver::Continue: return "continue";
    case dm::Maneuver::SlightLeft: return "slight_left";
    case dm::Maneuver::SlightRight: return "slight_right";
    case dm::Maneuver::Left: return "left";
    case dm::Maneuver::Right: return "right";
    case dm::Maneuver::SharpLeft: return "sharp_left";
    case dm::Maneuver::SharpRight: return "sharp_right";
    case dm::Maneuver::UTurn: return "uturn";
    case dm::Maneuver::KeepLeft: return "keep_left";
    case dm::Maneuver::KeepRight: return "keep_right";
    case dm::Maneuver::Roundabout: return "roundabout";
    case dm::Maneuver::MiniRoundabout: return "mini_roundabout";
    case dm::Maneuver::ExitLeft: return "exit_left";
    case dm::Maneuver::ExitRight: return "exit_right";
    case dm::Maneuver::Join: return "join";
    case dm::Maneuver::Arrive: return "arrive";
  }
  return "?";
}
}  // namespace

int main(int argc, char** argv) {
  if (argc < 5) {
    std::fprintf(stderr, "usage: guide_eval CORE WAYS JOURNEYS.tsv OUT.tsv [ROADSIDE.tsv,...]\n");
    return 2;
  }
  auto core = dm::RoutingCore::open(argv[1]);
  auto ways = dm::WayTagsFile::open(argv[2]);
  const dm::Roadside roadside = argc > 5 ? dm::Roadside::read(argv[5]) : dm::Roadside{};
  std::ifstream in(argv[3]);
  std::ofstream out(argv[4]);
  std::string line;
  int routes = 0, steps = 0, failed = 0;
  while (std::getline(in, line)) {
    std::stringstream ss(line);
    std::string id, band, a, b, c, d;
    std::getline(ss, id, '\t');
    std::getline(ss, band, '\t');
    std::getline(ss, a, '\t');
    std::getline(ss, b, '\t');
    std::getline(ss, c, '\t');
    std::getline(ss, d, '\t');
    if (d.empty()) continue;
    const dm::LatLon to{std::stod(c), std::stod(d)};
    try {
      const auto r = core->routes({std::stod(a), std::stod(b)}, to, {}).front();
      const dm::Guidance g = dm::buildGuidance(r, *ways, to, nullptr, &roadside);
      // DM_DEBUG=id:metres prints the raw junction facts within 80 m of that point.
      if (const char* dbg = std::getenv("DM_DEBUG")) {
        const std::string want(dbg);
        const auto colon = want.find(':');
        if (want.substr(0, colon) == id) {
          const double at = std::stod(want.substr(colon + 1));
          for (size_t i = 1; i + 1 < r.points.size(); ++i) {
            if (std::fabs(g.pointAtM[i] - at) > 80) continue;
            auto desc = [&](int64_t w) {
              const dm::Tags* t = ways->way(w);
              return t ? t->get("highway") + "/" + t->get("name") + "/" + t->get("ref") + "/" + t->get("junction") : std::string("?");
            };
            const auto ch = r.choices.find(static_cast<int>(i));
            std::printf("  pt %zu @%.0f choices %d in %s out %s bearing-out %.0f\n", i, g.pointAtM[i],
                        ch == r.choices.end() ? 1 : ch->second, desc(r.ways[i - 1]).c_str(), desc(r.ways[i]).c_str(),
                        dm::bearingDeg(r.points[i], r.points[i + 1]));
            const auto ex = r.exits.find(static_cast<int>(i));
            if (ex != r.exits.end())
              for (const auto& e : ex->second) std::printf("      exit %s bearing %.0f\n", desc(e.way).c_str(), e.bearingDeg);
          }
        }
      }
      ++routes;
      for (const dm::Step& s : g.steps) {
        std::string lanes;
        for (size_t k = 0; k < s.lanes.arrows.size(); ++k)
          lanes += (k ? "|" : "") + s.lanes.arrows[k] + (s.lanes.use[k] ? "*" : "");
        out << id << '\t' << static_cast<long>(s.atM) << '\t' << typeName(s.type) << '\t' << s.roundaboutExit << '\t'
            << s.road << '\t' << s.ref << '\t' << s.towards << '\t' << lanes << '\t' << s.text << '\t'
            << r.points[s.point].lat << '\t' << r.points[s.point].lon << '\n';
        ++steps;
      }
    } catch (const dm::RoutingError& e) {
      ++failed;
      std::fprintf(stderr, "%s: %s\n", id.c_str(), e.what());
    }
  }
  std::printf("%d routes, %d steps (%.1f per route), %d failed\n", routes, steps, routes ? double(steps) / routes : 0.0,
              failed);
  return failed ? 1 : 0;
}
