// warn_eval CORE WAYS TRIPS.tsv ROADSIDE.tsv,... OUT.jsonl [--take N] [--from N] [--over MPH] [--clean] [--no-drive]
//
// Drives each trip as the app would and writes down every warning, second by second, for tools/warnings/score.py to
// judge against the raw map. One JSON object a trip: the route (points, raw node and way ids), what the engine put on it
// (cameras, zones, lights, bumps, limits) and "s", one row a second:
//   t, true metres, mph, limit shown, lower limit, metres to it, metres to camera, to lights, to bump, measuring average, average
// "say": [t, true metres, text]. --over: drive that much over each limit of 20 to 70. --clean: GPS without error.
// TRIPS: id, kind, from lat, lon, to lat, lon (as dm_make_journeys writes them).

#include <cstdio>
#include <cstring>
#include <fstream>
#include <functional>
#include <random>

#include "dm/gps_filter.hpp"
#include "dm/navigator.hpp"
#include "sim.hpp"

int main(int argc, char** argv) {
  if (argc < 6) return std::fprintf(stderr, "usage: warn_eval CORE WAYS TRIPS.tsv ROADSIDE.tsv,... OUT.jsonl [--take N] [--from N] [--over MPH] [--clean] [--no-drive]\n"), 2;
  size_t take = 1000000, first = 0;
  double over = 0;
  bool clean = false, drive = true;
  for (int i = 6; i < argc; ++i) {
    if (!std::strcmp(argv[i], "--take") && i + 1 < argc) take = std::stoul(argv[++i]);
    else if (!std::strcmp(argv[i], "--from") && i + 1 < argc) first = std::stoul(argv[++i]);
    else if (!std::strcmp(argv[i], "--over") && i + 1 < argc) over = std::stod(argv[++i]);
    else if (!std::strcmp(argv[i], "--clean")) clean = true;
    else if (!std::strcmp(argv[i], "--no-drive")) drive = false;
    else return std::fprintf(stderr, "what is %s?\n", argv[i]), 2;
  }
  const auto core = dm::RoutingCore::open(argv[1]);
  const auto ways = dm::WayTagsFile::open(argv[2]);
  const dm::Roadside side = dm::Roadside::read(argv[4]);
  const auto trips = sim::readTrips(argv[3]);
  std::FILE* out = std::fopen(argv[5], "w");
  if (!out) return 2;
  int done = 0, none = 0, rerouted = 0;
  double miles = 0;
  for (size_t n = first; n < trips.size() && n < first + take; ++n) {
    const auto& trip = trips[n];
    dm::Navigator nav(*core, *ways);
    nav.setRoadside(&side);
    std::string error;
    if (!nav.start(trip.from, trip.to, std::nan(""), &error)) {
      ++none;
      continue;
    }
    const dm::Route r = nav.route();
    const dm::Guidance g = nav.guidance();
    std::fprintf(out, "{\"id\":\"%s\",\"points\":[", trip.id.c_str());
    for (size_t i = 0; i < r.points.size(); ++i) std::fprintf(out, "%s[%.6f,%.6f]", i ? "," : "", r.points[i].lat, r.points[i].lon);
    const auto list = [&](const char* name, size_t count, const std::function<void(size_t)>& one) {
      std::fprintf(out, "],\"%s\":[", name);
      for (size_t i = 0; i < count; ++i) {
        if (i) std::fputc(',', out);
        one(i);
      }
    };
    list("at", g.pointAtM.size(), [&](size_t i) { std::fprintf(out, "%.1f", g.pointAtM[i]); });
    list("nodes", r.nodeIds.size(), [&](size_t i) { std::fprintf(out, "%lld", static_cast<long long>(r.nodeIds[i])); });
    list("ways", r.ways.size(), [&](size_t i) { std::fprintf(out, "%lld", static_cast<long long>(r.ways[i])); });
    list("mph", g.pieces.size(), [&](size_t i) { std::fprintf(out, "%d", g.pieces[i].speedLimitMph); });
    list("zone", g.pieces.size(), [&](size_t i) { std::fprintf(out, "%d", g.pieces[i].averageZone ? 1 : 0); });
    list("cameras", g.camerasAtM.size(), [&](size_t i) { std::fprintf(out, "%.1f", g.camerasAtM[i]); });
    list("zones", g.averageFromM.size(), [&](size_t i) { std::fprintf(out, "%.1f", g.averageFromM[i]); });
    list("lights", g.signalsAtM.size(), [&](size_t i) { std::fprintf(out, "%.1f", g.signalsAtM[i]); });
    list("bumps", g.humpsAtM.size(), [&](size_t i) { std::fprintf(out, "%.1f", g.humpsAtM[i]); });
    list("steps", g.steps.size(), [&](size_t i) { std::fprintf(out, "%.1f", g.steps[i].atM); });
    ++done;
    miles += r.metres / 1609.344;
    if (!drive) {
      std::fputs("]}\n", out);
      continue;
    }
    const sim::Path path = sim::pathOf(r, *ways, trip.to, &side);
    std::mt19937 rng(static_cast<unsigned>(std::hash<std::string>{}(trip.id)));
    std::normal_distribution<double> n01(0, 1);
    double ex = 0, ey = 0;
    const double sigma = clean ? 0.0 : 4.0, rho = 0.92;
    dm::GpsFilter filter;
    std::string rows, say;
    char b[256];
    double m = 0;
    bool left = false;
    const double end = path.length() - 0.5;
    for (double t = 0; m < end && t < 60000; t += 1) {
      double v = path.mps(m);
      const int limit = g.pieces[path.piece(m)].speedLimitMph;
      if (over > 0 && limit >= 20) v = (limit + over) * 0.44704;
      const dm::LatLon p = path.point(m);
      ex = rho * ex + std::sqrt(1 - rho * rho) * n01(rng) * sigma;
      ey = rho * ey + std::sqrt(1 - rho * rho) * n01(rng) * sigma;
      dm::GpsFix f;
      f.t = t;
      f.pos = dm::destination(dm::destination(p, 90, ex), 0, ey);
      f.accuracyM = clean ? 2.0 : 1.5 * sigma;
      f.speedMps = std::max(0.0, v + (clean ? 0.0 : n01(rng) * 0.3));
      f.bearingDeg = v > 0.5 ? path.bearing(m) + (clean ? 0.0 : n01(rng) * 3.0) : dm::kNoValue;
      const dm::GpsEstimate e = filter.update(f);
      const dm::NavState s = nav.update(e);
      if (nav.reroutes() > 0) {
        left = true;  // the rest is no longer this route
        break;
      }
      std::snprintf(b, sizeof b, "%s[%.0f,%.1f,%.1f,%d,%d,%.0f,%.0f,%.0f,%.0f,%d,%.1f,%.1f]", rows.empty() ? "" : ",", t, m, v * 2.236936,
                    s.speedLimitMph, s.lowerLimitMph, s.lowerLimitInM, s.nextCameraM, s.nextSignalM, s.nextHumpM, s.sectionActive ? 1 : 0,
                    s.sectionMph, e.speedMps * 2.236936);
      rows += b;
      for (const std::string& x : s.say) {
        std::snprintf(b, sizeof b, "%s[%.0f,%.1f,\"", say.empty() ? "" : ",", t, m);
        say += b;
        for (char c : x) say += c == '"' ? '\'' : c;
        say += "\"]";
      }
      m += v;
    }
    rerouted += left;
    std::fprintf(out, "],\"left\":%d,\"s\":[%s],\"say\":[%s]}\n", left ? 1 : 0, rows.c_str(), say.c_str());
  }
  std::fclose(out);
  std::printf("%d trips, %.0f miles, %d with no route, %d left the route\n", done, miles, none, rerouted);
  return done ? 0 : 1;
}
