// Builds DriveMate's UK search file (uk.dmsearch) from open data:
//   - places (cities to hamlets) from the UK overview map (Drivemate-map, OpenStreetMap)
//   - street names from the routing core and its road details (OpenStreetMap)
//   - postcodes from OS Code-Point Open (Contains OS data (c) Crown copyright and database right)
//   - named places to go (shops, stations, attractions ...), house numbers, and the postcodes Code-Point Open does
//     not cover (Northern Ireland, the islands), from the raw OpenStreetMap by tools/search/extract.py
//
//   - the roads and places that are in none of these, from OS Open Names (Contains OS data (c) Crown copyright and
//     database right) by tools/search/open_names.py
//   - what roads are called besides, in Welsh, Gaelic or Irish and by people there, by tools/search/other_names.py
//
//   dm_search_build --places uk-base.pmtiles --core uk.dmcore --ways uk.dmcore.ways \
//                   --postcodes codepo.csv --pois places.tsv --addresses addresses.tsv --names names.tsv --other-names others.tsv --out uk.dmsearch

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <map>
#include <sstream>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include "dm/map/mvt.hpp"
#include "dm/map/pmtiles.hpp"
#include "dm/routing_core.hpp"
#include "dm/search/houses.hpp"
#include "dm/search/search_index.hpp"
#include "dm/search/text.hpp"
#include "dm/way_tags.hpp"

using dm::LatLon;
using dm::search::EntryIn;
using dm::search::Kind;

