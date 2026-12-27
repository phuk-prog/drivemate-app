// Pins speed cameras to the roads they watch, for the app's camera file.
//
//   dm_roadside_build uk.dmcore uk.dmcore.ways cameras.tsv OUT.tsv
//
// cameras.tsv comes from tools/roadside/extract.py. A camera is mapped beside
// the road, so it goes to the nearest main road within 35 m. With the start and
// end of its enforced stretch known, it is for traffic going that way only.

#include <cmath>
#include <cstdio>
#include <fstream>
#include <sstream>
#include <string>
#include <unordered_map>
#include <vector>

#include "dm/guidance.hpp"
#include "dm/roadside.hpp"
#include "dm/way_tags.hpp"

namespace {
struct Cam {
  std::string id;
  dm::LatLon at;
  int limit = 0;
  bool hasWay = false;
  dm::LatLon from, to;
  double best = 1e9;  // metres, with penalties
  dm::LatLon pinned;
  double bearing = 0;
  bool oneWay = false;
};
int64_t key(double lat, double lon) {
  return static_cast<int64_t>(std::floor(lat / 0.01)) * 1000003 + static_cast<int64_t>(std::floor(lon / 0.01));
}
}  // namespace

int main(int argc, char** argv) {
  if (argc < 5) {
    std::fprintf(stderr, "usage: dm_roadside_build CORE WAYS CAMERAS.tsv OUT.tsv\n");
    return 2;
  }
  const auto core = dm::RoutingCore::open(argv[1]);
  const auto ways = dm::WayTagsFile::open(argv[2]);
  std::ifstream in(argv[3]);
  std::ofstream out(argv[4]);
  std::vector<Cam> cams;
  std::vector<std::string> zones;
  std::string line;
  while (std::getline(in, line)) {
    std::vector<std::string> f;
    std::stringstream ss(line);
    for (std::string x; std::getline(ss, x, '\t');) f.push_back(x);
    if (f.size() >= 5 && f[0] == "C") {
      Cam c;
      c.id = f[1];
      c.at = {std::stod(f[2]), std::stod(f[3])};
      c.limit = std::stoi(f[4]);
      if (f.size() >= 9) {
        c.hasWay = true;
        c.from = {std::stod(f[5]), std::stod(f[6])};
        c.to = {std::stod(f[7]), std::stod(f[8])};
      }
      cams.push_back(c);
    } else if (f.size() >= 6 && f[0] == "Z") {
      zones.push_back("Z\t" + f[1] + "\t" + f[2] + "\t" + f[3] + "\t" + f[4] + "\t" + f[5]);
    }
  }
  std::unordered_map<int64_t, std::vector<size_t>> cells;
  for (size_t i = 0; i < cams.size(); ++i)
    for (int dy = -1; dy <= 1; ++dy)
      for (int dx = -1; dx <= 1; ++dx) {
        auto& v = cells[key(cams[i].at.lat + dy * 0.0006, cams[i].at.lon + dx * 0.0006)];
        if (v.empty() || v.back() != i) v.push_back(i);
      }
  dm::RoutingCore::SegmentInfo s;
  for (int32_t k = 0; k < core->segmentCount(); ++k) {
    if (!core->segment(k, &s)) continue;
    for (size_t i = 0; i + 1 < s.points.size(); ++i) {
      const dm::LatLon a = s.points[i], b = s.points[i + 1];
      // A long piece crosses squares: look at every one along it.
      const int hops = 1 + static_cast<int>(std::max(std::fabs(a.lat - b.lat), std::fabs(a.lon - b.lon)) / 0.005);
      int64_t last = INT64_MIN;
      for (int h = 0; h <= hops; ++h) {
        const double t = static_cast<double>(h) / hops;
        const int64_t c = key(a.lat + (b.lat - a.lat) * t, a.lon + (b.lon - a.lon) * t);
        if (c == last) continue;
        last = c;
        const auto it = cells.find(c);
        if (it == cells.end()) continue;
        for (size_t id : it->second) {
          Cam& cam = cams[id];
          double f;
          const double d = dm::distanceToPieceM(cam.at, a, b, &f);
          if (d > 35.0) continue;
          const dm::Tags* tags = ways->way(s.way);
          if (!tags) continue;
          const std::string& hw = tags->get("highway");
          double score = d;
          if (hw == "service" || hw == "living_street") score += 20;
          else if (hw == "residential" || hw == "unclassified") score += 8;
          if (hw.find("_link") != std::string::npos) score += 5;
          // The camera's own limit names the right road where two run side by side.
          const int limit = dm::speedLimitMph(*tags);
          if (cam.limit && limit && limit != cam.limit) score += 10;
          // The way the traffic goes, which on a one-way road need not be the way it is drawn.
          const double bearing = s.back && !s.along ? dm::bearingDeg(b, a) : dm::bearingDeg(a, b);
          const bool roadOneWay = s.along != s.back || tags->get("oneway") == "yes" || hw == "motorway" || tags->get("junction") == "roundabout";
          double want = bearing;
          bool only = roadOneWay;
          if (cam.hasWay) {
            const double way = dm::bearingDeg(cam.from, cam.to);
            const double off = std::fabs(std::remainder(way - bearing, 360.0));
            if (off > 50 && (roadOneWay || off < 130)) score += 15;  // not the road it watches
            else if (off >= 130) want = std::fmod(bearing + 180.0, 360.0);
            only = true;
          }
          if (score >= cam.best) continue;
          cam.best = score;
          cam.pinned = {a.lat + (b.lat - a.lat) * f, a.lon + (b.lon - a.lon) * f};
          cam.bearing = want;
          cam.oneWay = only;
        }
      }
    }
  }
  int pinned = 0;
  out << "# Speed cameras and average-speed zones, (c) OpenStreetMap contributors, ODbL 1.0. Built by dm_roadside_build.\n";
  char buf[160];
  for (const Cam& c : cams) {
    if (c.best > 1e8) continue;
    ++pinned;
    std::snprintf(buf, sizeof buf, "C\t%.6f\t%.6f\t%.0f\t%d\t%d\n", c.pinned.lat, c.pinned.lon, c.bearing, c.oneWay, c.limit);
    out << buf;
  }
  for (const auto& z : zones) out << z << "\n";
  std::printf("%zu cameras, %d pinned to a road, %zu average-speed zones\n", cams.size(), pinned, zones.size());
  return pinned ? 0 : 1;
}
