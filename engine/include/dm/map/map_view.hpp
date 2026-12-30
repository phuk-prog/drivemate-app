#pragma once
// The map on screen: OpenGL ES 3.0 drawing of the map files, the route line
// and the car. Create, render and destroy it on the GL thread. Tiles load on
// a background thread; a frame draws whatever is ready (a parent tile stands
// in for one still loading).

#include <memory>
#include <string>
#include <vector>

#include "dm/car_parks.hpp"
#include "dm/geo.hpp"
#include "dm/map/camera.hpp"
#include "dm/map/labels.hpp"
#include "dm/map/lane_deck.hpp"
#include "dm/map/scene.hpp"
#include "dm/map/style.hpp"
#include "dm/traffic.hpp"

namespace dm::map {

using dm::LatLon;

class MapView {
 public:
  MapView();
  ~MapView();
  MapView(const MapView&) = delete;
  MapView& operator=(const MapView&) = delete;

  // Map files, lowest priority first (world outline, UK base, then regions).
  // Safe from any thread.
  void addSource(const std::string& path);
  void addSourceFd(int fd, int64_t offset, int64_t length);  // e.g. an APK asset
  void clearSources();

  void setTheme(Theme t);
  // Screen pixels per dp: the route and roads are drawn to a size the driver
  // sees, not a number of pixels, so they are as clear on a sharp phone.
  void setDensity(float density);
  // The most detailed zoom any map file has at this point (10 for the UK
  // overview, 14 in a downloaded region, 0 with none).
  int dataZoomAt(double lat, double lon) const;
  // `cum`: how far along the route each point is, where that is not the way between them (road_view.hpp); empty: it is.
  void setRoute(const std::vector<LatLon>& points, std::vector<double> cum = {});  // empty: no route
  void setRouteProgress(double metresDone);
  // The place driven to: the building it is in, if it is in one, stands out close to. NaN: none.
  void setTarget(double lat, double lon);
  // Other routes to choose from (the route preview), drawn grey under the route.
  void setAlternatives(const std::vector<std::vector<LatLon>>& routes);
  // Heights of buildings (heights.hpp), for the tiles built from now on; "" or a file that is no good: none.
  void setHeights(const std::string& path);
  // Car parks, drawn close up; null: none. The tiles are built again.
  void setCarParks(std::shared_ptr<const CarParks> parks);
  // The ground between the car and the road that the route begins on, and from its end to the place itself: dots, because no road is known there.
  void setLeads(const std::vector<std::vector<LatLon>>& lines);
  // The heights of the ground (dm/terrain.hpp): hills are shaded, lit from the north-west as on a paper map. Missing: it is flat.
  void setTerrain(const std::string& path);
  // Pictures of the ground from above, laid over the fields and the water and under the roads. Off: none are drawn or wanted.
  // The engine says which it would like (z, x, y and so on, at most a few dozen); whoever has them hands them in as RGBA.
  void setPictures(bool on);
  std::vector<int> wantedPictures() const;
  void addPicture(int z, int x, int y, int width, int height, std::vector<uint8_t> rgba);
  // How plain the buildings with a height are, 0 (not drawn) to 1. They are see-through, under the route and only close to.
  // What stands for the car: 0 an arrow, 1 a car, 2 a van, 3 a motorbike, seen from above.
  void setCarIcon(int icon);
  void setBuildings(float strength);
  // Without trees and windows: less to draw, for a phone that is getting warm.
  void setPlainBuildings(bool on);
  // The landmark that the next turn is told by ("after the petrol station"): its building stands out. NaN: none.
  void setLandmark(double lat, double lon);
  // The immersive view (scene.hpp). Buildings without a known height get a usual one; the tiles are built again when this changes.
  void setGuessHeights(bool on);
  // How plain what stands on the road is, and the bridges over it: 0 (not drawn) to 1.
  void setImmersive(float strength);
  // Traffic lights and crossings on the next stretch of the route. The bridges come from the map itself.
  void setScene(SceneMesh mesh);
  // How wide the route's line is on the screen, in pixels.
  static double routePx(double zoom, double density);
  // How far the immersive view is on the way from the map to the road as it is: 0 to 1, by the zoom.
  static double nearness(double zoom);
  // The next turn drawn on the route as a white arrow (the route from a little
  // before the turn to a little after, the head at the end); empty: none.
  void setTurnArrow(const std::vector<LatLon>& points);
  // The lanes painted on the road before the next junction, drawn close to and on top of the route; an empty mesh: none.
  void setLaneDeck(const DeckMesh& deck);
  // From this zoom the lanes are drawn (they fade in over the half zoom after it).
  static constexpr double kDeckZoom = 16.3;
  // Live traffic: stretches of the route recoloured, orange (level 1) or dark
  // red (level 2). `startM`: where the stretch starts along the route.
  struct TrafficLine {
    std::vector<LatLon> points;
    double startM = 0;
    int level = 1;
  };
  void setTraffic(const std::vector<TrafficLine>& lines);          // greys out the part driven
  // Slow, stopped and closed roads round about, drawn on the roads and under the route.
  void setRoadTraffic(const std::vector<FlowLine>& lines);
  void setCar(bool visible, double lat, double lon, double headingDeg);

  // Draws one frame. `cam` must be update()d. Returns true when every tile
  // needed was ready (a snapshot can wait for that).
  bool render(const Camera& cam);
  // The labels for the last frame, for the app to draw on top.
  const std::vector<ScreenLabel>& labels() const;
  void setLabelOptions(const LabelOptions& o);

  // The GL context was lost (Android may drop it when the app is paused):
  // forget every GL object without deleting it. The next render starts again.
  // [who]: whose new context it is (any number but 0), so that the one before can still tidy up its own: see leave.
  void contextLost(int64_t who = 0);
  // GL thread of [who], its context still current: takes what it has on the GPU away. The driver need not do it by itself.
  void leave(int64_t who);

  // Blocks until the background loader is idle (tests and snapshots).
  void waitIdle();

  struct Stats {
    int tilesWanted = 0, tilesDrawn = 0, tilesFallback = 0, cached = 0;
    double geometryMb = 0;
  };
  Stats stats() const;

 private:
  struct Impl;
  std::unique_ptr<Impl> d_;
};

}  // namespace dm::map