namespace {

constexpr double kPi = 3.14159265358979323846;

// ---------------------------------------------------------------- OSGB36 -> WGS84
// Ordnance Survey's "A guide to coordinate systems in Great Britain": inverse
// Transverse Mercator on Airy 1830, then a Helmert shift to WGS84 (about 5 m).
LatLon osgbToWgs84(double E, double N) {
  const double a = 6377563.396, b = 6356256.909, F0 = 0.9996012717;
  const double lat0 = 49 * kPi / 180, lon0 = -2 * kPi / 180, N0 = -100000, E0 = 400000;
  const double e2 = 1 - (b * b) / (a * a), n = (a - b) / (a + b);
  double lat = lat0, M = 0;
  do {
    lat = (N - N0 - M) / (a * F0) + lat;
    const double Ma = (1 + n + (5.0 / 4) * n * n + (5.0 / 4) * n * n * n) * (lat - lat0);
    const double Mb = (3 * n + 3 * n * n + (21.0 / 8) * n * n * n) * std::sin(lat - lat0) * std::cos(lat + lat0);
    const double Mc = ((15.0 / 8) * n * n + (15.0 / 8) * n * n * n) * std::sin(2 * (lat - lat0)) * std::cos(2 * (lat + lat0));
    const double Md = (35.0 / 24) * n * n * n * std::sin(3 * (lat - lat0)) * std::cos(3 * (lat + lat0));
    M = b * F0 * (Ma - Mb + Mc - Md);
  } while (std::fabs(N - N0 - M) >= 0.00001);
  const double sl = std::sin(lat), cl = std::cos(lat), tl = std::tan(lat);
  const double nu = a * F0 / std::sqrt(1 - e2 * sl * sl);
  const double rho = a * F0 * (1 - e2) / std::pow(1 - e2 * sl * sl, 1.5);
  const double eta2 = nu / rho - 1;
  const double VII = tl / (2 * rho * nu);
  const double VIII = tl / (24 * rho * nu * nu * nu) * (5 + 3 * tl * tl + eta2 - 9 * tl * tl * eta2);
  const double IX = tl / (720 * rho * std::pow(nu, 5)) * (61 + 90 * tl * tl + 45 * std::pow(tl, 4));
  const double X = 1 / (cl * nu);
  const double XI = 1 / (cl * 6 * nu * nu * nu) * (nu / rho + 2 * tl * tl);
  const double XII = 1 / (cl * 120 * std::pow(nu, 5)) * (5 + 28 * tl * tl + 24 * std::pow(tl, 4));
  const double XIIA = 1 / (cl * 5040 * std::pow(nu, 7)) * (61 + 662 * tl * tl + 1320 * std::pow(tl, 4) + 720 * std::pow(tl, 6));
  const double dE = E - E0;
  const double phi = lat - VII * dE * dE + VIII * std::pow(dE, 4) - IX * std::pow(dE, 6);
  const double lam = lon0 + X * dE - XI * dE * dE * dE + XII * std::pow(dE, 5) - XIIA * std::pow(dE, 7);
  // To cartesian on Airy 1830.
  const double sp = std::sin(phi), cp = std::cos(phi);
  const double nu2 = a / std::sqrt(1 - e2 * sp * sp);
  const double x1 = nu2 * cp * std::cos(lam), y1 = nu2 * cp * std::sin(lam), z1 = (1 - e2) * nu2 * sp;
  // Helmert OSGB36 -> WGS84.
  const double tx = 446.448, ty = -125.157, tz = 542.060, s = -20.4894e-6;
  const double rx = 0.1502 / 3600 * kPi / 180, ry = 0.2470 / 3600 * kPi / 180, rz = 0.8421 / 3600 * kPi / 180;
  const double x2 = tx + (1 + s) * x1 - rz * y1 + ry * z1;
  const double y2 = ty + rz * x1 + (1 + s) * y1 - rx * z1;
  const double z2 = tz - ry * x1 + rx * y1 + (1 + s) * z1;
  // Back to latitude and longitude on GRS80.
  const double a2 = 6378137.0, b2 = 6356752.314140, e22 = 1 - (b2 * b2) / (a2 * a2);
  const double p = std::sqrt(x2 * x2 + y2 * y2);
  double la = std::atan2(z2, p * (1 - e22)), prev;
  do {
    prev = la;
    const double nu3 = a2 / std::sqrt(1 - e22 * std::sin(la) * std::sin(la));
    la = std::atan2(z2 + e22 * nu3 * std::sin(la), p);
  } while (std::fabs(la - prev) > 1e-12);
  return {la * 180 / kPi, std::atan2(y2, x2) * 180 / kPi};
}

// ---------------------------------------------------------------- places
struct Place {
  std::string name;
  Kind kind;
  LatLon pos;
  double population = 0;
};

Kind placeKind(std::string_view k, bool* keep) {
  *keep = true;
  if (k == "city" || k == "capital" || k == "state_capital") return Kind::City;
  if (k == "town") return Kind::Town;
  if (k == "suburb" || k == "quarter" || k == "neighbourhood") return Kind::Suburb;
  if (k == "village") return Kind::Village;
  if (k == "hamlet") return Kind::Hamlet;
  if (k == "locality" || k == "island") return Kind::Locality;
  *keep = false;  // farms and single houses: too many, rarely a destination by name
  return Kind::Locality;
}

std::vector<Place> readPlaces(const std::string& path) {
  auto pm = dm::map::PmTiles::open(path);
  const int z = pm->maxZoom();
  const int n = 1 << z;
  auto tx = [&](double lon) { return static_cast<int>((lon + 180) / 360 * n); };
  auto ty = [&](double lat) {
    const double r = lat * kPi / 180;
    return static_cast<int>((1 - std::log(std::tan(r) + 1 / std::cos(r)) / kPi) / 2 * n);
  };
  std::vector<Place> out;
  std::unordered_set<std::string> seen;
  for (int x = tx(pm->bounds(0)); x <= tx(pm->bounds(2)); ++x)
    for (int y = ty(pm->bounds(3)); y <= ty(pm->bounds(1)); ++y) {
      std::string bytes;
      if (!pm->tile({z, x, y}, &bytes)) continue;
      const auto tile = dm::map::decodeTile(std::move(bytes));
      const auto* layer = tile.layer("place_labels");
      if (!layer) continue;
      for (const auto& f : layer->features) {
        if (f.type != dm::map::Feature::Geom::Point || f.lines.empty() || f.lines[0].empty()) continue;
        const auto pt = f.lines[0][0];
        // Tiles carry a margin: keep each place from its own tile only.
        if (pt.x < 0 || pt.y < 0 || pt.x >= static_cast<int>(layer->extent) || pt.y >= static_cast<int>(layer->extent)) continue;
        bool keep;
        const Kind k = placeKind(f.str("kind"), &keep);
        std::string name(f.str("name_en"));
        if (name.empty()) name = std::string(f.str("name"));
        if (!keep || name.empty()) continue;
        const double mx = (x + pt.x / double(layer->extent)) / n, my = (y + pt.y / double(layer->extent)) / n;
        const LatLon pos{std::atan(std::sinh(kPi * (1 - 2 * my))) * 180 / kPi, mx * 360 - 180};
        const std::string key = name + "|" + std::to_string(int(pos.lat * 100)) + "|" + std::to_string(int(pos.lon * 100));
        if (!seen.insert(key).second) continue;
        out.push_back({name, k, pos, f.get("population").num});
      }
    }
  return out;
}

// A grid of places for "which area is this in".
class PlaceGrid {
 public:
  explicit PlaceGrid(const std::vector<Place>& p) : places_(p) {
    for (size_t i = 0; i < p.size(); ++i) cells_[key(p[i].pos)].push_back(static_cast<uint32_t>(i));
  }
  // Nearest place of the given kinds within `maxM`, or null.
  const Place* nearest(LatLon at, std::initializer_list<Kind> kinds, double maxM, const Place* not_ = nullptr) const {
    const int r = static_cast<int>(std::ceil(maxM / 5500.0));
    const auto [cx, cy] = cell(at);
    const Place* best = nullptr;
    double bestD = maxM;
    for (int dx = -r; dx <= r; ++dx)
      for (int dy = -r; dy <= r; ++dy) {
        auto it = cells_.find((int64_t(cy + dy) << 32) | uint32_t(cx + dx));
        if (it == cells_.end()) continue;
        for (uint32_t i : it->second) {
          const Place& p = places_[i];
          if (&p == not_ || std::find(kinds.begin(), kinds.end(), p.kind) == kinds.end()) continue;
          // Bigger places reach further (London beats the City of London).
          const double size = p.kind == Kind::City || p.kind == Kind::Town
                                  ? std::max(1.0, std::log10(std::max(p.population, 1000.0)) - 2.0)
                                  : 1.0;
          const double d = dm::distanceM(at, p.pos) / size;
          if (d < bestD) {
            bestD = d;
            best = &p;
          }
        }
      }
    return best;
  }

