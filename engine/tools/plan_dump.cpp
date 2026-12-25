// plan_dump CORE WAYS plan ASKS.tsv OUT.jsonl
// plan_dump CORE WAYS hold LINES.tsv OUT.jsonl
//
// For tools/routing/route_check.py, which scores the answers.
// "plan" asks for routes exactly as the app's preview does (jni_bridge.cpp, nativePlan): up to three, put in order by the
//   time they really take, or one route through a stop. ASKS.tsv lines: id, kind, from lat, lon, to lat, lon, then what
//   may be left empty: the way the car faces, avoid (1 motorways, 2 tolls, 4 ferries, 8 unpaved), stop lat, stop lon.
//   Of the routes, "first" marks the one the router itself likes best (the one a new route on the move takes).
// "hold" times somebody else's route by DriveMate's own clock: it is planned again in short hops between places on that
//   line, each with the line's own direction. "m" against the line's own length says whether it kept to the road; "runs" is each road on it.
//   LINES.tsv lines: id, then "lat,lon lat,lon ...".

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <ctime>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

#include "dm/guidance.hpp"
#include "dm/route_summary.hpp"
#include "dm/routing_core.hpp"
#include "dm/trip_time.hpp"
#include "dm/way_tags.hpp"

namespace {

constexpr double kHopM = 400.0;
const dm::TripConditions kQuiet{dm::kQuietRoads, 1.0};
const dm::TripConditions kDay{dm::typicalBusyness(1, 11.0), 1.0};  // a Tuesday at 11

double cpuMs() {
  timespec t{};
  clock_gettime(CLOCK_PROCESS_CPUTIME_ID, &t);
  return 1000.0 * static_cast<double>(t.tv_sec) + static_cast<double>(t.tv_nsec) / 1e6;
}

std::string quoted(const std::string& s) {
  std::string o = "\"";
  for (char c : s) {
    if (c == '"' || c == '\\') o += '\\';
    if (static_cast<unsigned char>(c) >= 0x20) o += c;
  }
  return o + "\"";
}

dm::Route held(const dm::RoutingCore& core, const std::vector<dm::LatLon>& line) {
  struct Place { dm::LatLon at; double heading, alongM; };
  std::vector<Place> via;
  double since = 0.0, along = 0.0, whole = 0.0;
  for (size_t i = 1; i < line.size(); ++i) whole += dm::distanceM(line[i - 1], line[i]);
  for (size_t i = 1; i < line.size(); ++i) {
    const double piece = dm::distanceM(line[i - 1], line[i]);
    since += piece;
    along += piece;
    if (via.empty() ? piece > 0.5 : (since >= kHopM && piece > 8.0 && whole - along > 60.0)) {
      const dm::LatLon at = via.empty() ? line[0] : dm::LatLon{(line[i - 1].lat + line[i].lat) / 2, (line[i - 1].lon + line[i].lon) / 2};
      via.push_back({at, dm::bearingDeg(line[i - 1], line[i]), via.empty() ? 0.0 : along - piece / 2});
      since = piece / 2;
    }
  }
  via.push_back({line.back(), 0.0, whole});
  auto hop = [&](size_t i, size_t j, bool* ok) {
    dm::RouteOptions o;
    o.headingDeg = via[i].heading;
    dm::Route r = core.routes(via[i].at, via[j].at, o).front();
    const double want = via[j].alongM - via[i].alongM;
    *ok = std::fabs(r.metres - want) < 25.0 + 0.02 * want;
    return r;
  };
  // A place where two roads lie on top of each other can put a hop on the wrong one: then it is left out.
  dm::Route all;
  for (size_t i = 0; i + 1 < via.size();) {
    dm::Route best;
    size_t to = i + 1;
    for (size_t j = i + 1; j < via.size() && j <= i + 8; ++j) {
      bool ok = false, on = true;
      dm::Route r = hop(i, j, &ok);
      if (ok && j + 1 < via.size()) hop(j, j + 1, &on);
      if (j == i + 1 || (ok && on)) best = std::move(r), to = j;
      if (ok && on) break;
    }
    all = i ? dm::joinRoutes(all, best) : best;
    i = to;
  }
  return all;
}

}  // namespace

