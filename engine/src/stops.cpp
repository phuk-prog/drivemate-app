#include "dm/stops.hpp"

#include <algorithm>
#include <cmath>
#include <numeric>

namespace dm {

namespace {
constexpr int kNear = 12;          // real times to this many of the nearest places by straight line; the others are estimated
constexpr double kNoWayS = 1e7;
}  // namespace

StopOrder bestOrder(const RoutingCore& core, LatLon from, const std::vector<LatLon>& stops, LatLon to, const RouteOptions& options) {
  const int n = static_cast<int>(stops.size()), all = n + 2;
  StopOrder out;
  out.order.resize(static_cast<size_t>(n));
  std::iota(out.order.begin(), out.order.end(), 0);

  // Places: 0 the start, 1..n the stops, n+1 the end.
  auto place = [&](int i) { return i == 0 ? from : i <= n ? stops[static_cast<size_t>(i - 1)] : to; };
  std::vector<double> t(static_cast<size_t>(all * all), -1.0);
  RouteOptions o = options;
  o.wanted = 1;
  o.headingDeg = std::nan("");
  o.live = nullptr;
  auto real = [&](int a, int b) {
    double& c = t[static_cast<size_t>(a * all + b)];
    if (c >= 0) return c;
    if (distanceM(place(a), place(b)) < 1.0) return c = 0.0;
    try {
      const Route r = core.routes(place(a), place(b), o).front();
      c = r.seconds;
    } catch (const RoutingError&) {
      c = kNoWayS;
    }
    return c;
  };
  for (int i = 0; i <= n; ++i) {
    std::vector<int> near;
    for (int j = 1; j < all; ++j)
      if (j != i) near.push_back(j);
    std::sort(near.begin(), near.end(), [&](int a, int b) { return distanceM(place(i), place(a)) < distanceM(place(i), place(b)); });
    if (static_cast<int>(near.size()) > kNear) near.resize(kNear);
    for (const int j : near) real(i, j);
    real(i, i + 1);
  }
  // The rest: the straight line at the slow end of what the real ones made of theirs.
  std::vector<double> pace;
  for (int i = 0; i < all; ++i)
    for (int j = 0; j < all; ++j) {
      const double c = t[static_cast<size_t>(i * all + j)], d = distanceM(place(i), place(j));
      if (c > 0 && c < kNoWayS && d > 200) pace.push_back(c / d);
    }
  std::sort(pace.begin(), pace.end());
  const double each = pace.empty() ? 0.1 : pace[pace.size() * 3 / 4];
  auto cost = [&](int a, int b) {
    const double c = t[static_cast<size_t>(a * all + b)];
    return c >= 0 ? c : distanceM(place(a), place(b)) * each;
  };
  auto whole = [&](const std::vector<int>& p, auto&& leg) {
    double sum = 0;
    int at = 0;
    for (const int k : p) sum += leg(at, k), at = k;
    return sum + leg(at, n + 1);
  };

  std::vector<int> given(static_cast<size_t>(n));
  std::iota(given.begin(), given.end(), 1);

  // Moves that make it shorter, until there are none: a run of up to three stops put elsewhere, or a stretch driven the other way.
  auto improve = [&](std::vector<int> p) {
    double best = whole(p, cost);
    for (bool better = true; better;) {
      better = false;
      for (int i = 0; i < n; ++i) {
        for (int len = 1; len <= 3 && i + len <= n; ++len)
          for (int j = 0; j <= n - len; ++j) {
            if (j == i) continue;
            std::vector<int> q = p;
            const std::vector<int> run(q.begin() + i, q.begin() + i + len);
            q.erase(q.begin() + i, q.begin() + i + len);
            q.insert(q.begin() + j, run.begin(), run.end());
            if (const double c = whole(q, cost); c < best - 0.5) p = q, best = c, better = true;
          }
        for (int j = i + 2; j <= n; ++j) {
          std::vector<int> q = p;
          std::reverse(q.begin() + i, q.begin() + j);
          if (const double c = whole(q, cost); c < best - 0.5) p = q, best = c, better = true;
        }
      }
    }
    return p;
  };
  // Two beginnings: as given, and always on to the nearest.
  std::vector<int> greedy, left = given;
  for (int at = 0; !left.empty();) {
    const auto k = std::min_element(left.begin(), left.end(), [&](int a, int b) { return cost(at, a) < cost(at, b); });
    greedy.push_back(at = *k);
    left.erase(k);
  }
  out.wasS = whole(given, real);
  out.nowS = out.wasS;
  for (const auto& begin : {given, greedy}) {
    const std::vector<int> p = improve(begin);
    // Judged by real times only.
    if (const double c = whole(p, real); c < out.nowS - 1.0) {
      out.nowS = c;
      for (int i = 0; i < n; ++i) out.order[static_cast<size_t>(i)] = p[static_cast<size_t>(i)] - 1;
    }
  }
  return out;
}

}  // namespace dm
