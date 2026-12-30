#pragma once
// The road of the route as it really is, for the immersive view close up: as wide as its lanes, widening where they begin, with the paint
// that is on it, and the route's line in the lane to drive in. All of it in the colours and widths that every other road has there, so that
// nothing looks laid on top. Needs only what the map says: a road whose lanes are not known is as wide as the others of its class.

#include <string>
#include <vector>

#include "dm/geo.hpp"
#include "dm/guidance.hpp"
#include "dm/map/scene.hpp"
#include "dm/map/style.hpp"

namespace dm::map {

class RoadView {
 public:
  void setRoute(const std::vector<LatLon>& points);
  void setRoads(std::vector<RoadRun> runs, std::vector<double> gapsAtM, std::vector<LaneDeck> decks);
  bool known() const { return !runs_.empty() && points_.size() >= 2; }

  // The route's line in the lane to drive in, and how far along the route each of its points is.
  void inLane(std::vector<LatLon>* points, std::vector<double>* cum) const;
  // The middle of the road there, and the way it goes.
  LatLon place(double alongM, double* bearingDeg = nullptr) const;
  std::vector<LatLon> slice(double fromM, double toM) const;
  // From its middle to its edge.
  double halfM(double alongM) const;
  // The road from a little behind to a good way ahead.
  void add(SceneMesh& mesh, double alongM, Theme theme) const;

 private:
  struct Here {
    int lanes = 0, ours = 0;  // in all, and those that go our way; 0: not known
    bool oneWay = false, ring = false;
    double half = 3;
    double shift = 0;  // the road's middle, to the right of the line on the map
    int cls = 1;
    const LaneDeck* deck = nullptr;
  };
  Here at(double alongM) const;
  LatLon onLine(double alongM) const;
  double laneAt(double alongM) const;    // metres right of the middle where to drive, before it is smoothed
  double steady(double alongM, double (RoadView::*of)(double) const, double reach) const;
  double rawHalf(double alongM) const { return at(alongM).half; }
  double rawShift(double alongM) const { return at(alongM).shift; }

  std::vector<LatLon> points_;
  std::vector<double> cum_, gaps_;
  std::vector<RoadRun> runs_;
  bool shifted_ = false;
  std::vector<LaneDeck> decks_;
};

// As text, with the lanes (writeDecks): the map reads both from it.
std::string writeRoads(const std::vector<RoadRun>& runs, const std::vector<double>& gapsAtM);
void readRoads(const std::string& text, std::vector<RoadRun>* runs, std::vector<double>* gapsAtM);

}  // namespace dm::map