int main(int argc, char** argv) {
  if (argc < 6) return std::fprintf(stderr, "usage: see the top of plan_dump.cpp\n"), 2;
  const auto core = dm::RoutingCore::open(argv[1]);
  const auto ways = dm::WayTagsFile::open(argv[2]);
  const bool hold = std::string(argv[3]) == "hold";
  std::ifstream in(argv[4]);
  std::ofstream out(argv[5]);
  out.precision(9);
  std::string line;
  while (std::getline(in, line)) {
    std::string f[10];
    std::stringstream ss(line);
    for (auto& x : f) std::getline(ss, x, '\t');
    if (f[0].empty() || f[0][0] == '#') continue;
    out << "{\"id\":" << quoted(f[0]);
    try {
      if (hold) {
        std::vector<dm::LatLon> pts;
        std::stringstream p(f[1]);
        double a, b;
        char comma;
        while (p >> a >> comma >> b) pts.push_back({a, b});
        const dm::Route r = held(*core, pts);
        const dm::Guidance g = dm::buildGuidance(r, *ways, pts.back());
        const auto day = dm::driveTiming(r, g, kDay);
        out << ",\"m\":" << r.metres << ",\"router\":" << r.seconds << ",\"quiet\":" << dm::driveTiming(r, g, kQuiet).back() << ",\"day\":" << day.back() << ",\"runs\":[";
        // Each road along it: way, where it begins, metres, router's seconds, seconds on a Tuesday at 11.
        for (size_t i = 0, j = 0; i < r.ways.size(); i = j) {
          while (j < r.ways.size() && r.ways[j] == r.ways[i]) ++j;
          char b[160];
          std::snprintf(b, sizeof b, "%s[%lld,%.5f,%.5f,%.0f,%.1f,%.1f]", i ? "," : "", static_cast<long long>(r.ways[i]), r.points[i].lat, r.points[i].lon,
                        g.pointAtM[j] - g.pointAtM[i], r.elapsedS[j] - r.elapsedS[i], day[j] - day[i]);
          out << b;
        }
        out << "]}\n";
        continue;
      }
      const dm::LatLon from{std::stod(f[2]), std::stod(f[3])}, to{std::stod(f[4]), std::stod(f[5])};
      const int avoid = f[7].empty() ? 0 : std::stoi(f[7]);
      dm::RouteOptions o;
      o.avoidMotorways = avoid & 1, o.avoidTolls = avoid & 2, o.avoidFerries = avoid & 4, o.avoidUnpaved = avoid & 8;
      if (!f[6].empty()) o.headingDeg = std::stod(f[6]);
      const auto clock = std::chrono::steady_clock::now();
      const double cpu = cpuMs();
      std::vector<dm::Route> routes;
      size_t join = 0;
      if (f[8].empty()) {
        o.wanted = 3;
        routes = core->routes(from, to, o);
      } else {
        const dm::LatLon stop{std::stod(f[8]), std::stod(f[9])};
        const dm::Route first = core->routes(from, stop, o).front();
        o.headingDeg = std::nan("");
        join = first.points.size() - 1;
        routes = {dm::joinRoutes(first, core->routes(stop, to, o).front())};
      }
      const double routed = cpuMs() - cpu;
      std::vector<std::pair<dm::RouteSummary, size_t>> all;
      for (size_t i = 0; i < routes.size(); ++i) all.push_back({dm::summarizeRoute(routes[i], *ways, kDay), i});
      std::stable_sort(all.begin(), all.end(), [](const auto& a, const auto& b) { return a.first.seconds < b.first.seconds; });
      const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - clock).count();
      out << ",\"ms\":" << ms << ",\"cpu\":" << cpuMs() - cpu << ",\"search\":" << routed << ",\"join\":" << join << ",\"routes\":[";
      for (size_t k = 0; k < all.size(); ++k) {
        const auto& [s, i] = all[k];
        const dm::Route& r = routes[i];
        out << (k ? "," : "") << "{\"first\":" << (i == 0) << ",\"m\":" << r.metres << ",\"router\":" << r.seconds << ",\"quiet\":" << s.quietSeconds
            << ",\"day\":" << s.seconds << ",\"toll\":" << s.toll << ",\"ferry\":" << s.ferry << ",\"motorway\":" << s.motorwayM
            << ",\"startShort\":" << r.startShortM << ",\"endShort\":" << r.endShortM << ",\"points\":[";
        char b[48];
        for (size_t j = 0; j < r.points.size(); ++j) std::snprintf(b, sizeof b, "%s[%.6f,%.6f]", j ? "," : "", r.points[j].lat, r.points[j].lon), out << b;
        out << "],\"nodes\":[";
        for (size_t j = 0; j < r.nodeIds.size(); ++j) out << (j ? "," : "") << r.nodeIds[j];
        out << "],\"ways\":[";
        for (size_t j = 0; j < r.ways.size(); ++j) out << (j ? "," : "") << r.ways[j];
        out << "]}";
      }
      out << "]}\n";
    } catch (const std::exception& e) {
      out << ",\"error\":" << quoted(e.what()) << "}\n";
    }
  }
  return 0;
}
