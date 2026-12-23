#pragma once
// How long a drive really takes, offline: the road at the speed people drive it
// when it is clear, plus the usual delay for the roads and the time of day.
//
// The free speeds and the delays are set so that, over the UK test routes, the
// average speeds come out at the Department for Transport's measured ones for
// Great Britain, year to March 2026: 17.6 mph on urban A roads, 34.4 mph on
// rural A roads, 56.6 mph on motorways and trunk roads. `dm_eta_eval` checks it.

#include <vector>

#include "dm/guidance.hpp"
#include "dm/routing_core.hpp"

namespace dm {

// The usual delay for this time against the all-day average (1). `weekday`: 0
// Monday to 6 Sunday; `hour`: 0 to 24, local time. From the same statistics:
// weekday delay is 1.16 times the average from 7 to 10, 1.08 to 16, 1.35 to 19,
// and 0.44 overnight. They have no weekend figures: weekends are an estimate.
double typicalBusyness(int weekday, double hour);

// Clear roads, for adding a live traffic delay to (which is counted from there).
constexpr double kQuietRoads = 0.44;

// This driver's pace from how their last drives went, each the real time over
// ours for the same road. 1 until there are eight; an odd drive
// does not count.
double learnedPace(const std::vector<double>& ratios);

// Seconds from the start at each point of the route.
std::vector<double> driveTiming(const Route& r, const Guidance& g, const TripConditions& c = {});

}  // namespace dm