 private:
  static std::pair<int, int> cell(LatLon p) {
    return {static_cast<int>(std::floor(p.lon / 0.08)), static_cast<int>(std::floor(p.lat / 0.05))};
  }
  static int64_t key(LatLon p) {
    const auto [x, y] = cell(p);
    return (int64_t(y) << 32) | uint32_t(x);
  }
  const std::vector<Place>& places_;
  std::unordered_map<int64_t, std::vector<uint32_t>> cells_;
};

std::string areaOf(const PlaceGrid& g, LatLon at, const Place* self = nullptr) {
  const Place* local = self ? nullptr : g.nearest(at, {Kind::Suburb, Kind::Village, Kind::Hamlet}, 1800);
  const Place* town = g.nearest(at, {Kind::City, Kind::Town}, 16000, self);
  if (!town) town = g.nearest(at, {Kind::Village}, 6000, self);
  std::string s;
  if (local) s = local->name;
  if (town && (!local || town->name != local->name)) s += (s.empty() ? "" : ", ") + town->name;
  return s;
}

uint8_t placeImportance(const Place& p) {
  const double pop = std::max(p.population, 1.0);
  return static_cast<uint8_t>(std::clamp(std::log10(pop) * 30.0, 0.0, 255.0));
}

// ---------------------------------------------------------------- points of interest
struct Poi {
  std::string name, what;
  LatLon pos;
  uint8_t importance;
};

std::vector<std::string> columns(const std::string& line) {
  std::vector<std::string> out;
  std::stringstream ss(line + "\t");
  for (std::string c; std::getline(ss, c, '\t');) out.push_back(c);
  return out;
}

// name, what, importance, lat, lon (tools/search/extract.py)
std::vector<Poi> readPois(const std::string& path) {
  std::ifstream f(path);
  if (!f) throw std::runtime_error("Cannot open " + path);
  std::vector<Poi> out;
  for (std::string line; std::getline(f, line);) {
    const auto c = columns(line);
    if (c.size() != 5 || c[0].empty()) throw std::runtime_error("Not a line of places: " + line);
    out.push_back({c[0], c[1], {std::stod(c[3]), std::stod(c[4])}, static_cast<uint8_t>(std::stoi(c[2]))});
  }
  return out;
}

// number, street, town, postcode, lat, lon (tools/search/extract.py)
void readAddresses(const std::string& path, dm::search::HouseGatherer& to) {
  std::ifstream f(path);
  if (!f) throw std::runtime_error("Cannot open " + path);
  for (std::string line; std::getline(f, line);) {
    const auto c = columns(line);
    if (c.size() != 6) throw std::runtime_error("Not a line of addresses: " + line);
    to.add({c[0], c[1], c[2], c[3], {std::stod(c[4]), std::stod(c[5])}});
  }
}

// ---------------------------------------------------------------- Ordnance Survey's own list
struct Official {
  bool road;
  Kind kind;
  std::string name;
  LatLon pos;
  double farM;  // from there to its far corner
};

std::vector<Official> readOfficial(const std::string& path) {
  std::ifstream f(path);
  if (!f) throw std::runtime_error("Cannot open " + path);
  std::vector<Official> out;
  for (std::string line; std::getline(f, line);) {
    const auto c = columns(line);
    if (c.size() != 5 || c[1].empty()) throw std::runtime_error("Not a line of names: " + line);
    bool keep = true;
    const bool road = c[0] == "road";
    out.push_back({road, road ? Kind::Street : placeKind(c[0], &keep), c[1], osgbToWgs84(std::stod(c[2]), std::stod(c[3])), std::stod(c[4])});
  }
  return out;
}

// ---------------------------------------------------------------- streets
struct StreetPoint {
  LatLon pos;
  int rank;  // road class: 3 main road ... 0 service
};

int roadRank(const std::string& hw) {
  if (hw == "motorway" || hw == "trunk" || hw == "primary") return 3;
  if (hw == "secondary" || hw == "tertiary") return 2;
  if (hw == "residential" || hw == "unclassified" || hw == "living_street") return 1;
  return 0;
}

}  // namespace

