#include "dm/miss_cost.hpp"

#include <algorithm>

namespace dm {

std::optional<double> missCostS(const RoutingCore& core, const MissAsk& a) {
  LiveLine shut;
  shut.points = a.taken;
  shut.closed = true;
  const std::shared_ptr<const LiveRoads> only = core.liveRoads({shut});
  if (!only || only->closed.empty()) return std::nullopt;
  auto live = std::make_shared<LiveRoads>(a.live && a.live->core == only->core ? *a.live : LiveRoads{});
  live->core = only->core;
  for (const auto& [road, ms] : only->extraMs) live->extraMs[road] = std::max(live->extraMs.count(road) ? live->extraMs[road] : 0, ms);
  live->closed.insert(only->closed.begin(), only->closed.end());
  RouteOptions o = a.options;
  o.headingDeg = a.headingDeg;
  o.live = live;
  o.liveEffort = 60'000;
  o.departUtcS = 0;
  try {
    const Route r = core.routes(a.from, a.to, o).front();
    if (r.closed) return std::nullopt;
    // It took the turn all the same: the road could not be shut.
    for (size_t i = 0; i < std::min<size_t>(r.nodeIds.size(), 6); ++i)
      if (a.takenNode != 0 && r.nodeIds[i] == a.takenNode) return std::nullopt;
    return std::max(0.0, r.seconds + r.liveDelayS - a.restS);
  } catch (const RoutingError&) {
    return std::nullopt;
  }
}

}  // namespace dm
