#include "dm/doors.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>

#include "dm/search/text.hpp"

namespace dm {
namespace {

constexpr double kCell = 0.01;
int64_t cellOf(double lat, double lon) { return static_cast<int64_t>(std::floor(lat / kCell)) * 100003 + static_cast<int64_t>(std::floor(lon / kCell)); }

std::string folded(std::string_view name) {
  std::string out;
  for (const std::string& w : search::words(name)) out += w + " ";
  return out;
}

}  // namespace

std::shared_ptr<const Doors> Doors::parse(const std::string& text) {
  auto d = std::make_shared<Doors>();
  size_t from = 0;
  while (from < text.size()) {
    size_t end = text.find('\n', from);
    if (end == std::string::npos) end = text.size();
    std::string_view line(text.data() + from, end - from);
    from = end + 1;
    if (line.empty() || line[0] == '#') continue;
    std::string_view f[6];
    size_t n = 0;
    while (n < 6) {
      const size_t tab = line.find('\t');
      f[n++] = line.substr(0, tab);
      if (tab == std::string_view::npos) break;
      line.remove_prefix(tab + 1);
    }
    if (n != 6 || f[5].empty()) continue;
    const auto num = [](std::string_view v) { return std::strtod(std::string(v).c_str(), nullptr); };
    const LatLon middle{num(f[0]), num(f[1])}, pos{num(f[3]), num(f[4])};
    if (std::fabs(middle.lat - pos.lat) > 0.05 || std::fabs(middle.lon - pos.lon) > 0.08) continue;  // damaged
    std::string name = folded(f[2]);
    if (d->places_.empty() || d->places_.back().name != name || d->places_.back().middle.lat != middle.lat || d->places_.back().middle.lon != middle.lon) {
      d->cells_[cellOf(middle.lat, middle.lon)].push_back(static_cast<uint32_t>(d->places_.size()));
      d->places_.push_back({middle, std::move(name), {}});
    }
    const char k = f[5][0];
    d->places_.back().doors.push_back({pos, k == 'm' ? Door::Main : k == 'c' ? Door::Cars : Door::Public});
  }
  for (Place& p : d->places_)
    std::stable_sort(p.doors.begin(), p.doors.end(), [](const Door& a, const Door& b) {
      const auto rank = [](Door::Kind k) { return k == Door::Main ? 0 : k == Door::Cars ? 1 : 2; };
      return rank(a.kind) < rank(b.kind);
    });
  return d;
}

std::vector<Door> Doors::of(std::string_view name, LatLon at) const {
  const std::string want = folded(name);
  if (want.empty()) return {};
  const Place* best = nullptr;
  double nearest = 250.0;  // the search file may have another idea of the middle
  for (int dy = -1; dy <= 1; ++dy)
    for (int dx = -1; dx <= 1; ++dx) {
      const auto it = cells_.find(cellOf(at.lat + dy * kCell, at.lon + dx * kCell));
      if (it == cells_.end()) continue;
      for (const uint32_t i : it->second) {
        const Place& p = places_[i];
        const double m = distanceM(p.middle, at);
        if (p.name == want && m < nearest) best = &p, nearest = m;
      }
    }
  return best ? best->doors : std::vector<Door>{};
}

}  // namespace dm
