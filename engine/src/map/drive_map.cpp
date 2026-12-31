// What the app tells the map. The picture itself is in drive_map_frame.cpp.
#include "dm/map/drive_map.hpp"

#include <algorithm>
#include <utility>

namespace dm::map {

void DriveMap::setTheme(Theme t) {
  if (theme_.exchange(static_cast<int>(t)) != static_cast<int>(t)) {
    std::lock_guard<std::mutex> l(followMutex_);
    propsNew_ = true;  // the road has other colours
  }
  view_.setTheme(t);
}

void DriveMap::setCarParks(std::shared_ptr<const CarParks> parks) {
  {
    std::lock_guard<std::mutex> l(followMutex_);
    parks_ = parks;
    parkingFor_ = -1;
  }
  view_.setCarParks(parks);
}

void DriveMap::setImmersive(bool guess, bool now, bool bare) {
  view_.setGuessHeights(guess);
  view_.setPlainBuildings(bare);
  immersive_ = now;
  if (wantsLane_.exchange(guess) != guess) {
    std::lock_guard<std::mutex> l(followMutex_);
    layRoute();
    layTraffic();
  }
}

// The route's line on the map and under the car: in the lane to drive in, or down the middle of the road as it is planned. Call it with
// followMutex_ held.
void DriveMap::layRoute() {
  const bool lane = wantsLane_ && road_.known();
  if (!lane && !inLane_) return;  // it is as it was
  std::vector<LatLon> pts = middle_;
  std::vector<double> cum;
  if (lane) road_.inLane(&pts, &cum);
  view_.setRoute(pts, cum);
  follow_.setRoute(pts, cum);
  inLane_ = lane;
  arrowAt_ = -1;
  deckAt_ = -1;
  lastProgress_ = -1;
  propsNew_ = true;
}

// Held again: the slow stretches, on the line as it is now.
void DriveMap::layTraffic() {
  std::vector<MapView::TrafficLine> lines;
  for (const auto& t : trafficOn_) {
    MapView::TrafficLine line;
    line.points = follow_.routeSlice(t[0], t[1]);
    line.startM = t[0];
    line.level = static_cast<int>(t[2]);
    if (line.points.size() >= 2) lines.push_back(std::move(line));
  }
  view_.setTraffic(lines);
}

void DriveMap::setRoute(const std::vector<LatLon>& points) {
  view_.setTurnArrow({});
  arrowAt_ = -1;
  view_.setLaneDeck({});
  deckAt_ = -1;
  std::lock_guard<std::mutex> l(followMutex_);
  middle_ = points;
  road_.setRoute(points);
  trafficOn_.clear();
  inLane_ = true;  // so that it is laid anew
  layRoute();
  markers_.clear();
  decks_.clear();
  nextRoad_.clear();
}

void DriveMap::setLanes(const std::string& text) {
  std::lock_guard<std::mutex> l(followMutex_);
  decks_ = readDecks(text);
  std::vector<RoadRun> runs;
  std::vector<double> gaps;
  readRoads(text, &runs, &gaps);
  road_.setRoads(std::move(runs), std::move(gaps), decks_);
  propsNew_ = true;
  inLane_ = inLane_ || wantsLane_;
  layRoute();
}

void DriveMap::setMarkers(const std::vector<int>& k, const std::vector<double>& a) {
  std::lock_guard<std::mutex> l(followMutex_);
  markers_.clear();
  props_.clear();
  landmarks_.clear();
  propsNew_ = true;
  for (size_t i = 0; i < std::min(k.size(), a.size()); ++i) {
    if (k[i] >= 1000 && k[i] < 4000) {
      props_.push_back({static_cast<SceneItem::Kind>(k[i] / 1000 - 1), a[i], k[i] % 500 / 10.0, k[i] % 1000 >= 500});
      continue;
    }
    if (k[i] >= 5000 && k[i] <= 6000) {
      landmarks_.push_back({a[i], (k[i] - 5500) / 10.0});
      continue;
    }
    const auto at = follow_.routeSlice(a[i] - 0.5, a[i] + 0.5);
    // A new speed limit: 4000 and the limit.
    if (k[i] > 4000 && k[i] < 4200) {
      if (!at.empty()) markers_.push_back({MarkerKind::Limit, a[i], at.back(), std::to_string(k[i] - 4000)});
      continue;
    }
    if (!at.empty()) markers_.push_back({static_cast<MarkerKind>(k[i]), a[i], at.back(), {}});
  }
}

void DriveMap::setPlaces(std::vector<RouteMarker> places) {
  std::lock_guard<std::mutex> l(followMutex_);
  places_ = std::move(places);
}

void DriveMap::setEnds(const std::vector<LatLon>& gates, const std::vector<std::vector<LatLon>>& leads, LatLon place) {
  view_.setLeads(leads);
  std::lock_guard<std::mutex> l(followMutex_);
  place_ = place;
  ends_.clear();
  for (const LatLon& g : gates) ends_.push_back({MarkerKind::WayIn, 0, g, {}});
}

void DriveMap::setNextRoad(std::string name) {
  std::lock_guard<std::mutex> l(followMutex_);
  nextRoad_ = std::move(name);
}

void DriveMap::setTraffic(std::vector<std::array<double, 3>> stretches) {
  std::lock_guard<std::mutex> l(followMutex_);
  trafficOn_ = std::move(stretches);
  layTraffic();
}

void DriveMap::updateCar(const FollowInput& in) {
  driving_ = in.onRoute;
  std::lock_guard<std::mutex> l(followMutex_);
  follow_.update(in);
}

void DriveMap::setZoom(double zoom) {
  std::lock_guard<std::mutex> l(followMutex_);
  follow_.setZoomOverride(zoom);
}

void DriveMap::setBrowse(bool browse, double zoom) {
  std::lock_guard<std::mutex> l(followMutex_);
  browsing_ = browse;
  follow_.setBrowse(browse);
  follow_.setZoomOverride(browse ? zoom : std::nan(""));
}

void DriveMap::setCalm(bool on) {
  std::lock_guard<std::mutex> l(followMutex_);
  follow_.setCalm(on);
}

void DriveMap::setFollowView(FollowView v) {
  std::lock_guard<std::mutex> l(followMutex_);
  follow_.setView(v);
}

void DriveMap::showBox(double south, double west, double north, double east, float topFrac, float bottomFrac, float leftFrac) {
  std::lock_guard<std::mutex> l(viewMutex_);
  exploring_ = false;
  overview_ = true;
  box_[0] = south;
  box_[1] = west;
  box_[2] = north;
  box_[3] = east;
  topFrac_ = topFrac;
  bottomFrac_ = bottomFrac;
  leftFrac_ = leftFrac;
}

void DriveMap::follow() {
  std::lock_guard<std::mutex> l(viewMutex_);
  overview_ = false;
  exploring_ = false;
}

void DriveMap::recentre() {
  std::lock_guard<std::mutex> l(viewMutex_);
  exploring_ = false;
}

void DriveMap::gesture(float x, float y, float dx, float dy, float scale) {
  std::lock_guard<std::mutex> l(viewMutex_);
  if (ready_ && transformView(screen_, x, y, dx, dy, scale)) exploring_ = true;
}

bool DriveMap::pointAt(float x, float y, LatLon* out) const {
  std::lock_guard<std::mutex> l(viewMutex_);
  double wx, wy;
  if (!ready_ || !screen_.unproject(x, y, &wx, &wy)) return false;
  *out = {Camera::latOf(wy / screen_.worldSize), Camera::lonOf(wx / screen_.worldSize)};
  return true;
}

bool DriveMap::screenAt(const std::vector<LatLon>& places, std::vector<std::array<float, 2>>* out) const {
  out->assign(places.size(), {std::nanf(""), std::nanf("")});
  std::lock_guard<std::mutex> l(viewMutex_);
  if (!ready_) return false;
  for (size_t i = 0; i < places.size(); ++i) {
    double x, y;
    if (!screen_.project(Camera::mercX(places[i].lon) * screen_.worldSize, Camera::mercY(places[i].lat) * screen_.worldSize, &x, &y)) continue;
    (*out)[i] = {static_cast<float>(x), static_cast<float>(y)};
  }
  return true;
}

}  // namespace dm::map