int main(int argc, char** argv) {
  std::string places, core, ways, postcodes, poiFile, addresses, names, others, out = "uk.dmsearch";
  for (int i = 1; i + 1 < argc; i += 2) {
    const std::string a = argv[i];
    if (a == "--places") places = argv[i + 1];
    else if (a == "--core") core = argv[i + 1];
    else if (a == "--ways") ways = argv[i + 1];
    else if (a == "--postcodes") postcodes = argv[i + 1];
    else if (a == "--out") out = argv[i + 1];
    else if (a == "--pois") poiFile = argv[i + 1];
    else if (a == "--addresses") addresses = argv[i + 1];
    else if (a == "--names") names = argv[i + 1];
    else if (a == "--other-names") others = argv[i + 1];
    else return std::fprintf(stderr, "dm_search_build: what is %s?\n", a.c_str()), 2;
  }
  try {
    const auto t0 = std::chrono::steady_clock::now();
    std::vector<EntryIn> entries;
    std::vector<dm::search::PostcodeIn> pcs;

    const auto wordsOf = [](const std::string& name) {
      std::string k;
      for (const auto& w : dm::search::words(name)) k += w + ' ';
      return k;
    };
    std::vector<Place> placeList;
    if (!places.empty()) placeList = readPlaces(places);
    std::vector<Official> official;
    if (!names.empty()) official = readOfficial(names);
    {
      std::unordered_map<std::string, std::vector<LatLon>> known;
      for (const Place& p : placeList) known[wordsOf(p.name)].push_back(p.pos);
      const size_t before = placeList.size();
      for (const Official& o : official) {
        if (o.road) continue;
        auto& at = known[wordsOf(o.name)];
        if (std::any_of(at.begin(), at.end(), [&](LatLon p) { return dm::distanceM(p, o.pos) < 2500 + o.farM; })) continue;
        at.push_back(o.pos);
        placeList.push_back({o.name, o.kind, o.pos, 0});
      }
      if (!names.empty()) std::fprintf(stderr, "places only on the official list: %zu\n", placeList.size() - before);
    }
    const PlaceGrid grid(placeList);
    for (const Place& p : placeList) {
      // Cities and towns need no area; smaller places get their town.
      const bool big = p.kind == Kind::City || p.kind == Kind::Town;
      entries.push_back({p.name, big ? "" : areaOf(grid, p.pos, &p), p.kind, placeImportance(p), p.pos});
    }
    std::fprintf(stderr, "places: %zu\n", placeList.size());
    // Where each street is that is in already, by its words.
    std::unordered_map<std::string, std::vector<LatLon>> have;

    if (!core.empty() && !ways.empty()) {
      auto rc = dm::RoutingCore::open(core);
      auto wt = dm::WayTagsFile::open(ways);
      std::unordered_map<std::string, std::vector<StreetPoint>> byName;
      std::unordered_set<int64_t> doneWays;
      dm::RoutingCore::SegmentInfo s;
      for (int32_t i = 0; i < rc->segmentCount(); ++i) {
        // Dead ends too ("connected" leaves them out: there is no way through): two streets in three.
        if (!rc->segment(i, &s) || s.points.empty()) continue;
        if (s.avoid & 32) continue;  // private
        if (!doneWays.insert(s.way).second) continue;
        const dm::Tags* t = wt->way(s.way);
        if (!t) continue;
        const std::string& name = t->get("name");
        if (name.empty()) continue;
        byName[name].push_back({s.points[s.points.size() / 2], roadRank(t->get("highway"))});
      }
      size_t streets = 0;
      for (auto& [name, pts] : byName) {
        // Pieces of the same name within ~1 km are one street.
        struct Cluster {
          double lat = 0, lon = 0;
          int n = 0, rank = 0;
          std::vector<LatLon> members;
        };
        std::vector<Cluster> cl;
        for (const auto& p : pts) {
          Cluster* hit = nullptr;
          for (auto& c : cl)
            if (dm::distanceM({c.lat / c.n, c.lon / c.n}, p.pos) < 1000) {
              hit = &c;
              break;
            }
          if (!hit) {
            cl.emplace_back();
            hit = &cl.back();
          }
          hit->lat += p.pos.lat;
          hit->lon += p.pos.lon;
          hit->n++;
          hit->rank = std::max(hit->rank, p.rank);
          hit->members.push_back(p.pos);
        }
        for (const auto& c : cl) {
          const LatLon centre{c.lat / c.n, c.lon / c.n};
          // The destination is a real point on the street, the one nearest its middle.
          LatLon best = c.members[0];
          for (const auto& m : c.members)
            if (dm::distanceM(m, centre) < dm::distanceM(best, centre)) best = m;
          const auto imp = static_cast<uint8_t>(std::min(255, 40 * c.rank + std::min(c.n, 40)));
          entries.push_back({name, areaOf(grid, best), Kind::Street, imp, best});
          auto& at = have[wordsOf(name)];
          at.insert(at.end(), c.members.begin(), c.members.end());
          ++streets;
        }
      }
      std::fprintf(stderr, "streets: %zu (from %zu names)\n", streets, byName.size());
    }

    if (!poiFile.empty()) {
      const auto pois = readPois(poiFile);
      for (const auto& p : pois) {
        const std::string area = areaOf(grid, p.pos);
        entries.push_back({p.name, area.empty() ? p.what : p.what + " · " + area, Kind::Poi, p.importance, p.pos});
      }
      std::fprintf(stderr, "points of interest: %zu\n", pois.size());
    }

    if (!postcodes.empty()) {
      std::ifstream f(postcodes);
      std::string line;
      while (std::getline(f, line)) {
        // "BS1 6QF",10,359000,172000,...   (Code-Point Open CSV)
        std::stringstream ss(line);
        std::string code, quality, e, nn;
        if (!std::getline(ss, code, ',') || !std::getline(ss, quality, ',') || !std::getline(ss, e, ',') ||
            !std::getline(ss, nn, ','))
          continue;
        code.erase(std::remove(code.begin(), code.end(), '"'), code.end());
        const std::string compact = dm::search::postcodeQuery(code);
        if (compact.empty() || !dm::search::isFullPostcode(compact)) continue;
        const double E = std::atof(e.c_str()), N = std::atof(nn.c_str());
        if (E <= 0 || N <= 0) continue;  // no position
        pcs.push_back({compact, osgbToWgs84(E, N)});
      }
      std::fprintf(stderr, "postcodes: %zu\n", pcs.size());
    }
    std::vector<dm::search::HouseStreetIn> houses;
    if (!addresses.empty()) {
      dm::search::HouseGatherer gather;
      readAddresses(addresses, gather);
      const auto more = gather.postcodes();
      pcs.insert(pcs.end(), more.begin(), more.end());
      std::fprintf(stderr, "postcodes from addresses: %zu\n", more.size());
      houses = gather.streets([&](LatLon at) { return areaOf(grid, at); });
      size_t n = 0;
      for (const auto& h : houses) n += h.houses.size();
      std::fprintf(stderr, "house numbers: %zu in %zu streets\n", n, houses.size());
      // Streets that people live or shop on and no car may drive down (a parade, a private close): found all the same,
      // and the route goes to the nearest road.
      size_t walked = 0;
      for (const auto& h : houses) {
        if (h.houses.empty() || h.name.empty()) continue;
        const LatLon at = h.houses[h.houses.size() / 2].pos;
        const auto known = have.find(wordsOf(h.name));
        if (known != have.end() && std::any_of(known->second.begin(), known->second.end(), [&](LatLon p) { return dm::distanceM(p, at) < 1000; })) continue;
        entries.push_back({h.name, h.context, Kind::Street, 1, at});
        have[wordsOf(h.name)].push_back(at);
        ++walked;
      }
      std::fprintf(stderr, "streets known only by their addresses: %zu\n", walked);
    }
    if (!others.empty()) {
      std::ifstream f(others);
      if (!f) throw std::runtime_error("Cannot open " + others);
      size_t more = 0;
      for (std::string line; std::getline(f, line);) {
        const auto c = columns(line);
        if (c.size() != 3 || c[0].empty()) throw std::runtime_error("Not a line of names: " + line);
        const LatLon pos{std::stod(c[1]), std::stod(c[2])};
        auto& at = have[wordsOf(c[0])];
        const bool known = std::any_of(at.begin(), at.end(), [&](LatLon p) { return dm::distanceM(p, pos) < 1000; });
        at.push_back(pos);  // a long road goes on from piece to piece
        if (known) continue;
        entries.push_back({c[0], areaOf(grid, pos), Kind::Street, 1, pos});
        ++more;
      }
      std::fprintf(stderr, "other names of streets: %zu\n", more);
    }
    // New roads, and those that the map has as a track or a path: found all the same, and the route goes to the nearest road.
    size_t listed = 0;
    for (const Official& o : official) {
      if (!o.road) continue;
      auto& at = have[wordsOf(o.name)];
      if (std::any_of(at.begin(), at.end(), [&](LatLon p) { return dm::distanceM(p, o.pos) < 500 + o.farM; })) continue;
      at.push_back(o.pos);
      entries.push_back({o.name, areaOf(grid, o.pos), Kind::Street, 1, o.pos});
      ++listed;
    }
    if (!names.empty()) std::fprintf(stderr, "streets only on the official list: %zu\n", listed);
    dm::search::writeIndex(out, std::move(entries), std::move(pcs), std::move(houses));
    std::fprintf(stderr, "wrote %s in %.0f s\n", out.c_str(),
                 std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count());
    return 0;
  } catch (const std::exception& e) {
    std::fprintf(stderr, "dm_search_build: %s\n", e.what());
    return 1;
  }
}
