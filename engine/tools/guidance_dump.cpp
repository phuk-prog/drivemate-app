// guidance_dump CORE WAYS JOURNEYS.tsv ROADSIDE.tsv,... OUT.jsonl
//
// A seventh column in JOURNEYS is the way the car points (degrees), as for a new route on the move.
//
// Everything DriveMate would show and say on each journey, one JSON object a line, with the road's own
// geometry and junctions, for tools/check/turns_check.py (the same roads in OpenStreetMap itself).

#include <cmath>
#include <cstdio>
#include <fstream>
#include <sstream>
#include <string>

#include "dm/guidance.hpp"
#include "dm/roadside.hpp"
#include "dm/routing_core.hpp"
#include "dm/way_tags.hpp"

namespace {
std::string quoted(const std::string& s) {
  std::string o = "\"";
  for (char c : s) {
    if (c == '"' || c == '\\') o += '\\';
    if (static_cast<unsigned char>(c) >= 0x20) o += c;
  }
  return o + "\"";
}
}  // namespace

int main(int argc, char** argv) {
  if (argc < 6) return std::fprintf(stderr, "usage: guidance_dump CORE WAYS JOURNEYS.tsv ROADSIDE.tsv,... OUT.jsonl\n"), 2;
  auto core = dm::RoutingCore::open(argv[1]);
  auto ways = dm::WayTagsFile::open(argv[2]);
  const dm::Roadside roadside = dm::Roadside::read(argv[4]);
  std::ifstream in(argv[3]);
  std::ofstream out(argv[5]);
  std::string line;
  int routes = 0, failed = 0;
  while (std::getline(in, line)) {
    std::stringstream ss(line);
    std::string id, band, a, b, c, d, heading;
    for (std::string* s : {&id, &band, &a, &b, &c, &d, &heading}) std::getline(ss, *s, '\t');
    if (d.empty()) continue;
    const dm::LatLon to{std::stod(c), std::stod(d)};
    try {
      dm::RouteOptions o;
      if (!heading.empty()) o.headingDeg = std::stod(heading);
      const auto r = core->routes({std::stod(a), std::stod(b)}, to, o).front();
      const dm::Guidance g = dm::buildGuidance(r, *ways, to, nullptr, &roadside);
      char num[96];
      const auto writeLanes = [&](const dm::LaneHint& h) {
        for (size_t j = 0; j < h.arrows.size(); ++j)
          out << (j ? "," : "") << quoted(h.arrows[j] + (h.use[j] ? (h.best.empty() || h.best[j] ? "**" : "*") : ""));
      };
      // The lanes as they open on the way up: where from, then the lanes.
      const auto writeStages = [&](const std::vector<dm::LaneStage>& v) {
        for (size_t k = 0; k < v.size(); ++k) {
          out << (k ? "," : "") << "[" << v[k].fromM << ",[";
          writeLanes(v[k].lanes);
          out << "]]";
        }
      };
      out << "{\"id\":" << quoted(id) << ",\"points\":[";
      for (size_t i = 0; i < r.points.size(); ++i) {
        std::snprintf(num, sizeof num, "%s[%.6f,%.6f]", i ? "," : "", r.points[i].lat, r.points[i].lon);
        out << num;
      }
      out << "],\"at\":[";
      for (size_t i = 0; i < g.pointAtM.size(); ++i) std::snprintf(num, sizeof num, "%s%.1f", i ? "," : "", g.pointAtM[i]), out << num;
      out << "],\"ways\":[";
      for (size_t i = 0; i < r.ways.size(); ++i) out << (i ? "," : "") << r.ways[i];
      out << "],\"roads\":[";
      // Per piece, only where the road changes: [piece, class, name, ref, mph, one way, lanes tag]
      bool first = true;
      for (size_t i = 0; i < r.ways.size(); ++i) {
        if (i && r.ways[i] == r.ways[i - 1]) continue;
        const dm::Tags& t = *ways->way(r.ways[i]);
        std::string lanes = t.get("turn:lanes");
        if (lanes.empty()) lanes = roadside.lanesTowards(r.ways[i], r.nodeIds[i + 1]);
        out << (first ? "" : ",") << "[" << i << "," << quoted(t.get("highway")) << "," << quoted(t.get("name")) << "," << quoted(t.get("ref")) << ","
            << g.pieces[i].speedLimitMph << "," << (g.pieces[i].oneWay ? 1 : 0) << "," << quoted(lanes) << "," << quoted(t.get("junction")) << "," << quoted(t.get("lanes")) << "]";
        first = false;
      }
      out << "],\"junctions\":{";
      first = true;
      for (size_t i = 1; i + 1 < r.points.size(); ++i) {
        const auto e = r.exits.find(static_cast<int>(i));
        const auto n = r.choices.find(static_cast<int>(i));
        if (e == r.exits.end() || e->second.empty()) continue;
        out << (first ? "" : ",") << "\"" << i << "\":[" << (n == r.choices.end() ? 1 : n->second);
        for (const auto& x : e->second) {
          const dm::Tags* t = ways->way(x.way);
          std::snprintf(num, sizeof num, ",[%.0f,", x.bearingDeg);
          out << num << quoted(t ? t->get("highway") : "") << "," << quoted(t ? t->get("name") : "") << "," << quoted(t ? t->get("ref") : "") << "]";
        }
        out << "]";
        first = false;
      }
      out << "},\"steps\":[";
      for (size_t k = 0; k < g.steps.size(); ++k) {
        const dm::Step& s = g.steps[k];
        out << (k ? "," : "") << "{\"type\":" << static_cast<int>(s.type) << ",\"point\":" << s.point << ",\"at\":" << s.atM << ",\"leave\":" << s.leaveAtM
            << ",\"turn\":" << s.turnDeg << ",\"exit\":" << s.roundaboutExit << ",\"road\":" << quoted(s.road) << ",\"ref\":" << quoted(s.ref)
            << ",\"towards\":" << quoted(s.towards) << ",\"text\":" << quoted(s.text) << ",\"lanes\":[";
        writeLanes(s.lanes);
        out << "],\"usual\":" << (s.lanes.usual ? 1 : 0) << ",\"stages\":[";
        writeStages(s.stages);
        out << "],\"branches\":[";
        for (size_t j = 0; j < s.branches.size(); ++j) std::snprintf(num, sizeof num, "%s%.0f", j ? "," : "", s.branches[j]), out << num;
        out << "]}";
      }
      out << "],\"passes\":[";
      for (size_t k = 0; k < g.passes.size(); ++k) {
        const dm::LanePass& p = g.passes[k];
        out << (k ? "," : "") << "{\"at\":" << p.atM << ",\"point\":" << p.point << ",\"ring\":" << p.ring << ",\"say\":" << (p.say ? 1 : 0) << ",\"road\":" << quoted(p.road) << ",\"lanes\":[";
        writeLanes(p.lanes);
        out << "],\"stages\":[";
        writeStages(p.stages);
        out << "]}";
      }
      out << "]}\n";
      ++routes;
    } catch (const dm::RoutingError& e) {
      ++failed;
      std::fprintf(stderr, "%s: %s\n", id.c_str(), e.what());
    }
  }
  std::printf("%d routes, %d failed\n", routes, failed);
  return 0;
}
