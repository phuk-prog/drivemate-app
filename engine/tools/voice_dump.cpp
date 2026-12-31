// voice_dump CORE WAYS JOURNEYS.tsv ROADSIDE.tsv,... OUT.jsonl [--max-km K] [--size N] [--gps METRES]
//
// What a driver hears, and when: each route is driven once at people's pace with a phone's GPS error (default 4 m), and every
// spoken line is written with the car's true place and speed. One JSON object a journey, for tools/check/voice_check.py.
// --size N takes N journeys spread evenly over the file.

#include <cstdio>
#include <cstdlib>

#include "dm/gps_filter.hpp"
#include "dm/navigator.hpp"
#include "sim.hpp"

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
  if (argc < 6) return std::fprintf(stderr, "usage: see the top of voice_dump.cpp\n"), 2;
  const auto core = dm::RoutingCore::open(argv[1]);
  const auto ways = dm::WayTagsFile::open(argv[2]);
  const dm::Roadside side = dm::Roadside::read(argv[4]);
  std::ofstream out(argv[5]);
  double maxKm = 1e9, gps = 4;
  size_t size = 1000000;
  for (int i = 6; i + 1 < argc; i += 2) {
    if (std::string(argv[i]) == "--max-km") maxKm = std::stod(argv[i + 1]);
    if (std::string(argv[i]) == "--size") size = std::stoul(argv[i + 1]);
    if (std::string(argv[i]) == "--gps") gps = std::stod(argv[i + 1]);
  }
  std::vector<sim::Trip> trips = sim::readTrips(argv[3]);
  std::erase_if(trips, [&](const sim::Trip& t) { return dm::distanceM(t.from, t.to) > maxKm * 1000; });
  if (size < trips.size()) {
    std::vector<sim::Trip> some;
    for (size_t k = 0; k < size; ++k) some.push_back(trips[k * trips.size() / size]);
    trips = some;
  }
  int n = 0;
  for (const sim::Trip& trip : trips) {
    dm::Navigator nav(*core, *ways);
    nav.setRoadside(&side);
    if (getenv("LEAD")) nav.setSpeech(atof(getenv("LEAD")), true);
    if (getenv("MORE")) nav.setMore(atof(getenv("MORE")));
    if (getenv("SOUND")) nav.setTurnSound(atof(getenv("SOUND")));
    std::string err;
    if (!nav.start(trip.from, trip.to, std::nan(""), &err)) {
      std::fprintf(stderr, "%s: %s\n", trip.id.c_str(), err.c_str());
      continue;
    }
    if (getenv("KNOWN")) { std::unordered_set<int64_t> k; for (int i = 0; i < 400; ++i) if (nav.turnKey(i)) k.insert(nav.turnKey(i)); nav.setKnownTurns(k); }
    const dm::Route route = nav.route();
    const dm::Guidance g = nav.guidance();
    const sim::Path path = sim::pathOf(route, *ways, trip.to, &side);
    std::vector<double> reach(g.steps.size(), -1), leave(g.steps.size(), -1), pace(g.steps.size(), 0);
    std::string says;
    std::mt19937 rng(7);
    std::normal_distribution<double> n01(0, 1);
    dm::GpsFilter filter;
    double along = 0, v = 0, ex = 0, ey = 0;
    int reroutes = 0;
    bool arrived = false;
    double reroutedAt = -1;
    char num[200];
    for (int tick = 0, still = 0; tick < 600000 && still < 15 && !arrived; ++tick) {
      const double t = tick * 0.1, toEnd = path.length() - along;
      const double target = std::min(path.mps(along + v / 2), std::sqrt(2 * 2.0 * std::max(0.0, toEnd)));
      v = toEnd < 1 ? 0 : std::max(0.3, v + std::clamp(target - v, -0.3, 0.18));
      along = std::min(path.length(), along + v * 0.1);
      for (size_t k = 0; k < g.steps.size(); ++k) {
        if (reach[k] < 0 && along >= g.steps[k].atM) reach[k] = t, pace[k] = v;
        if (leave[k] < 0 && along >= std::max(g.steps[k].atM, g.steps[k].leaveAtM)) leave[k] = t;
      }
      if (tick % 10) continue;
      still += toEnd < 1;
      const double heading = path.bearing(along);
      ex = 0.95 * ex + 0.31 * gps * n01(rng);
      ey = 0.95 * ey + 0.31 * gps * n01(rng);
      dm::GpsFix f;
      f.t = t;
      f.pos = dm::destination(dm::destination(path.point(along), 90, ex), 0, ey);
      f.accuracyM = 1.5 * gps;
      f.speedMps = std::max(0.0, v + 0.2 * n01(rng));
      f.bearingDeg = v > 0.5 ? std::fmod(heading + 3 * n01(rng) + 360, 360) : dm::kNoValue;
      const dm::NavState s = nav.update(filter.update(f));
      if (s.rerouted) {
        ++reroutes;
        if (reroutedAt < 0) reroutedAt = along;
      }
      arrived = s.arrived;
      const dm::LatLon p = path.point(along);
      for (const std::string& x : s.say) {
        std::snprintf(num, sizeof num, "%s{\"t\":%.1f,\"along\":%.1f,\"v\":%.1f,\"step\":%d,\"to\":%.1f,\"mph\":%d,\"fast\":%d,\"lat\":%.6f,\"lon\":%.6f,\"text\":",
                      says.empty() ? "" : ",", t, along, v, s.stepIndex, s.toStepM, s.speedLimitMph, s.road.motorway || s.road.speedLimitMph >= 60, p.lat, p.lon);
        says += num + quoted(x) + "}";
      }
    }
    out << "{\"id\":" << quoted(trip.id) << ",\"reroutes\":" << reroutes << ",\"rerouted_at\":" << reroutedAt << ",\"arrived\":" << arrived << ",\"metres\":" << path.length() << ",\"steps\":[";
    for (size_t k = 0; k < g.steps.size(); ++k) {
      const dm::Step& s = g.steps[k];
      const dm::LatLon p = route.points[static_cast<size_t>(s.point)];
      const dm::RoadPiece& r = g.pieces[static_cast<size_t>(std::clamp(s.point - 1, 0, static_cast<int>(g.pieces.size()) - 1))];
      std::snprintf(num, sizeof num, "%s{\"type\":%d,\"at\":%.1f,\"leave\":%.1f,\"reach\":%.1f,\"left\":%.1f,\"v\":%.1f,\"mph\":%d,\"fast\":%d,\"lat\":%.6f,\"lon\":%.6f,\"text\":", k ? "," : "",
                    static_cast<int>(s.type), s.atM, s.leaveAtM, reach[k], leave[k], pace[k], r.speedLimitMph, r.motorway || r.speedLimitMph >= 60, p.lat, p.lon);
      out << num << quoted(s.text) << ",\"deg\":" << s.turnDeg << ",\"exit\":" << s.roundaboutExit << ",\"countable\":" << s.countable << ",\"lights\":" << s.atLights << ",\"open\":[";
      for (size_t q = 0; q < s.openings.size(); ++q) out << (q ? "," : "") << "[" << s.openings[q].atM << "," << s.openings[q].sure << "]";
      out << "]}";
    }
    out << "],\"junctions\":[";
    bool first = true;
    for (size_t i = 1; i + 1 < route.points.size(); ++i)
      if (const auto e = route.exits.find(static_cast<int>(i)); e != route.exits.end() && !e->second.empty()) out << (first ? "" : ",") << g.pointAtM[i], first = false;
    out << "],\"says\":[" << says << "]}\n";
    ++n;
  }
  std::printf("%d drives\n", n);
  return 0;
}
