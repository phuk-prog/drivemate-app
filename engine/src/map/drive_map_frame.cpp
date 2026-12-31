// One picture of the map, from start to end: DriveMap::draw has the order.
#include "dm/map/drive_map.hpp"

#include <algorithm>
#include <cmath>
#include <exception>
#include <utility>

namespace dm::map {

bool DriveMap::draw(double t, int width, int height, float density, float centerY, float centerX, const std::vector<float>& cards) {
  Shot f;
  f.t = t;
  f.density = density;
  {
    std::lock_guard<std::mutex> l(followMutex_);
    f.pose = follow_.frame(t);
  }
  f.cam.width = width;
  f.cam.height = height;
  f.cam.centerY = centerY;
  f.cam.centerX = centerX;
  if (f.pose.valid) {
    behindTheCar(f);
    paintLanes(f);
    pointAtTurn(f);
    markBuilding(f);
    // Arrived, or off it for a moment: what was driven stays grey.
    if (f.pose.alongM != lastProgress_ && driving_) {
      view_.setRouteProgress(f.pose.alongM);
      lastProgress_ = f.pose.alongM;
    }
  } else {
    wholeCountry(f);
  }
  chooseView(f);
  fade(f);
  if (standing_ > 0) standOnTheRoad(f);
  view_.setBuildings(raised_);
  view_.setDensity(density);
  keepNamesOff(f, cards);
  putMarkers(f);
  for (const auto& k : marks_.out) labelOptions_.keepClear.push_back(markerBox(k));
  view_.setLabelOptions(labelOptions_);
  try {
    view_.render(f.cam);
  } catch (const std::exception&) {
    // A shader that will not build: leave the frame cleared.
  }
  frame_.fill(view_.labels(), marks_.out);
  return f.pose.valid;
}

void DriveMap::behindTheCar(Shot& f) {
  Camera& cam = f.cam;
  const FollowPose& pose = f.pose;
  cam.lat = pose.pos.lat;
  cam.lon = pose.pos.lon;
  // Where only the UK overview (main roads) covers the car, don't zoom in
  // past what it can show: a street-level view of it is nearly empty.
  const int dataZoom = view_.dataZoomAt(pose.pos.lat, pose.pos.lon);
  cam.zoom = dataZoom > 0 ? std::min(pose.zoom, dataZoom + (immersive_ && dataZoom >= 14 ? 5.2 : 4.5)) : pose.zoom;
  cam.bearingDeg = pose.bearingDeg;
  cam.pitchDeg = pose.pitchDeg;
  view_.setCar(true, pose.pos.lat, pose.pos.lon, pose.headingDeg);
}

// The lanes painted on the road before the next junction, from 400 m before they begin until the car has left them behind.
void DriveMap::paintLanes(Shot& f) {
  const FollowPose& pose = f.pose;
  double& deckEnd = f.deckEnd;
  DeckMesh deck;
  const LaneDeck* shown = nullptr;
  std::unique_lock<std::mutex> l(followMutex_);
  for (const LaneDeck& d : decks_) {
    if (d.toM + 8 < pose.alongM) continue;
    if (d.fromM - pose.alongM > 400) break;
    deckEnd = d.toM;
    shown = &d;
    if (std::fabs(deckEnd - deckAt_) > 0.5) deck = buildDeck(d.twoWay ? follow_.routeSlice(d.fromM, d.toM) : road_.slice(d.fromM, d.toM), d.lanes, d.twoWay);
    break;
  }
  follow_.setClose(immersive_);
  follow_.setLanes(shown && immersive_ ? shown->fromM : -1, shown && immersive_ ? shown->toM : -1);
  l.unlock();
  if (std::fabs(deckEnd - deckAt_) > 0.5) {
    view_.setLaneDeck(deck);
    deckAt_ = deckEnd;
  }
}

// The next turn as an arrow on the route, from about 1 km before it: all the
// way round a roundabout to its exit, and longer when zoomed out (fast roads)
// so it stays easy to see.
void DriveMap::pointAtTurn(Shot& f) {
  const Camera& cam = f.cam;
  const FollowPose& pose = f.pose;
  const double deckEnd = f.deckEnd;
  double turnAt = -1;
  std::vector<LatLon> arrow;
  {
    std::lock_guard<std::mutex> l(followMutex_);
    if (pose.toTurnM >= -20 - pose.turnLengthM && pose.toTurnM < 1000) {
      turnAt = pose.alongM + pose.toTurnM;
      const double scale = std::exp2(std::clamp(17.0 - cam.zoom, 0.0, 2.0));
      // It begins where the painted lanes end: over them it would hide which to be in.
      const bool lanes = deckEnd > 0 && cam.zoom > MapView::kDeckZoom + 0.25 && deckEnd < turnAt + 5 && turnAt - deckEnd < 30 * scale;
      const double from = lanes ? std::max(turnAt - 30 * scale, deckEnd - 3) : turnAt - 30 * scale;
      const double key = std::round(scale * 4) + pose.turnLengthM * 1000 + (lanes ? 0.5 : 0);
      if (std::fabs(turnAt - arrowAt_) > 1 || key != arrowKey_) {
        arrow = follow_.routeSlice(from, turnAt + pose.turnLengthM + 22 * scale);
        arrowKey_ = key;
      }
    }
  }
  if (turnAt < 0 && arrowAt_ >= 0) {
    view_.setTurnArrow({});
    arrowPts_.clear();
    arrowAt_ = -1;
  } else if (!arrow.empty()) {
    view_.setTurnArrow(arrow);
    arrowPts_ = arrow;
    arrowAt_ = turnAt;
  }
  // Buildings with their height, along a plain stretch only: gone well before a turn or painted lanes, and until they are behind.
  f.plain = deckEnd < 0 && pose.toTurnM > 350;
  f.faint = true;
}

// The building that the next turn is told by: it stands out from when it may be said until the car has passed it.
void DriveMap::markBuilding(const Shot& f) {
  const FollowPose& pose = f.pose;
  LatLon mark{std::nan(""), std::nan("")};
  {
    std::lock_guard<std::mutex> l(followMutex_);
    for (const auto& [at, right] : landmarks_) {
      if (pose.alongM < at - 500 || pose.alongM > at + 8) continue;
      double way = 0;
      const LatLon on = road_.place(at, &way);
      mark = destination(on, way + (right > 0 ? 90 : -90), std::fabs(right));
      break;
    }
  }
  view_.setLandmark(mark.lat, mark.lon);
}

// No position yet: the whole UK, flat.
void DriveMap::wholeCountry(Shot& f) {
  Camera& cam = f.cam;
  cam.lat = 54.2;
  cam.lon = -2.8;
  cam.zoom = std::log2(cam.height / 512.0) + 4.3;
  cam.pitchDeg = 0;
  cam.centerY = 0.5;
  view_.setCar(false, 0, 0, 0);
}

// Following the car, the whole route, or wherever a finger has moved it to; and what is raised there.
void DriveMap::chooseView(Shot& f) {
  Camera& cam = f.cam;
  const FollowPose& pose = f.pose;
  const float density = f.density;
  bool &plain = f.plain, &faint = f.faint, &stands = f.stands;
  {
    std::lock_guard<std::mutex> l(viewMutex_);
    if (overview_) {
      // Room for the pin above its point, and for the names of both ends beside them.
      const double side = std::min(48.0 * density, 0.14 * cam.width);
      fitBox(cam, box_[0], box_[1], box_[2], box_[3], topFrac_ * cam.height + 44 * density,
             bottomFrac_ * cam.height + 32 * density, leftFrac_ * cam.width + side, side);
    }
    if (exploring_ && screen_.width == cam.width && screen_.height == cam.height) {
      cam = screen_;
    } else {
      exploring_ = false;
      cam.update();
      screen_ = cam;
      ready_ = true;
    }
    mode_ = static_cast<int>(cameraMode(exploring_, overview_, browsing_, driving_, pose));
    const bool follows = !overview_ && !exploring_ && pose.valid;
    plain = plain && buildings_ && follows;
    // In the immersive view they stay near a turn, but faint enough to see through.
    faint = faint && !plain && buildings_ && immersive_ && follows;
    stands = immersive_ && follows && cam.zoom > 15.9 && cam.pitchDeg > 25;
  }
}

// Buildings and what stands on the road fade in and out over half a second.
void DriveMap::fade(const Shot& f) {
  const double t = f.t;
  const bool plain = f.plain, faint = f.faint, stands = f.stands;
  const auto step = static_cast<float>(std::clamp((t - raisedT_) * 2.0, 0.0, 1.0));
  raisedT_ = t;
  const float raiseTo = plain ? 1.0f : faint ? 0.6f : 0.0f;
  raised_ = raised_ < raiseTo ? std::min(raiseTo, raised_ + step) : std::max(raiseTo, raised_ - step);
  standing_ = stands ? std::min(1.0f, standing_ + step) : std::max(0.0f, standing_ - step);
  view_.setImmersive(standing_);
}

// What stands on the next few hundred metres, made anew every fifty.
void DriveMap::standOnTheRoad(const Shot& f) {
  const Camera& cam = f.cam;
  const FollowPose& pose = f.pose;
  const float density = f.density;
  std::vector<SceneItem> items;
  // Their size goes with the zoom, in steps of a tenth.
  const double zoom = std::round(cam.zoom * 10) / 10;
  const auto stretch = static_cast<int64_t>(pose.alongM / 50) * 1000 + static_cast<int64_t>(zoom * 10);
  std::unique_lock<std::mutex> l(followMutex_);
  if (propsNew_ || stretch != propsAt_) {
    propsNew_ = false;
    propsAt_ = stretch;
    const double metrePx = 512.0 * std::exp2(zoom) / (40075016.7 * std::cos(pose.pos.lat * 3.14159265358979 / 180)), near = MapView::nearness(zoom);
    for (const Prop& p : props_) {
      if (p.alongM < pose.alongM - 40 || p.alongM > pose.alongM + 500) continue;
      double bearing = 0;
      const LatLon at = road_.place(p.alongM, &bearing);
      items.push_back({p.kind, at, bearing, road_.known() ? road_.halfM(p.alongM) : p.halfM, p.oneWay});
    }
    for (const auto& k : markers_) {
      if (k.kind != MarkerKind::Camera || k.alongM < pose.alongM - 40 || k.alongM > pose.alongM + 500) continue;
      double bearing = 0;
      const LatLon at = road_.place(k.alongM, &bearing);
      items.push_back({SceneItem::SpeedCamera, at, bearing, road_.known() ? road_.halfM(k.alongM) : 3.2, false});
    }
    // Clear of the route's line, which is wider than the road until the view is close.
    SceneMesh mesh = buildScene(items, pose.pos, sceneScale(metrePx, density, MapView::routePx(zoom, density) * (1 - near)));
    road_.add(mesh, pose.alongM, static_cast<Theme>(theme_.load()));
    l.unlock();
    view_.setScene(std::move(mesh));
  }
}

// Where names must not go: under the cards, and on the turn arrow.
void DriveMap::keepNamesOff(const Shot& f, const std::vector<float>& cards) {
  const Camera& cam = f.cam;
  const float density = f.density;
  LabelOptions& lo = labelOptions_;
  lo.density = density;
  lo.setStreetNames(streetNames_);
  lo.keepClear.clear();
  for (size_t k = 0; k + 3 < cards.size(); k += 4) lo.keepClear.push_back({cards[k], cards[k + 1], cards[k + 2], cards[k + 3]});
  MarkerOptions& mo = markerOptions_;
  mo.keepClear = lo.keepClear;  // not the arrow, which is next: lights at the turn belong on it
  // Keep road names and numbers off the turn arrow.
  if (!arrowPts_.empty()) {
    float x0 = 1e9f, y0 = 1e9f, x1 = -1e9f, y1 = -1e9f;
    for (const auto& p : arrowPts_) {
      double sx, sy;
      if (!cam.project(Camera::mercX(p.lon) * cam.worldSize, Camera::mercY(p.lat) * cam.worldSize, &sx, &sy))
        continue;
      x0 = std::min(x0, static_cast<float>(sx));
      y0 = std::min(y0, static_cast<float>(sy));
      x1 = std::max(x1, static_cast<float>(sx));
      y1 = std::max(y1, static_cast<float>(sy));
    }
    const float pad = 14 * density;
    if (x1 >= x0) lo.keepClear.push_back({x0 - pad, y0 - pad, x1 + pad, y1 + pad});
  }
}

// Cameras, lights and bumps on the road, and the plate naming the next road.
// Not while the whole route is shown, except the destination.
void DriveMap::putMarkers(const Shot& f) {
  const Camera& cam = f.cam;
  const FollowPose& pose = f.pose;
  const float density = f.density;
  MarkerOptions& mo = markerOptions_;
  mo.density = density;
  mo.carAlongM = pose.alongM;
  // Written over the last frame's, whose texts have their room already.
  std::vector<RouteMarker>& marks = shownMarkers_;
  size_t n = 0;
  auto show = [&](MarkerKind kind, double alongM, LatLon pos, const std::string& text) {
    if (n == marks.size()) marks.emplace_back();
    RouteMarker& to = marks[n++];
    to.kind = kind;
    to.alongM = alongM;
    to.pos = pos;
    to.text = text;
  };
  bool overview;
  {
    std::lock_guard<std::mutex> v(viewMutex_);
    overview = overview_;
  }
  std::lock_guard<std::mutex> l(followMutex_);
  for (const auto& k : markers_) {
    // The light itself stands there: no picture of one as well.
    if (k.kind == MarkerKind::Signal && standing_ > 0.5f && k.alongM - pose.alongM < 200) continue;
    if (!overview || k.kind == MarkerKind::Destination) show(k.kind, k.alongM, k.kind == MarkerKind::Destination && !std::isnan(place_.lat) ? place_ : k.pos, k.text);
  }
  if (!overview && !driving_ && cam.zoom > 12.5)
    for (const auto& k : places_) show(k.kind, k.alongM, k.pos, k.text);
  if (cam.zoom > 14.5)
    for (const auto& k : ends_) show(k.kind, k.alongM, k.pos, k.text);
  // A P on each car park that is open to all or for customers, close up. Not at speed: nobody parks there.
  if (parks_ && cam.zoom > 16.2 && !(driving_ && raised_ > 0.9f && cam.zoom < 17.6)) {
    const auto cell = static_cast<int64_t>(std::floor(cam.lat * 400)) * 1'000'000 + static_cast<int64_t>(std::floor(cam.lon * 250));
    if (cell != parkingFor_) {
      parkingFor_ = cell;
      parking_.clear();
      for (const CarPark& c : parks_->in(cam.lat - 0.004, cam.lon - 0.0065, cam.lat + 0.004, cam.lon + 0.0065)) {
        if (c.entrance || c.who == CarPark::Private || c.kind == CarPark::Street || (c.corners.size() >= 3 && c.groundM2 < 350)) continue;
        LatLon at{0, 0};
        for (const LatLon& p : c.corners) at.lat += p.lat / static_cast<double>(c.corners.size()), at.lon += p.lon / static_cast<double>(c.corners.size());
        parking_.push_back({MarkerKind::Parking, 0, at, {}});
      }
    }
    for (const auto& k : parking_) show(k.kind, k.alongM, k.pos, k.text);
  }
  if (!overview && !nextRoad_.empty() && pose.toTurnM > 0 && pose.toTurnM < 500) {
    const double scale = std::exp2(std::clamp(17.0 - cam.zoom, 0.0, 2.0));
    const double at = pose.alongM + pose.toTurnM + pose.turnLengthM + 70 * scale;
    LatLon p;
    if (follow_.placeOn(at, &p)) show(MarkerKind::NextRoad, at, p, nextRoad_);
  }
  marks.resize(n);
  placeMarkers(cam, marks, mo, marks_);
}

}  // namespace dm::map
