#pragma once
// Driving with no destination: which road the car is on, its limit, and the cameras further along the same road.
//
// There is no route, so nothing here says where to go or when the car will arrive. It says only what holds for the road the car is
// surely on: with two roads that fit as well, it keeps the one it was on or says nothing. Cameras are looked for by following that
// road ahead, in the direction driven, until it is no longer clear which way it goes on: one on a bridge over it, or on the other
// carriageway, is not on it.

#include <memory>
#include <string>
#include <vector>

#include "dm/gps_filter.hpp"
#include "dm/guidance.hpp"
#include "dm/road_rules.hpp"
#include "dm/roadside.hpp"
#include "dm/routing_core.hpp"
#include "dm/way_tags.hpp"
#include "dm/wrong_way.hpp"

namespace dm {

struct FreeDriveState {
  bool sure = false;       // the car is on this road, and nothing else fits as well
  std::string name, ref;
  RefStyle refStyle = RefStyle::None;
  int limitMph = 0;        // 0: not known
  LatLon place;            // on the road
  double nextCameraM = -1.0;  // along the road, or -1
  bool averageCameras = false;  // that camera begins an average-speed section
  std::vector<Roadside::Passed> spots;  // what else is ahead on this road, the nearest of each kind; `atM`: from the car
  bool wrongWay = false;   // along a one-way road against its traffic, as far as can be told
  std::vector<std::string> say;
};

struct FreeDriveConfig {
  double maxOffM = 22.0;     // further from every road than this: on none
  double clearByM = 7.0;     // another road must be this much further away, to be sure
  double lookAheadM = 900.0;
  double minPromptGapS = 6.0;
  double speechLeadS = 0.0;
  bool warnCameras = true;
};

class FreeDrive {
 public:
  FreeDrive(const RoutingCore& core, const TagSource& tags, std::shared_ptr<const Roadside> roadside, FreeDriveConfig cfg = {})
      : core_(core), tags_(tags), roadside_(std::move(roadside)), cfg_(cfg) {}

  void setVehicle(const Vehicle& v) { vehicle_ = v; }
  void setSpeech(double leadS, bool cameras) { cfg_.speechLeadS = leadS, cfg_.warnCameras = cameras; }
  FreeDriveState update(const GpsEstimate& est);

 private:
  // The road ahead of the car as a line, as far as it is clear which way it goes on.
  Route ahead(const RoutingCore::OnPiece& on) const;
  int64_t wayOf(int32_t state) const;
  bool sameRoad(int64_t a, int64_t b) const;

  const RoutingCore& core_;
  const TagSource& tags_;
  std::shared_ptr<const Roadside> roadside_;
  FreeDriveConfig cfg_;
  Vehicle vehicle_;
  WrongWay wrongWay_;
  FreeDriveState last_;
  int64_t way_ = 0;        // the road it is taken to be on
  int64_t other_ = 0;      // and the one that has fitted better lately, for so many fixes
  int otherFits_ = 0;
  double promptT_ = -1e9;
  std::vector<LatLon> said_;  // cameras told of, the last few
};

}  // namespace dm
