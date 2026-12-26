#pragma once
// Where to charge on a long drive, and for how long. The car cannot be asked, so all of it rests on what the driver says of it: how far
// it goes on a full battery, what is in it now and what is always to be kept. That range is spread over the way by what each road takes
// (energy.hpp: hills, fast roads), and 12 in 100 are kept back for cold and wind.
//
// Only chargers whose plug fits and whose power is on the map are planned with. The map does not know whether one works or is free: the
// plan says what day somebody last looked, and gives another charger near each stop where there is one.

#include <memory>
#include <string>
#include <vector>

#include "dm/energy.hpp"
#include "dm/routing_core.hpp"
#include "dm/terrain.hpp"

namespace dm {

struct Charger {
  LatLon pos;
  std::string name, network;
  double kw[3] = {0, 0, 0};  // CCS, CHAdeMO, Type 2: 0 has none, -1 has one of unknown power
  int cars = 0;              // at once; 0 not known
  std::string seen, hours;
};

std::vector<Charger> parseChargers(const std::string& text);

struct BatteryOf {
  double kwh = 60;           // all of it
  double fullM = 0;          // how far that goes, as the driver finds it
  double nowShare = 1.0;     // what is in it
  double reserveShare = 0.15;
  int plug = 0;              // as in Charger::kw; -1 any
  double mostKw = 100;       // what the car takes at the most
};

struct ChargeStop {
  int charger = -1;          // into the list
  int spare = -1;            // another one near it that would do, or -1
  double arriveShare = 0, leaveShare = 0;
  double minutes = 0;        // at the plug
};

struct ChargePlan {
  enum State { NotNeeded, Planned, NoWay } state = NoWay;
  std::vector<ChargeStop> stops;
  double endShare = 0;       // in the battery at the destination
  double driveS = 0, chargeS = 0;
};

// How much of the battery a route takes (1 = all of it).
double shareFor(const Route& route, const BatteryOf& battery, const EnergyModel& model, const Terrain* terrain);

ChargePlan planCharging(const RoutingCore& core, LatLon from, LatLon to, const RouteOptions& options, const std::vector<Charger>& chargers, const BatteryOf& battery,
                        const Terrain* terrain);

}  // namespace dm
