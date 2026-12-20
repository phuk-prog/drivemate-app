// Builds DriveMate's UK search file (uk.dmsearch) from open data:
//   - places (cities to hamlets) from the UK overview map (Drivemate-map, OpenStreetMap)
//   - street names from the routing core and its road details (OpenStreetMap)
//   - postcodes from OS Code-Point Open (Contains OS data (c) Crown copyright and database right)
//
//   - named places to go (shops, stations, attractions ...) from the detailed region maps (OpenStreetMap)
//
//   dm_search_build --places uk-base.pmtiles --core uk.dmcore --ways uk.dmcore.ways \
//                   --postcodes codepo.csv [--region london.pmtiles ...] --out uk.dmsearch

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

// What a point of interest is, in a word or two, and how much people drive to it.
bool poiCategory(const dm::map::Feature& f, std::string* what, uint8_t* imp) {
  auto title = [](std::string_view v) {
    std::string s(v);
    for (auto& ch : s)
      if (ch == '_') ch = ' ';
    if (!s.empty()) s[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(s[0])));
    return s;
  };
  struct Rule {
    const char* key;
    const char* value;  // nullptr: any value
    const char* label;  // nullptr: the value itself
    uint8_t importance;
  };
  static const Rule rules[] = {
      {"historic", "castle", "Castle", 200},       {"tourism", "attraction", "Attraction", 190},
      {"tourism", "museum", "Museum", 180},        {"tourism", "theme_park", "Theme park", 190},
      {"tourism", "zoo", "Zoo", 190},              {"amenity", "hospital", "Hospital", 200},
      {"amenity", "university", "University", 170}, {"amenity", "college", "College", 130},
      {"amenity", "school", "School", 120},        {"amenity", "fuel", "Petrol station", 150},
      {"amenity", "charging_station", "EV charging", 130}, {"amenity", "parking", "Car park", 110},
      {"amenity", "pub", "Pub", 110},              {"amenity", "restaurant", "Restaurant", 100},
      {"amenity", "cafe", "Café", 90},             {"amenity", "fast_food", "Fast food", 90},
      {"amenity", "cinema", "Cinema", 140},        {"amenity", "theatre", "Theatre", 140},
      {"amenity", "library", "Library", 110},      {"amenity", "pharmacy", "Pharmacy", 110},
      {"amenity", "doctors", "Doctors", 120},      {"amenity", "dentist", "Dentist", 100},
      {"amenity", "police", "Police", 130},        {"amenity", "townhall", "Town hall", 130},
      {"amenity", "place_of_worship", "Church", 90}, {"leisure", "sports_centre", "Sports centre", 120},
      {"leisure", "stadium", "Stadium", 170},      {"leisure", "park", "Park", 120},
      {"leisure", "golf_course", "Golf course", 120}, {"tourism", "hotel", "Hotel", 130},
      {"tourism", "guest_house", "Guest house", 90}, {"tourism", "camp_site", "Campsite", 110},
      {"tourism", "caravan_site", "Caravan site", 110}, {"shop", "supermarket", "Supermarket", 160},
      {"shop", "mall", "Shopping centre", 160},    {"shop", "department_store", "Department store", 140},
      {"shop", "car_repair", "Garage", 100},       {"shop", nullptr, nullptr, 80},
      {"amenity", nullptr, nullptr, 70},           {"tourism", nullptr, nullptr, 90},
      {"historic", nullptr, nullptr, 80},          {"leisure", nullptr, nullptr, 70},
  };
  for (const auto& r : rules) {
    const std::string_view v = f.str(r.key);
    if (v.empty() || (r.value && v != r.value)) continue;
    if (v == "yes" || v == "vending_machine" || v == "bench" || v == "waste_basket" || v == "bicycle_parking" ||
        v == "post_box" || v == "telephone" || v == "recycling" || v == "toilets" || v == "artwork" ||
        v == "information" || v == "memorial" || v == "pitch" || v == "playground" || v == "picnic_site")
      return false;
    *what = r.label ? r.label : title(v);
    *imp = r.importance;
    return true;
  }
  return false;
}

