#include "dm/map/route_markers.hpp"

#include <algorithm>
#include <cmath>

namespace dm::map {
namespace {

int priority(MarkerKind k) {
  switch (k) {
    case MarkerKind::Destination: return 0;
    case MarkerKind::Camera: return 1;
    case MarkerKind::NextRoad: return 2;
    case MarkerKind::Limit: return 3;
    case MarkerKind::Signal: return 4;
    case MarkerKind::WayIn: return 2;
    case MarkerKind::Fuel:
    case MarkerKind::Services: return 6;
    case MarkerKind::Charging: return 7;
    case MarkerKind::Parking: return 8;
    case MarkerKind::Food: return 9;
    default: return 5;
  }
}

double rangeM(MarkerKind k) {
  switch (k) {
    case MarkerKind::Camera: return kMetresPerMile;
    case MarkerKind::Signal: return 804.672;
    case MarkerKind::Hump: return 500.0;
    case MarkerKind::Limit: return 804.672;
    case MarkerKind::Differs: return 3218.688;
    default: return 1e9;
  }
}

float sizeDp(MarkerKind k) {
  switch (k) {
    case MarkerKind::Destination: return 46.0f;
    case MarkerKind::Camera: return 34.0f;
    case MarkerKind::NextRoad: return 15.0f;  // text size
    case MarkerKind::Signal: return 28.0f;
    case MarkerKind::Differs: return 28.0f;
    case MarkerKind::Limit: return 30.0f;
    case MarkerKind::WayIn: return 34.0f;
    case MarkerKind::Fuel:
    case MarkerKind::Parking:
    case MarkerKind::Charging:
    case MarkerKind::Food:
    case MarkerKind::Services: return 30.0f;
    default: return 24.0f;
  }
}

bool hits(const std::array<float, 4>& a, const std::array<float, 4>& b) {
  return a[0] < b[2] && b[0] < a[2] && a[1] < b[3] && b[1] < a[3];
}

}  // namespace

std::array<float, 4> markerBox(const ScreenMarker& m) {
  if (m.kind == MarkerKind::NextRoad) {
    // A plate above the road with a short stem.
    const float half = static_cast<float>(m.text.size()) * m.size * 0.3f + m.size * 0.8f;
    return {m.x - half, m.y - m.size * 3.2f, m.x + half, m.y};
  }
  if (m.kind == MarkerKind::Destination) return {m.x - m.size * 0.4f, m.y - m.size, m.x + m.size * 0.4f, m.y};
  // A price stands under its place.
  if (isPlace(m.kind) && !m.text.empty()) return {m.x - m.size * 0.85f, m.y - m.size / 2, m.x + m.size * 0.85f, m.y + m.size * 1.1f};
  return {m.x - m.size / 2, m.y - m.size / 2, m.x + m.size / 2, m.y + m.size / 2};
}

std::vector<ScreenMarker> placeMarkers(const Camera& cam, const std::vector<RouteMarker>& markers,
                                       const MarkerOptions& opt) {
  MarkerWork work;
  placeMarkers(cam, markers, opt, work);
  return std::move(work.out);
}

void placeMarkers(const Camera& cam, const std::vector<RouteMarker>& markers, const MarkerOptions& opt, MarkerWork& work) {
  std::vector<const RouteMarker*>& order = work.order;
  order.clear();
  for (const RouteMarker& m : markers) {
    const double ahead = m.alongM - opt.carAlongM;
    // The destination and the road plate stay until the car is there.
    if (!isPlace(m.kind) && (ahead < (m.kind == MarkerKind::Destination ? -1e9 : 3.0) || ahead > rangeM(m.kind))) continue;
    order.push_back(&m);
  }
  // (The last of it, their place in the list, does what a stable sort would, without its borrowed memory.)
  std::sort(order.begin(), order.end(), [](const RouteMarker* a, const RouteMarker* b) {
    const int pa = priority(a->kind), pb = priority(b->kind);
    return pa != pb ? pa < pb : a->alongM != b->alongM ? a->alongM < b->alongM : a < b;
  });
  std::vector<ScreenMarker>& out = work.out;  // written over the last frame's
  size_t n = 0;
  std::vector<std::array<float, 4>>& taken = work.taken;
  taken = opt.keepClear;
  const float w = static_cast<float>(cam.width), h = static_cast<float>(cam.height);
  for (const RouteMarker* m : order) {
    const double wx = Camera::mercX(m->pos.lon) * cam.worldSize, wy = Camera::mercY(m->pos.lat) * cam.worldSize;
    double sx, sy;
    if (!cam.project(wx, wy, &sx, &sy)) continue;
    const double dx = wx - cam.eyeX, dy = wy - cam.eyeY;
    const double dist = std::sqrt(dx * dx + dy * dy + cam.eyeZ * cam.eyeZ) / std::max(cam.cameraDistance, 1e-9);
    if (dist > 4.5) continue;
    // A little smaller far away, never too small to read.
    const float shrink = static_cast<float>(std::clamp(1.3 - 0.3 * dist, 0.7, 1.0));
    if (n == out.size()) out.emplace_back();
    ScreenMarker& s = out[n];
    s.kind = m->kind;
    s.text = m->text;
    s.x = static_cast<float>(sx);
    s.y = static_cast<float>(sy);
    s.size = sizeDp(m->kind) * opt.density * shrink;
    s.alpha = static_cast<float>(std::clamp((4.5 - dist) / 1.0, 0.0, 1.0));
    const auto box = markerBox(s);
    // Wholly on screen, and clear of the cards and of what is already there.
    if (box[0] < 0 || box[1] < 0 || box[2] > w || box[3] > h) continue;
    if (std::any_of(taken.begin(), taken.end(), [&](const auto& t) { return hits(box, t); })) continue;
    taken.push_back(box);
    ++n;
  }
  out.resize(n);
}

std::vector<Chevron> chevronsAhead(const std::vector<LatLon>& route, const std::vector<double>& cumM, double fromM, int count, double stepM) {
  std::vector<Chevron> out;
  chevronsAhead(route, cumM, fromM, count, stepM, out);
  return out;
}

void chevronsAhead(const std::vector<LatLon>& route, const std::vector<double>& cumM, double fromM, int count, double stepM, std::vector<Chevron>& out) {
  out.clear();
  if (route.size() < 2 || cumM.size() != route.size() || stepM <= 0) return;
  const auto place = [&](double m) {
    size_t i = static_cast<size_t>(std::upper_bound(cumM.begin(), cumM.end(), m) - cumM.begin());
    i = std::clamp<size_t>(i, 1, route.size() - 1);
    const double f = std::clamp((m - cumM[i - 1]) / std::max(cumM[i] - cumM[i - 1], 1e-9), 0.0, 1.0);
    return LatLon{route[i - 1].lat + (route[i].lat - route[i - 1].lat) * f, route[i - 1].lon + (route[i].lon - route[i - 1].lon) * f};
  };
  const double arm = std::min(4.0, stepM / 2);
  const auto first = static_cast<long>(std::ceil(std::max(fromM, 0.0) / stepM));
  for (long k = std::max(first, 1L); k < first + count; ++k) {
    const double m = static_cast<double>(k) * stepM;
    if (m + arm > cumM.back()) break;
    if (m < arm) continue;
    const LatLon at = place(m), back = place(m - arm), on = place(m + arm);
    const double in = bearingDeg(back, at), away = bearingDeg(at, on);
    if (std::fabs(std::remainder(away - in, 360.0)) > 40.0) continue;
    out.push_back({m, at, bearingDeg(back, on)});
  }
}

}  // namespace dm::map
