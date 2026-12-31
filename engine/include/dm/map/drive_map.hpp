#pragma once
// The map as the app shows it: the view behind the car with its route, turn arrow, painted lanes, markers and names, the whole route, or
// wherever a finger has moved it to. The app tells it what there is; draw() makes one picture of it.
//
// draw() and what it draws on top (labels()) belong to the drawing thread; everything else may come from any thread.

#include <array>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

#include "dm/car_parks.hpp"
#include "dm/map/follow.hpp"
#include "dm/map/label_frame.hpp"
#include "dm/map/lane_deck.hpp"
#include "dm/map/map_view.hpp"
#include "dm/map/road_view.hpp"
#include "dm/map/route_markers.hpp"
#include "dm/map/scene.hpp"

namespace dm::map {

class DriveMap {
 public:
  // The renderer itself: map files, colours, pictures from above and whatever else needs nothing of the drive.
  MapView& view() { return view_; }

  // ---- how it looks
  void setTheme(Theme t);
  void setCarParks(std::shared_ptr<const CarParks> parks);
  // guess: buildings without a known height get a usual one; the tiles are built again when it changes. now: lights, crossings and
  // bridges are drawn. bare: no trees and no windows.
  void setImmersive(bool guess, bool now, bool bare);
  void setBuildings(bool on) { buildings_ = on; }  // may be drawn with their height: not while the phone is hot
  void setStreetNames(bool on) { streetNames_ = on; }

  // ---- the route and what is on it
  void setRoute(const std::vector<LatLon>& points);  // empty: none
  void setLanes(const std::string& text);            // as writeDecks and writeRoads have them
  // Kinds (MarkerKind, and the numbers of nativeRouteMarkers) and metres along the route. After setRoute.
  void setMarkers(const std::vector<int>& kinds, const std::vector<double>& alongM);
  void setPlaces(std::vector<RouteMarker> places);  // round about, not on the route
  // The ways into the car parks at its end, lines of dots, and the place itself for its pin (NaN: the end of the route).
  void setEnds(const std::vector<LatLon>& gates, const std::vector<std::vector<LatLon>>& leads, LatLon place);
  void setNextRoad(std::string name);  // for the plate after the next turn; "" for none
  void setTraffic(std::vector<std::array<double, 3>> stretches);  // from, to, level

  // ---- where the car is and what is shown
  void updateCar(const FollowInput& in);
  void setZoom(double zoom);                // NaN: its own
  void setBrowse(bool browse, double zoom);  // looking around (Home): flatter and at a fixed zoom
  void setCalm(bool on);
  void setFollowView(FollowView v);
  // This box flat and north-up inside what the cards leave free: top and bottom as fractions of the height, left of the width.
  void showBox(double south, double west, double north, double east, float topFrac, float bottomFrac, float leftFrac);
  void follow();    // back to the car, from the box or a finger
  void recentre();  // back from a finger only
  void gesture(float x, float y, float dx, float dy, float scale);
  bool pointAt(float x, float y, LatLon* out) const;
  // Where a place is on the screen; NaN behind the viewer. False before the first picture.
  bool screenAt(const std::vector<LatLon>& places, std::vector<std::array<float, 2>>* out) const;
  int mode() const { return mode_; }  // CameraMode of the last picture

  // ---- the picture
  // At time t (seconds). cards: x0, y0, x1, y1, ... in pixels, where names must not go. False: there is no position yet.
  bool draw(double t, int width, int height, float density, float centerY, float centerX, const std::vector<float>& cards);
  const LabelFrame& labels() const { return frame_; }  // what the app draws on top of the last one

 private:
  // One picture, as it goes through the parts of draw().
  struct Shot {
    double t = 0;
    float density = 1;
    FollowPose pose;
    Camera cam;
    double deckEnd = -1;  // where the painted lanes that are shown end (-1 none)
    bool plain = false;   // nothing to do for a while: buildings stand up
    bool faint = false;   // they may, but to be seen through
    bool stands = false;  // lights, crossings and bridges are drawn
  };
  void behindTheCar(Shot& f);
  void paintLanes(Shot& f);
  void pointAtTurn(Shot& f);
  void markBuilding(const Shot& f);
  void wholeCountry(Shot& f);
  void chooseView(Shot& f);
  void fade(const Shot& f);
  void standOnTheRoad(const Shot& f);
  void keepNamesOff(const Shot& f, const std::vector<float>& cards);
  void putMarkers(const Shot& f);

  void layRoute();
  void layTraffic();

  MapView view_;
  std::atomic<int> theme_{1}, mode_{0};
  std::atomic<bool> streetNames_{true}, driving_{false}, browsing_{false}, buildings_{true};
  std::atomic<bool> wantsLane_{false};  // the immersive view is on, warm or not
  std::atomic<bool> immersive_{false};  // wanted, and the phone is cool enough

  struct Prop {
    SceneItem::Kind kind;
    double alongM, halfM;
    bool oneWay;
  };
  std::mutex followMutex_;  // for all of these:
  FollowCamera follow_;
  RoadView road_;                                     // the road under the route
  std::vector<LatLon> middle_;                        // the route as planned, down the middle of its roads
  bool inLane_ = false;                               // its line is drawn in the lane to drive in
  std::vector<std::array<double, 3>> trafficOn_;      // from, to, level
  std::vector<LaneDeck> decks_;                       // lanes to draw on the road
  std::vector<RouteMarker> markers_, places_, ends_;  // on the route; round about; ways into car parks at its end
  std::shared_ptr<const CarParks> parks_;
  LatLon place_{std::nan(""), 0};  // where the pin stands: the place itself, not where the road to it ends; NaN: there
  std::vector<Prop> props_;        // what stands on the road
  std::vector<std::pair<double, double>> landmarks_;  // how far along, and how far to the right
  bool propsNew_ = false;
  std::string nextRoad_;

  mutable std::mutex viewMutex_;  // for all of these:
  bool overview_ = false;         // a box to show flat, instead of following the car
  bool ready_ = false, exploring_ = false;
  Camera screen_;
  double box_[4] = {0, 0, 0, 0};  // south, west, north, east
  float topFrac_ = 0, bottomFrac_ = 0, leftFrac_ = 0;

  // Drawing thread only. The lists are kept from picture to picture, so that one asks for no memory.
  LabelFrame frame_;
  LabelOptions labelOptions_;
  MarkerOptions markerOptions_;
  MarkerWork marks_;
  std::vector<RouteMarker> shownMarkers_;
  std::vector<RouteMarker> parking_;  // the car parks round about, and what they were looked up for
  int64_t parkingFor_ = -1;
  std::vector<LatLon> arrowPts_;  // to keep names off it
  double arrowAt_ = -2;           // the turn the arrow is drawn for (-1 none)
  double arrowKey_ = 0;           // its length (zoom), to redraw when it changes
  double deckAt_ = -1;            // where the painted lanes that are drawn end (-1 none)
  double lastProgress_ = -1;
  int64_t propsAt_ = -1;                 // the stretch they are drawn for
  float raised_ = 0, standing_ = 0;      // how plain buildings are now, and what stands on the road
  double raisedT_ = 0;
};

}  // namespace dm::map
