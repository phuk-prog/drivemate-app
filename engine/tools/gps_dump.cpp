// gps_dump CORE WAYS TRACE_DIR ROUTES.tsv OUT.tsv
//
// Where DriveMate puts the car at each fix of the recorded drives, live: it never sees a later fix. For
// tools/guidance/gps_race.py, which holds it against other engines. OUT.tsv: drive, t, lat, lon, true lat, true lon, fix (0/1).

#include <cmath>
#include <cstdio>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

#include "dm/gps_filter.hpp"
#include "dm/navigator.hpp"

int main(int argc, char** argv) {
  if (argc < 6) return std::fprintf(stderr, "usage: gps_dump CORE WAYS TRACE_DIR ROUTES.tsv OUT.tsv\n"), 2;
  const auto core = dm::RoutingCore::open(argv[1]);
  const auto ways = dm::WayTagsFile::open(argv[2]);
  std::ifstream routes(argv[4]);
  std::ofstream out(argv[5]);
  std::string line;
  while (std::getline(routes, line)) {
    std::stringstream ss(line);
    std::string id;
    double a, b, c, d;
    if (!(ss >> id >> a >> b >> c >> d)) continue;
    for (const char* v : {"clean", "wrong1", "wrong2"}) {
      std::ifstream in(std::string(argv[3]) + "/" + id + "-" + v + ".csv");
      std::string row;
      std::getline(in, row);  // t,lat,lon,acc,speed,bearing,fix,true_lat,true_lon,tunnel
      dm::GpsFilter filter;
      dm::Navigator nav(*core, *ways);
      bool started = false;
      while (std::getline(in, row)) {
        std::vector<std::string> x;
        std::stringstream rs(row);
        for (std::string f; std::getline(rs, f, ',');) x.push_back(f);
        if (x.size() < 9) continue;
        const double t = std::stod(x[0]);
        const bool fix = x[6] == "1";
        if (!fix && !started) continue;
        dm::GpsEstimate e;
        if (fix) {
          dm::GpsFix f;
          f.t = t;
          f.pos = {std::stod(x[1]), std::stod(x[2])};
          f.accuracyM = std::stod(x[3]);
          if (!x[4].empty()) f.speedMps = std::stod(x[4]);
          if (!x[5].empty()) f.bearingDeg = std::stod(x[5]);
          e = filter.update(f);
        } else {
          e = filter.predict(t);
        }
        if (!started) {
          std::string err;
          if (!(started = nav.start(e.pos, {c, d}, std::nan(""), &err))) break;
        }
        const dm::NavState s = nav.update(e);
        const dm::LatLon p = s.match.onRoute ? s.match.snapped : e.pos;
        char o[200];
        std::snprintf(o, sizeof o, "%s-%s\t%.0f\t%.7f\t%.7f\t%s\t%s\t%d\n", id.c_str(), v, t, p.lat, p.lon, x[7].c_str(), x[8].c_str(), fix);
        out << o;
      }
    }
  }
  return 0;
}
