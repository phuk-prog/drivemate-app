#pragma once
// A small routing core for tests, written as Drivemate-map/tools/routing_core/build_core.cpp writes them (format 3), from
// a few streets. Every shortcut is kept, so any order of the hierarchy is right.

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <fstream>
#include <map>
#include <string>
#include <vector>

#include "dm/geo.hpp"

namespace dmtest {

struct TinyNode { int64_t id; double lat, lon; };
struct TinyRoad { int64_t way; std::vector<int64_t> nodes; bool oneway = false; double kmh = 48; int avoid = 0; };  // ends at junctions

inline std::string tinyCore(const std::string& path, const std::vector<TinyNode>& nodes, const std::vector<TinyRoad>& roads,
                            const std::vector<std::pair<int64_t, int64_t>>& banned = {}) {
  struct Arc { int32_t to, w, mid, flags; };
  std::map<int64_t, TinyNode> at;
  for (const auto& n : nodes) at[n.id] = n;
  const int32_t segs = static_cast<int32_t>(roads.size()), states = segs * 2;
  auto end = [&](int32_t s, bool last) { const auto& r = roads[static_cast<size_t>(s / 2)].nodes; return (s % 2 == 0) == last ? r.back() : r.front(); };
  auto open = [&](int32_t s) { return s % 2 == 0 || !roads[static_cast<size_t>(s / 2)].oneway; };
  std::vector<int32_t> ms;
  for (const auto& r : roads) {
    double m = 0;
    for (size_t i = 1; i < r.nodes.size(); ++i) m += dm::distanceM({at[r.nodes[i - 1]].lat, at[r.nodes[i - 1]].lon}, {at[r.nodes[i]].lat, at[r.nodes[i]].lon});
    ms.push_back(static_cast<int32_t>(m * 3600 / r.kmh));
  }
  const size_t n = static_cast<size_t>(states);
  std::vector<std::vector<Arc>> out(n), in(n), moves(n), up(n), down(n);
  for (int32_t a = 0; a < states; ++a)
    for (int32_t b = 0; b < states; ++b)
      if (open(a) && open(b) && a / 2 != b / 2 && end(a, true) == end(b, false) &&
          std::find(banned.begin(), banned.end(), std::pair{roads[static_cast<size_t>(a / 2)].way, roads[static_cast<size_t>(b / 2)].way}) == banned.end()) {
        const int32_t w = ms[static_cast<size_t>(b / 2)] + 2000, fl = roads[static_cast<size_t>(b / 2)].avoid & 63;
        moves[static_cast<size_t>(a)].push_back({b, w, -1, fl});
        out[static_cast<size_t>(a)].push_back({b, w, -1, fl});
        in[static_cast<size_t>(b)].push_back({a, w, -1, fl});
      }
  auto put = [](std::vector<Arc>& list, Arc a) {
    for (const Arc& b : list) if (b.to == a.to && b.w <= a.w && !(b.flags & ~a.flags)) return;
    std::erase_if(list, [&](const Arc& b) { return b.to == a.to && a.w <= b.w && !(a.flags & ~b.flags); });
    list.push_back(a);
  };
  for (int32_t v = 0; v < states; ++v) {
    const size_t i = static_cast<size_t>(v);
    up[i] = out[i], down[i] = in[i];
    for (const Arc& x : in[i]) std::erase_if(out[static_cast<size_t>(x.to)], [&](const Arc& b) { return b.to == v; });
    for (const Arc& y : out[i]) std::erase_if(in[static_cast<size_t>(y.to)], [&](const Arc& b) { return b.to == v; });
    for (const Arc& x : down[i])
      for (const Arc& y : up[i]) {
        if (x.to == y.to) continue;
        put(out[static_cast<size_t>(x.to)], {y.to, x.w + y.w, v, x.flags | y.flags});
        put(in[static_cast<size_t>(y.to)], {x.to, x.w + y.w, v, x.flags | y.flags});
      }
  }
  std::string f = "DMCORE03";
  auto u32 = [&](int32_t v) { f.append(reinterpret_cast<const char*>(&v), 4); };
  auto u64 = [&](int64_t v) { f.append(reinterpret_cast<const char*>(&v), 8); };
  int32_t points = 0, ups = 0, downs = 0;
  for (const auto& r : roads) points += static_cast<int32_t>(r.nodes.size());
  for (size_t i = 0; i < n; ++i) ups += static_cast<int32_t>(up[i].size()), downs += static_cast<int32_t>(down[i].size());
  constexpr int64_t kCell = 5000;
  auto e6 = [](double x) { return static_cast<int32_t>(std::lround(x * 1e6)); };
  std::map<int64_t, std::vector<int32_t>> grid;
  for (int32_t s = 0; s < segs; ++s) {
    // Every square a road goes through, not only those with a point of it.
    const auto& r = roads[static_cast<size_t>(s)].nodes;
    for (size_t i = 1; i < r.size(); ++i)
      for (int k = 0; k <= 20; ++k) {
        const double q = k / 20.0, lat = at[r[i - 1]].lat * (1 - q) + at[r[i]].lat * q, lon = at[r[i - 1]].lon * (1 - q) + at[r[i]].lon * q;
        auto& c = grid[(e6(lat) + 90'000'000LL) / kCell << 32 | (e6(lon) + 180'000'000LL) / kCell];
        if (c.empty() || c.back() != s) c.push_back(s);
      }
  }
  int32_t entries = 0;
  for (const auto& [k, v] : grid) entries += static_cast<int32_t>(v.size());
  for (const int32_t v : {segs, points, segs, ups, downs, static_cast<int32_t>(grid.size()), entries, static_cast<int32_t>(kCell), 0}) u32(v);
  int32_t p = 0;
  for (int32_t s = 0; s <= segs; ++s) {
    if (s == segs) { for (const int32_t v : {p, 0, 0, 0, 0}) u32(v); break; }
    const auto& r = roads[static_cast<size_t>(s)];
    for (const int32_t v : {p, s, ms[static_cast<size_t>(s)], ms[static_cast<size_t>(s)], (r.oneway ? 1 : 3) | r.avoid << 8}) u32(v);
    p += static_cast<int32_t>(r.nodes.size());
  }
  for (const auto& r : roads) for (const int64_t id : r.nodes) u32(e6(at[id].lat)), u32(e6(at[id].lon)), u64(id);
  for (const auto& r : roads) u64(r.way);
  for (int32_t s = 0; s < states; ++s) u32(0);
  u32(1), u32(100000);  // one big network
  for (const auto* list : {&up, &down}) {
    int32_t k = 0;
    for (const auto& l : *list) u32(k), k += static_cast<int32_t>(l.size());
    u32(k);
    for (const auto& l : *list) for (const Arc& a : l) u32(a.to), u32(a.w), u32(a.mid), u32(a.flags);
  }
  int32_t k = 0;
  for (const auto& l : moves) u32(k), k += static_cast<int32_t>(l.size());
  u32(k);
  for (const auto& l : moves) for (const Arc& a : l) u32(a.to), u32(a.w);
  for (const auto& [key, v] : grid) u64(key);
  k = 0;
  for (const auto& [key, v] : grid) u32(k), k += static_cast<int32_t>(v.size());
  u32(k);
  for (const auto& [key, v] : grid) for (const int32_t s : v) u32(s);
  std::ofstream(path, std::ios::binary) << f;
  return path;
}

}  // namespace dmtest
