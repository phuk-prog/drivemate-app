#include "dm/route_rail.hpp"

#include <algorithm>
#include <cmath>

namespace dm {

Rail routeRail(double lengthM, double alongM, const std::vector<double>& camerasAtM, const RouteDelays* delays, double gap) {
  Rail r;
  if (!(lengthM > 0.0) || !(gap > 0.0)) return r;
  r.car = std::clamp(alongM / lengthM, 0.0, 1.0);
  if (delays) {
    // The delay itself, not what the car has already sat through.
    for (const TrafficStretch& q : delays->queues) {
      if (q.toM <= alongM || q.toM <= q.fromM) continue;
      const double left = q.delayS * std::clamp((q.toM - alongM) / (q.toM - q.fromM), 0.0, 1.0);
      const int minutes = static_cast<int>(std::lround(left / 60.0));
      if (minutes < 1) continue;
      const double from = std::clamp(std::max(q.fromM, alongM) / lengthM, 0.0, 1.0), to = std::clamp(q.toM / lengthM, 0.0, 1.0);
      // Queues that run into each other are one to the driver.
      if (!r.marks.empty() && from - r.marks.back().toAt < gap / 2) {
        r.marks.back().toAt = std::max(r.marks.back().toAt, to);
        r.marks.back().minutes += minutes;
      } else {
        r.marks.push_back({RailMark::Delay, from, from, to, minutes, 1});
      }
    }
  }
  std::vector<RailMark> cameras;
  for (const double c : camerasAtM) {
    if (c <= alongM || c > lengthM) continue;
    const double at = c / lengthM;
    if (!cameras.empty() && at - cameras.back().fromAt < gap) ++cameras.back().count;
    else cameras.push_back({RailMark::Camera, at, at, at, 0, 1});
  }
  r.marks.insert(r.marks.end(), cameras.begin(), cameras.end());
  std::stable_sort(r.marks.begin(), r.marks.end(), [](const RailMark& a, const RailMark& b) { return a.fromAt < b.fromAt; });
  // As many as there is room for between the car and the flag.
  const double low = r.car + gap, high = 1.0 - gap;
  const auto room = static_cast<size_t>(high < low - 1e-9 ? 0 : std::floor((high - low) / gap + 1e-9) + 1);
  if (r.marks.size() > room) r.marks.resize(room);
  // Up from the car, then down from the flag: each as near to its place as the others let it be.
  double least = low;
  for (RailMark& m : r.marks) m.at = std::max(m.at, least), least = m.at + gap;
  double most = high;
  for (auto m = r.marks.rbegin(); m != r.marks.rend(); ++m) m->at = std::min(m->at, most), most = m->at - gap;
  return r;
}

}  // namespace dm