std::vector<Poi> readPois(const std::vector<std::string>& files) {
  std::vector<Poi> out;
  std::unordered_set<std::string> seen;
  for (const auto& path : files) {
    auto pm = dm::map::PmTiles::open(path);
    const int z = pm->maxZoom();
    const int n = 1 << z;
    auto tx = [&](double lon) { return static_cast<int>((lon + 180) / 360 * n); };
    auto ty = [&](double lat) {
      const double r = lat * kPi / 180;
      return static_cast<int>((1 - std::log(std::tan(r) + 1 / std::cos(r)) / kPi) / 2 * n);
    };
    size_t before = out.size();
    for (int x = tx(pm->bounds(0)); x <= tx(pm->bounds(2)); ++x)
      for (int y = ty(pm->bounds(3)); y <= ty(pm->bounds(1)); ++y) {
        std::string bytes;
        if (!pm->tile({z, x, y}, &bytes)) continue;
        const auto tile = dm::map::decodeTile(std::move(bytes));
        for (const char* layerName : {"pois", "public_transport"}) {
          const auto* layer = tile.layer(layerName);
          if (!layer) continue;
          for (const auto& f : layer->features) {
            if (f.type != dm::map::Feature::Geom::Point || f.lines.empty() || f.lines[0].empty()) continue;
            const auto pt = f.lines[0][0];
            if (pt.x < 0 || pt.y < 0 || pt.x >= static_cast<int>(layer->extent) || pt.y >= static_cast<int>(layer->extent)) continue;
            std::string name(f.str("name_en"));
            if (name.empty()) name = std::string(f.str("name"));
            if (name.empty()) continue;
            std::string what;
            uint8_t imp = 0;
            if (std::string_view(layerName) == "public_transport") {
              const auto k = f.str("kind");
              if (k == "station") what = "Station", imp = 180;
              else if (k == "ferry_terminal") what = "Ferry terminal", imp = 170;
              else continue;
            } else if (!poiCategory(f, &what, &imp)) {
              continue;
            }
            const double mx = (x + pt.x / double(layer->extent)) / n, my = (y + pt.y / double(layer->extent)) / n;
            const LatLon pos{std::atan(std::sinh(kPi * (1 - 2 * my))) * 180 / kPi, mx * 360 - 180};
            const std::string key = name + "|" + std::to_string(std::lround(pos.lat * 2000)) + "|" + std::to_string(std::lround(pos.lon * 2000));
            if (!seen.insert(key).second) continue;  // regions overlap at their edges
            out.push_back({name, what, pos, imp});
          }
        }
      }
    std::fprintf(stderr, "  %s: %zu points of interest\n", path.c_str(), out.size() - before);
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
  std::string places, core, ways, postcodes, out = "uk.dmsearch";
  std::vector<std::string> regions;
  for (int i = 1; i + 1 < argc; i += 2) {
    const std::string a = argv[i];
    if (a == "--places") places = argv[i + 1];
    else if (a == "--core") core = argv[i + 1];
    else if (a == "--ways") ways = argv[i + 1];
    else if (a == "--postcodes") postcodes = argv[i + 1];
    else if (a == "--out") out = argv[i + 1];
    else if (a == "--region") regions.push_back(argv[i + 1]);
  }
  try {
    const auto t0 = std::chrono::steady_clock::now();
    std::vector<EntryIn> entries;
    std::vector<dm::search::PostcodeIn> pcs;

    std::vector<Place> placeList;
    if (!places.empty()) placeList = readPlaces(places);
    const PlaceGrid grid(placeList);
    for (const Place& p : placeList) {
      // Cities and towns need no area; smaller places get their town.
      const bool big = p.kind == Kind::City || p.kind == Kind::Town;
      entries.push_back({p.name, big ? "" : areaOf(grid, p.pos, &p), p.kind, placeImportance(p), p.pos});
    }
    std::fprintf(stderr, "places: %zu\n", placeList.size());

    if (!core.empty() && !ways.empty()) {
      auto rc = dm::RoutingCore::open(core);
      auto wt = dm::WayTagsFile::open(ways);
      std::unordered_map<std::string, std::vector<StreetPoint>> byName;
      std::unordered_set<int64_t> doneWays;
      dm::RoutingCore::SegmentInfo s;
      for (int32_t i = 0; i < rc->segmentCount(); ++i) {
        if (!rc->segment(i, &s) || s.points.empty() || !s.connected) continue;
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
          ++streets;
        }
      }
      std::fprintf(stderr, "streets: %zu (from %zu names)\n", streets, byName.size());
    }

    if (!regions.empty()) {
      const auto pois = readPois(regions);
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
    dm::search::writeIndex(out, std::move(entries), std::move(pcs));
    std::fprintf(stderr, "wrote %s in %.0f s\n", out.c_str(),
                 std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count());
    return 0;
  } catch (const std::exception& e) {
    std::fprintf(stderr, "dm_search_build: %s\n", e.what());
    return 1;
  }
}
