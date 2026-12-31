// JNI bridge for the map (com.drivemate.app.map.MapEngine). Rendering calls
// come from the GL thread; the rest from any thread.

#include <jni.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <mutex>
#include <string>
#include <vector>

#include "dm/map/follow.hpp"
#include "dm/map/label_frame.hpp"
#include "dm/map/map_view.hpp"
#include "dm/map/route_markers.hpp"
#include "dm/map/road_view.hpp"
#include "dm/map/scene.hpp"

namespace {

struct MapHolder {
  dm::map::MapView view;
  std::mutex followMutex;
  dm::map::FollowCamera follow;
  // GL thread only: kept from frame to frame, so that a frame asks for no memory.
  dm::map::LabelFrame frame;                 // what the app draws on top
  dm::map::LabelOptions labelOptions;
  std::atomic<bool> streetNames{true};
  std::vector<dm::map::RouteMarker> places;  // round about, not on the route; under followMutex
  std::shared_ptr<const dm::CarParks> parks;
  std::vector<dm::map::RouteMarker> ends;    // ways into car parks at the end of the route, under followMutex
  std::vector<dm::map::RouteMarker> parking;  // drawing thread only: the car parks round about, and what they were looked up for
  int64_t parkingFor = -1;
  dm::LatLon place{std::nan(""), 0};         // where the pin stands: the place itself, not where the road to it ends; NaN: there. Under followMutex
  dm::map::MarkerOptions markerOptions;
  dm::map::MarkerWork marks;
  std::vector<dm::map::RouteMarker> shownMarkers;
  std::vector<float> keepClear;
  std::vector<dm::map::RouteMarker> markers;  // on the route; under followMutex
  std::vector<dm::LaneDeck> decks;            // lanes to draw on the road; under followMutex
  struct Prop {
    dm::map::SceneItem::Kind kind;
    double alongM, halfM;
    bool oneWay;
  };
  std::vector<Prop> props;                    // what stands on the road; under followMutex
  std::vector<std::pair<double, double>> landmarks;  // how far along, and how far to the right; under followMutex
  bool propsNew = false;                      // under followMutex
  int64_t propsAt = -1;                       // GL thread only: the stretch they are drawn for
  dm::map::RoadView road;                     // the road under the route; under followMutex
  std::vector<dm::LatLon> middle;             // the route as planned, down the middle of its roads; under followMutex
  bool inLane = false;                        // its line is drawn in the lane to drive in; under followMutex
  std::vector<std::array<double, 3>> trafficOn;  // from, to, level; under followMutex
  double deckAt = -1;                         // GL thread only: where the one drawn ends (-1 none)
  std::string nextRoad;                       // named on the plate after the turn; under followMutex
  double lastProgress = -1;
  double arrowAt = -2;  // the turn the arrow is drawn for (-1 none)
  double arrowKey = 0;  // its length (zoom), to redraw when it changes
  std::vector<dm::LatLon> arrowPts;  // GL thread only: to keep labels off it
  // Overview (route preview): a box to show flat, instead of following the car.
  std::mutex viewMutex;
  bool overview = false;
  std::atomic<int> mode{0};                 // dm::map::CameraMode of the last picture
  std::atomic<bool> driving{false}, browsing{false};
  dm::map::Camera screen;
  bool ready = false, exploring = false;
  double box[4] = {0, 0, 0, 0};  // south, west, north, east
  float topFrac = 0, bottomFrac = 0, leftFrac = 0;
  std::atomic<bool> buildings{true};  // may be drawn with their height: not while the phone is hot
  float raised = 0;                   // GL thread only: how plain they are now, and when that was
  double raisedT = 0;
  std::atomic<int> theme{1};
  std::atomic<bool> wantsLane{false};  // the immersive view is on, warm or not
  std::atomic<bool> immersive{false};  // wanted, and the phone is cool enough
  float standing = 0;                  // GL thread only: how plain what stands on the road is
};

MapHolder* holder(jlong h) { return reinterpret_cast<MapHolder*>(h); }

jstring errorOrNull(JNIEnv* env, const std::string& e) { return e.empty() ? nullptr : env->NewStringUTF(e.c_str()); }

}  // namespace

namespace {
// The route's line on the map and under the car: in the lane to drive in, or down the middle of the road as it is planned. Call it with
// followMutex held.
void layRoute(MapHolder* m) {
  const bool lane = m->wantsLane && m->road.known();
  if (!lane && !m->inLane) return;  // it is as it was
  std::vector<dm::LatLon> pts = m->middle;
  std::vector<double> cum;
  if (lane) m->road.inLane(&pts, &cum);
  m->view.setRoute(pts, cum);
  m->follow.setRoute(pts, cum);
  m->inLane = lane;
  m->arrowAt = -1;
  m->deckAt = -1;
  m->lastProgress = -1;
  m->propsNew = true;
}

// Held again: the slow stretches, on the line as it is now.
void layTraffic(MapHolder* m) {
  std::vector<dm::map::MapView::TrafficLine> lines;
  for (const auto& t : m->trafficOn) {
    dm::map::MapView::TrafficLine line;
    line.points = m->follow.routeSlice(t[0], t[1]);
    line.startM = t[0];
    line.level = static_cast<int>(t[2]);
    if (line.points.size() >= 2) lines.push_back(std::move(line));
  }
  m->view.setTraffic(lines);
}
}  // namespace

extern "C" {

JNIEXPORT jlong JNICALL Java_com_drivemate_app_map_MapEngine_nativeCreate(JNIEnv*, jclass) {
  return reinterpret_cast<jlong>(new MapHolder());
}

JNIEXPORT void JNICALL Java_com_drivemate_app_map_MapEngine_nativeDestroy(JNIEnv*, jclass, jlong h) {
  MapHolder* m = holder(h);
  m->view.contextLost();  // the GL context goes with the view; nothing to delete here
  delete m;
}

JNIEXPORT jstring JNICALL Java_com_drivemate_app_map_MapEngine_nativeAddFile(JNIEnv* env, jclass, jlong h, jstring path) {
  const char* p = env->GetStringUTFChars(path, nullptr);
  std::string err;
  try {
    holder(h)->view.addSource(p);
  } catch (const std::exception& e) {
    err = e.what();
  }
  env->ReleaseStringUTFChars(path, p);
  return errorOrNull(env, err);
}

JNIEXPORT jstring JNICALL Java_com_drivemate_app_map_MapEngine_nativeAddFd(JNIEnv* env, jclass, jlong h, jint fd,
                                                                          jlong offset, jlong length) {
  std::string err;
  try {
    holder(h)->view.addSourceFd(fd, offset, length);
  } catch (const std::exception& e) {
    err = e.what();
  }
  return errorOrNull(env, err);
}

JNIEXPORT void JNICALL Java_com_drivemate_app_map_MapEngine_nativeClearFiles(JNIEnv*, jclass, jlong h) {
  holder(h)->view.clearSources();
}

JNIEXPORT void JNICALL Java_com_drivemate_app_map_MapEngine_nativeSetTheme(JNIEnv*, jclass, jlong h, jint theme) {
  if (const int now = theme < 0 || theme > 3 ? 1 : theme; holder(h)->theme.exchange(now) != now) {
    std::lock_guard<std::mutex> l(holder(h)->followMutex);
    holder(h)->propsNew = true;  // the road has other colours
  }
  holder(h)->view.setTheme(static_cast<dm::map::Theme>(theme < 0 || theme > 3 ? 1 : theme));  // the order of MapEngine.Look
}

JNIEXPORT void JNICALL Java_com_drivemate_app_map_MapEngine_nativeSetHeights(JNIEnv* env, jclass, jlong h, jstring path) {
  const char* p = env->GetStringUTFChars(path, nullptr);
  holder(h)->view.setHeights(p);
  env->ReleaseStringUTFChars(path, p);
}

// Car parks (uk-parks.dmpark): drawn with their outline, and a P on those that are not private.
JNIEXPORT void JNICALL Java_com_drivemate_app_map_MapEngine_nativeSetCarParks(JNIEnv* env, jclass, jlong h, jstring path) {
  const char* p = env->GetStringUTFChars(path, nullptr);
  const auto parks = dm::CarParks::open(p);
  env->ReleaseStringUTFChars(path, p);
  MapHolder* m = holder(h);
  {
    std::lock_guard<std::mutex> l(m->followMutex);
    m->parks = parks;
    m->parkingFor = -1;
  }
  m->view.setCarParks(parks);
}

// What lies before and after the route. gates: lat, lon of the ways into the car parks at its end. leads: lines of dots, lat, lon, ..., a NaN
// (twice) between one and the next. lat, lon: the place itself, for its pin; NaN: the pin stands at the end of the route.
JNIEXPORT void JNICALL Java_com_drivemate_app_map_MapEngine_nativeSetEnds(JNIEnv* env, jclass, jlong h, jdoubleArray gates, jdoubleArray leads, jdouble lat, jdouble lon) {
  const auto read = [&](jdoubleArray a) {
    std::vector<double> v(static_cast<size_t>(env->GetArrayLength(a)));
    env->GetDoubleArrayRegion(a, 0, static_cast<jsize>(v.size()), v.data());
    return v;
  };
  const std::vector<double> g = read(gates), d = read(leads);
  std::vector<std::vector<dm::LatLon>> lines(1);
  for (size_t i = 0; i + 1 < d.size(); i += 2)
    if (std::isnan(d[i])) lines.emplace_back();
    else lines.back().push_back({d[i], d[i + 1]});
  MapHolder* m = holder(h);
  m->view.setLeads(lines);
  std::lock_guard<std::mutex> l(m->followMutex);
  m->place = {lat, lon};
  m->ends.clear();
  for (size_t i = 0; i + 1 < g.size(); i += 2) m->ends.push_back({dm::map::MarkerKind::WayIn, 0, {g[i], g[i + 1]}, {}});
}

JNIEXPORT void JNICALL Java_com_drivemate_app_map_MapEngine_nativeSetTerrain(JNIEnv* env, jclass, jlong h, jstring path) {
  const char* p = env->GetStringUTFChars(path, nullptr);
  holder(h)->view.setTerrain(p);
  env->ReleaseStringUTFChars(path, p);
}

JNIEXPORT void JNICALL Java_com_drivemate_app_map_MapEngine_nativeSetPictures(JNIEnv*, jclass, jlong h, jboolean on) { holder(h)->view.setPictures(on == JNI_TRUE); }

JNIEXPORT jintArray JNICALL Java_com_drivemate_app_map_MapEngine_nativeWantedPictures(JNIEnv* env, jclass, jlong h) {
  const std::vector<int> v = holder(h)->view.wantedPictures();
  jintArray out = env->NewIntArray(static_cast<jsize>(v.size()));
  env->SetIntArrayRegion(out, 0, static_cast<jsize>(v.size()), reinterpret_cast<const jint*>(v.data()));
  return out;
}

JNIEXPORT void JNICALL Java_com_drivemate_app_map_MapEngine_nativeAddPicture(JNIEnv* env, jclass, jlong h, jint z, jint x, jint y, jint width, jint height, jbyteArray rgba) {
  std::vector<uint8_t> v(static_cast<size_t>(env->GetArrayLength(rgba)));
  env->GetByteArrayRegion(rgba, 0, static_cast<jsize>(v.size()), reinterpret_cast<jbyte*>(v.data()));
  holder(h)->view.addPicture(z, x, y, width, height, std::move(v));
}

// guess: buildings without a known height get a usual one; the tiles are built again when it changes. now: lights, crossings and bridges are drawn.
// bare: no trees and no windows.
JNIEXPORT void JNICALL Java_com_drivemate_app_map_MapEngine_nativeSetImmersive(JNIEnv*, jclass, jlong h, jboolean guess, jboolean now, jboolean bare) {
  MapHolder* m = holder(h);
  m->view.setGuessHeights(guess == JNI_TRUE);
  m->view.setPlainBuildings(bare == JNI_TRUE);
  m->immersive = now == JNI_TRUE;
  if (m->wantsLane.exchange(guess == JNI_TRUE) != (guess == JNI_TRUE)) {
    std::lock_guard<std::mutex> l(m->followMutex);
    layRoute(m);
    layTraffic(m);
  }
}

JNIEXPORT void JNICALL Java_com_drivemate_app_map_MapEngine_nativeSetBuildings(JNIEnv*, jclass, jlong h, jboolean on) { holder(h)->buildings = on == JNI_TRUE; }

JNIEXPORT void JNICALL Java_com_drivemate_app_map_MapEngine_nativeSetTarget(JNIEnv*, jclass, jlong h, jdouble lat, jdouble lon) {
  holder(h)->view.setTarget(lat, lon);
}

// Route points as lat, lon, lat, lon, ... (empty: no route).
JNIEXPORT void JNICALL Java_com_drivemate_app_map_MapEngine_nativeSetRoute(JNIEnv* env, jclass, jlong h, jdoubleArray latLon) {
  std::vector<dm::LatLon> pts;
  if (latLon) {
    const jsize n = env->GetArrayLength(latLon);
    std::vector<double> v(static_cast<size_t>(n));
    env->GetDoubleArrayRegion(latLon, 0, n, v.data());
    for (jsize i = 0; i + 1 < n; i += 2) pts.push_back({v[static_cast<size_t>(i)], v[static_cast<size_t>(i) + 1]});
  }
  MapHolder* m = holder(h);
  m->view.setTurnArrow({});
  m->arrowAt = -1;
  m->view.setLaneDeck({});
  m->deckAt = -1;
  std::lock_guard<std::mutex> l(m->followMutex);
  m->middle = pts;
  m->road.setRoute(pts);
  m->trafficOn.clear();
  m->inLane = true;  // so that it is laid anew
  layRoute(m);
  m->markers.clear();
  m->decks.clear();
  m->nextRoad.clear();
}

// The lanes to draw on the road, as dm::map::writeDecks has them.
JNIEXPORT void JNICALL Java_com_drivemate_app_map_MapEngine_nativeSetLanes(JNIEnv* env, jclass, jlong h, jbyteArray utf8) {
  std::string s(static_cast<size_t>(env->GetArrayLength(utf8)), '\0');
  env->GetByteArrayRegion(utf8, 0, static_cast<jsize>(s.size()), reinterpret_cast<jbyte*>(s.data()));
  MapHolder* m = holder(h);
  std::lock_guard<std::mutex> l(m->followMutex);
  m->decks = dm::map::readDecks(s);
  std::vector<dm::RoadRun> runs;
  std::vector<double> gaps;
  dm::map::readRoads(s, &runs, &gaps);
  m->road.setRoads(std::move(runs), std::move(gaps), m->decks);
  m->propsNew = true;
  m->inLane = m->inLane || m->wantsLane;
  layRoute(m);
}

// Cameras, lights, bumps and the destination on the route: kinds (MarkerKind)
// and metres along it. Call after nativeSetRoute.
JNIEXPORT void JNICALL Java_com_drivemate_app_map_MapEngine_nativeSetMarkers(JNIEnv* env, jclass, jlong h,
                                                                            jintArray kinds, jdoubleArray along) {
  const jsize n = std::min(env->GetArrayLength(kinds), env->GetArrayLength(along));
  std::vector<jint> k(static_cast<size_t>(n));
  std::vector<double> a(static_cast<size_t>(n));
  env->GetIntArrayRegion(kinds, 0, n, k.data());
  env->GetDoubleArrayRegion(along, 0, n, a.data());
  MapHolder* m = holder(h);
  std::lock_guard<std::mutex> l(m->followMutex);
  m->markers.clear();
  m->props.clear();
  m->landmarks.clear();
  m->propsNew = true;
  for (size_t i = 0; i < k.size(); ++i) {
    if (k[i] >= 1000 && k[i] < 4000) {
      m->props.push_back({static_cast<dm::map::SceneItem::Kind>(k[i] / 1000 - 1), a[i], k[i] % 500 / 10.0, k[i] % 1000 >= 500});
      continue;
    }
    if (k[i] >= 5000 && k[i] <= 6000) {
      m->landmarks.push_back({a[i], (k[i] - 5500) / 10.0});
      continue;
    }
    const auto at = m->follow.routeSlice(a[i] - 0.5, a[i] + 0.5);
    // A new speed limit: 4000 and the limit.
    if (k[i] > 4000 && k[i] < 4200) {
      if (!at.empty()) m->markers.push_back({dm::map::MarkerKind::Limit, a[i], at.back(), std::to_string(k[i] - 4000)});
      continue;
    }
    if (!at.empty()) m->markers.push_back({static_cast<dm::map::MarkerKind>(k[i]), a[i], at.back(), {}});
  }
}

// Fuel, parking and the like round about: their kinds (MarkerKind), places (lat, lon, ...) and prices ("" for none), with a line for each.
JNIEXPORT void JNICALL Java_com_drivemate_app_map_MapEngine_nativeSetPlaces(JNIEnv* env, jclass, jlong h, jintArray kinds, jdoubleArray latLon, jbyteArray texts) {
  const jsize n = std::min(env->GetArrayLength(kinds), env->GetArrayLength(latLon) / 2);
  std::vector<jint> k(static_cast<size_t>(n));
  std::vector<double> p(static_cast<size_t>(n) * 2);
  std::string s(static_cast<size_t>(env->GetArrayLength(texts)), '\0');
  env->GetIntArrayRegion(kinds, 0, n, k.data());
  env->GetDoubleArrayRegion(latLon, 0, n * 2, p.data());
  env->GetByteArrayRegion(texts, 0, static_cast<jsize>(s.size()), reinterpret_cast<jbyte*>(s.data()));
  std::vector<dm::map::RouteMarker> places;
  size_t from = 0;
  for (size_t i = 0; i < k.size(); ++i) {
    const size_t end = std::min(s.find('\n', from), s.size());
    places.push_back({static_cast<dm::map::MarkerKind>(k[i]), 0, {p[2 * i], p[2 * i + 1]}, from < s.size() ? s.substr(from, end - from) : std::string()});
    from = std::min(end + 1, s.size());
  }
  MapHolder* m = holder(h);
  std::lock_guard<std::mutex> l(m->followMutex);
  m->places = std::move(places);
}

JNIEXPORT void JNICALL Java_com_drivemate_app_map_MapEngine_nativeSetStreetNames(JNIEnv*, jclass, jlong h, jboolean on) {
  holder(h)->streetNames = on == JNI_TRUE;
}

// The road after the next turn, for the plate on the map ("" for none).
JNIEXPORT void JNICALL Java_com_drivemate_app_map_MapEngine_nativeSetNextRoad(JNIEnv* env, jclass, jlong h,
                                                                             jbyteArray utf8) {
  std::string s(static_cast<size_t>(env->GetArrayLength(utf8)), '\0');
  env->GetByteArrayRegion(utf8, 0, static_cast<jsize>(s.size()), reinterpret_cast<jbyte*>(s.data()));
  MapHolder* m = holder(h);
  std::lock_guard<std::mutex> l(m->followMutex);
  m->nextRoad = std::move(s);
}

JNIEXPORT void JNICALL Java_com_drivemate_app_map_MapEngine_nativeUpdateCar(JNIEnv*, jclass, jlong h, jdouble t, jdouble lat,
                                                                           jdouble lon, jdouble speed, jdouble heading,
                                                                           jboolean onRoute, jdouble along,
                                                                           jdouble nextTurnAt, jdouble nextTurnEnd,
                                                                           jboolean closeUp, jint limitMph, jdouble arriveAt) {
  dm::map::FollowInput in;
  in.t = t;
  in.pos = {lat, lon};
  in.speedMps = speed;
  in.headingDeg = std::isnan(heading) ? 0.0 : heading;
  in.onRoute = onRoute;
  in.alongM = along;
  in.nextTurnAtM = nextTurnAt;
  in.nextTurnEndM = nextTurnEnd;
  in.closeUp = closeUp;
  in.limitMph = limitMph;
  in.arriveAtM = arriveAt;
  MapHolder* m = holder(h);
  m->driving = onRoute == JNI_TRUE;
  std::lock_guard<std::mutex> l(m->followMutex);
  m->follow.update(in);
}

// Other routes (lat, lon, ... each), drawn grey under the route; null clears them.
JNIEXPORT void JNICALL Java_com_drivemate_app_map_MapEngine_nativeSetAlternatives(JNIEnv* env, jclass, jlong h,
                                                                                 jobjectArray routes) {
  std::vector<std::vector<dm::LatLon>> all;
  const jsize n = routes ? env->GetArrayLength(routes) : 0;
  for (jsize r = 0; r < n; ++r) {
    auto a = static_cast<jdoubleArray>(env->GetObjectArrayElement(routes, r));
    const jsize m = env->GetArrayLength(a);
    std::vector<double> v(static_cast<size_t>(m));
    env->GetDoubleArrayRegion(a, 0, m, v.data());
    env->DeleteLocalRef(a);
    std::vector<dm::LatLon> pts;
    for (jsize i = 0; i + 1 < m; i += 2) pts.push_back({v[static_cast<size_t>(i)], v[static_cast<size_t>(i) + 1]});
    all.push_back(std::move(pts));
  }
  holder(h)->view.setAlternatives(all);
}

// Show this box flat and north-up inside what the cards leave free: top and bottom as fractions
// of the height, left of the width; follow(false) goes back to following the car.
JNIEXPORT void JNICALL Java_com_drivemate_app_map_MapEngine_nativeShowBox(JNIEnv*, jclass, jlong h, jdouble south,
                                                                         jdouble west, jdouble north, jdouble east,
                                                                         jfloat topFrac, jfloat bottomFrac, jfloat leftFrac) {
  MapHolder* m = holder(h);
  std::lock_guard<std::mutex> l(m->viewMutex);
  m->exploring = false;
  m->overview = true;
  m->box[0] = south;
  m->box[1] = west;
  m->box[2] = north;
  m->box[3] = east;
  m->topFrac = topFrac;
  m->bottomFrac = bottomFrac;
  m->leftFrac = leftFrac;
}

JNIEXPORT void JNICALL Java_com_drivemate_app_map_MapEngine_nativeFollow(JNIEnv*, jclass, jlong h) {
  MapHolder* m = holder(h);
  std::lock_guard<std::mutex> l(m->viewMutex);
  m->overview = false;
  m->exploring = false;
}

JNIEXPORT jdoubleArray JNICALL Java_com_drivemate_app_map_MapEngine_nativePointAt(
    JNIEnv* env, jclass, jlong h, jfloat x, jfloat y) {
  auto* m = holder(h);
  std::lock_guard<std::mutex> l(m->viewMutex);
  double wx, wy;
  const auto& cam = m->screen;
  if (!m->ready || !cam.unproject(x, y, &wx, &wy)) return nullptr;
  const jdouble coords[] = {dm::map::Camera::latOf(wy / cam.worldSize), dm::map::Camera::lonOf(wx / cam.worldSize)};
  auto out = env->NewDoubleArray(2);
  if (out) env->SetDoubleArrayRegion(out, 0, 2, coords);
  return out;
}

// Where places (lat, lon, ...) are on the screen, in pixels: x, y, ...; NaN behind the viewer. Null before the first picture.
JNIEXPORT jfloatArray JNICALL Java_com_drivemate_app_map_MapEngine_nativeScreenAt(JNIEnv* env, jclass, jlong h, jdoubleArray latLon) {
  auto* m = holder(h);
  const jsize n = env->GetArrayLength(latLon) / 2 * 2;
  std::vector<double> v(static_cast<size_t>(n));
  env->GetDoubleArrayRegion(latLon, 0, n, v.data());
  std::vector<jfloat> out(v.size(), std::nanf(""));
  {
    std::lock_guard<std::mutex> l(m->viewMutex);
    if (!m->ready) return nullptr;
    const auto& cam = m->screen;
    for (size_t i = 0; i + 1 < v.size(); i += 2) {
      double x, y;
      if (!cam.project(dm::map::Camera::mercX(v[i + 1]) * cam.worldSize, dm::map::Camera::mercY(v[i]) * cam.worldSize, &x, &y)) continue;
      out[i] = static_cast<jfloat>(x);
      out[i + 1] = static_cast<jfloat>(y);
    }
  }
  auto a = env->NewFloatArray(n);
  if (a) env->SetFloatArrayRegion(a, 0, n, out.data());
  return a;
}

JNIEXPORT void JNICALL Java_com_drivemate_app_map_MapEngine_nativeGesture(
    JNIEnv*, jclass, jlong h, jfloat x, jfloat y, jfloat dx, jfloat dy, jfloat scale) {
  auto* m = holder(h);
  std::lock_guard<std::mutex> l(m->viewMutex);
  if (m->ready && dm::map::transformView(m->screen, x, y, dx, dy, scale)) m->exploring = true;
}

JNIEXPORT void JNICALL Java_com_drivemate_app_map_MapEngine_nativeRecentre(JNIEnv*, jclass, jlong h) {
  auto* m = holder(h);
  std::lock_guard<std::mutex> l(m->viewMutex);
  m->exploring = false;
}

// Live traffic: stretches along the route (metres) with a level each (1 slow, 2 stopped).
JNIEXPORT void JNICALL Java_com_drivemate_app_map_MapEngine_nativeSetTraffic(JNIEnv* env, jclass, jlong h,
                                                                            jdoubleArray from, jdoubleArray to,
                                                                            jintArray levels) {
  MapHolder* m = holder(h);
  const jsize n = from ? env->GetArrayLength(from) : 0;
  std::vector<double> f(static_cast<size_t>(n)), t(static_cast<size_t>(n));
  std::vector<jint> lv(static_cast<size_t>(n));
  if (n) {
    env->GetDoubleArrayRegion(from, 0, n, f.data());
    env->GetDoubleArrayRegion(to, 0, n, t.data());
    env->GetIntArrayRegion(levels, 0, n, lv.data());
  }
  std::lock_guard<std::mutex> l(m->followMutex);
  m->trafficOn.clear();
  for (size_t i = 0; i < f.size(); ++i) m->trafficOn.push_back({f[i], t[i], static_cast<double>(lv[i])});
  layTraffic(m);
}

// Troubled roads round about, as TrafficLayer.nativeReadTile gives them.
JNIEXPORT void JNICALL Java_com_drivemate_app_map_MapEngine_nativeSetRoadTraffic(JNIEnv* env, jclass, jlong h, jdoubleArray roads) {
  std::vector<double> v(static_cast<size_t>(env->GetArrayLength(roads)));
  env->GetDoubleArrayRegion(roads, 0, static_cast<jsize>(v.size()), v.data());
  std::vector<dm::FlowLine> lines;
  for (size_t i = 0; i + 2 < v.size();) {
    dm::FlowLine l;
    l.level = static_cast<int>(v[i]);
    l.oneSide = v[i + 1] != 0;
    const auto n = static_cast<size_t>(v[i + 2]);
    i += 3;
    for (size_t k = 0; k < n && i + 1 < v.size(); ++k, i += 2) l.points.push_back({v[i], v[i + 1]});
    lines.push_back(std::move(l));
  }
  holder(h)->view.setRoadTraffic(lines);
}

JNIEXPORT void JNICALL Java_com_drivemate_app_map_MapEngine_nativeSetZoom(JNIEnv*, jclass, jlong h, jdouble zoom) {
  MapHolder* m = holder(h);
  std::lock_guard<std::mutex> l(m->followMutex);
  m->follow.setZoomOverride(zoom);
}

// Looking around (Home): flatter and at a fixed zoom. Off: the driving view.
JNIEXPORT void JNICALL Java_com_drivemate_app_map_MapEngine_nativeSetBrowse(JNIEnv*, jclass, jlong h, jboolean browse,
                                                                           jdouble zoom) {
  MapHolder* m = holder(h);
  std::lock_guard<std::mutex> l(m->followMutex);
  m->browsing = browse == JNI_TRUE;
  m->follow.setBrowse(browse);
  m->follow.setZoomOverride(browse ? zoom : std::nan(""));
}

// One tilt and slower zooming, for those a moving map makes ill.
JNIEXPORT void JNICALL Java_com_drivemate_app_map_MapEngine_nativeSetCalm(JNIEnv*, jclass, jlong h, jboolean on) {
  std::lock_guard<std::mutex> l(holder(h)->followMutex);
  holder(h)->follow.setCalm(on == JNI_TRUE);
}

// What stands for the car, in the order of CarIcon.
JNIEXPORT void JNICALL Java_com_drivemate_app_map_MapEngine_nativeSetCarIcon(JNIEnv*, jclass, jlong h, jint icon) { holder(h)->view.setCarIcon(icon); }

// How the map lies on a drive, in the order of MapView (dm::map::FollowView).
JNIEXPORT void JNICALL Java_com_drivemate_app_map_MapEngine_nativeSetView(JNIEnv*, jclass, jlong h, jint view) {
  std::lock_guard<std::mutex> l(holder(h)->followMutex);
  holder(h)->follow.setView(static_cast<dm::map::FollowView>(view));
}

// What the camera did in the last picture, in the order of MapEngine.CameraMode.
JNIEXPORT jint JNICALL Java_com_drivemate_app_map_MapEngine_nativeMode(JNIEnv*, jclass, jlong h) { return holder(h)->mode; }

JNIEXPORT void JNICALL Java_com_drivemate_app_map_MapEngine_nativeContextLost(JNIEnv*, jclass, jlong h, jlong who) {
  holder(h)->view.contextLost(who);
}

JNIEXPORT void JNICALL Java_com_drivemate_app_map_MapEngine_nativeLeave(JNIEnv*, jclass, jlong h, jlong who) {
  holder(h)->view.leave(who);
}

// Draws a frame at time t (seconds, elapsedRealtime). keepClear: x0, y0, x1, y1, ...
// in pixels, where labels must not go. Returns false when there is no position yet
// (the caller shows a placeholder).
JNIEXPORT jboolean JNICALL Java_com_drivemate_app_map_MapEngine_nativeRender(JNIEnv* env, jclass, jlong h, jdouble t,
                                                                            jint width, jint height, jfloat density,
                                                                            jfloat centerY, jfloatArray keepClear, jfloat centerX) {
  MapHolder* m = holder(h);
  dm::map::FollowPose pose;
  {
    std::lock_guard<std::mutex> l(m->followMutex);
    pose = m->follow.frame(t);
  }
  dm::map::Camera cam;
  bool plain = false, faint = false, stands = false;
  cam.width = width;
  cam.height = height;
  cam.centerY = centerY;
  cam.centerX = centerX;
  if (pose.valid) {
    cam.lat = pose.pos.lat;
    cam.lon = pose.pos.lon;
    // Where only the UK overview (main roads) covers the car, don't zoom in
    // past what it can show: a street-level view of it is nearly empty.
    const int dataZoom = m->view.dataZoomAt(pose.pos.lat, pose.pos.lon);
    cam.zoom = dataZoom > 0 ? std::min(pose.zoom, dataZoom + (m->immersive && dataZoom >= 14 ? 5.2 : 4.5)) : pose.zoom;
    cam.bearingDeg = pose.bearingDeg;
    cam.pitchDeg = pose.pitchDeg;
    m->view.setCar(true, pose.pos.lat, pose.pos.lon, pose.headingDeg);
    // The next turn as an arrow on the route, from about 1 km before it: all the
    // way round a roundabout to its exit, and longer when zoomed out (fast roads)
    // so it stays easy to see.
    double turnAt = -1;
    // Under it the lanes painted there, from 400 m before they begin until the car has left them behind.
    double deckEnd = -1;
    {
      dm::map::DeckMesh deck;
      const dm::LaneDeck* shown = nullptr;
      std::unique_lock<std::mutex> l(m->followMutex);
      for (const dm::LaneDeck& d : m->decks) {
        if (d.toM + 8 < pose.alongM) continue;
        if (d.fromM - pose.alongM > 400) break;
        deckEnd = d.toM;
        shown = &d;
        if (std::fabs(deckEnd - m->deckAt) > 0.5) deck = dm::map::buildDeck(d.twoWay ? m->follow.routeSlice(d.fromM, d.toM) : m->road.slice(d.fromM, d.toM), d.lanes, d.twoWay);
        break;
      }
      m->follow.setClose(m->immersive);
      m->follow.setLanes(shown && m->immersive ? shown->fromM : -1, shown && m->immersive ? shown->toM : -1);
      l.unlock();
      if (std::fabs(deckEnd - m->deckAt) > 0.5) {
        m->view.setLaneDeck(deck);
        m->deckAt = deckEnd;
      }
    }
    std::vector<dm::LatLon> arrow;
    {
      std::lock_guard<std::mutex> l(m->followMutex);
      if (pose.toTurnM >= -20 - pose.turnLengthM && pose.toTurnM < 1000) {
        turnAt = pose.alongM + pose.toTurnM;
        const double scale = std::exp2(std::clamp(17.0 - cam.zoom, 0.0, 2.0));
        // It begins where the painted lanes end: over them it would hide which to be in.
        const bool lanes = deckEnd > 0 && cam.zoom > dm::map::MapView::kDeckZoom + 0.25 && deckEnd < turnAt + 5 && turnAt - deckEnd < 30 * scale;
        const double from = lanes ? std::max(turnAt - 30 * scale, deckEnd - 3) : turnAt - 30 * scale;
        const double key = std::round(scale * 4) + pose.turnLengthM * 1000 + (lanes ? 0.5 : 0);
        if (std::fabs(turnAt - m->arrowAt) > 1 || key != m->arrowKey) {
          arrow = m->follow.routeSlice(from, turnAt + pose.turnLengthM + 22 * scale);
          m->arrowKey = key;
        }
      }
    }
    // The building that the next turn is told by: it stands out from when it may be said until the car has passed it.
    dm::LatLon mark{std::nan(""), std::nan("")};
    {
      std::lock_guard<std::mutex> l(m->followMutex);
      for (const auto& [at, right] : m->landmarks) {
        if (pose.alongM < at - 500 || pose.alongM > at + 8) continue;
        double way = 0;
        const dm::LatLon on = m->road.place(at, &way);
        mark = dm::destination(on, way + (right > 0 ? 90 : -90), std::fabs(right));
        break;
      }
    }
    m->view.setLandmark(mark.lat, mark.lon);
    // Buildings with their height, along a plain stretch only: gone well before a turn or painted lanes, and until they are behind.
    plain = deckEnd < 0 && pose.toTurnM > 350;
    faint = true;
    if (turnAt < 0 && m->arrowAt >= 0) {
      m->view.setTurnArrow({});
      m->arrowPts.clear();
      m->arrowAt = -1;
    } else if (!arrow.empty()) {
      m->view.setTurnArrow(arrow);
      m->arrowPts = arrow;
      m->arrowAt = turnAt;
    }
    // Arrived, or off it for a moment: what was driven stays grey.
    if (pose.alongM != m->lastProgress && m->driving) {
      m->view.setRouteProgress(pose.alongM);
      m->lastProgress = pose.alongM;
    }
  } else {
    // No position yet: the whole UK, flat.
    cam.lat = 54.2;
    cam.lon = -2.8;
    cam.zoom = std::log2(height / 512.0) + 4.3;
    cam.pitchDeg = 0;
    cam.centerY = 0.5;
    m->view.setCar(false, 0, 0, 0);
  }
  {
    std::lock_guard<std::mutex> l(m->viewMutex);
    if (m->overview) {
      // Room for the pin above its point, and for the names of both ends beside them.
      const double side = std::min(48.0 * density, 0.14 * width);
      dm::map::fitBox(cam, m->box[0], m->box[1], m->box[2], m->box[3], m->topFrac * height + 44 * density,
                      m->bottomFrac * height + 32 * density, m->leftFrac * width + side, side);
    }
    if (m->exploring && m->screen.width == width && m->screen.height == height) {
      cam = m->screen;
    } else {
      m->exploring = false;
      cam.update();
      m->screen = cam;
      m->ready = true;
    }
  }
  {
    std::lock_guard<std::mutex> l(m->viewMutex);
    m->mode = static_cast<int>(dm::map::cameraMode(m->exploring, m->overview, m->browsing, m->driving, pose));
    const bool follows = !m->overview && !m->exploring && pose.valid;
    plain = plain && m->buildings && follows;
    // In the immersive view they stay near a turn, but faint enough to see through.
    faint = faint && !plain && m->buildings && m->immersive && follows;
    stands = m->immersive && follows && cam.zoom > 15.9 && cam.pitchDeg > 25;
  }
  // They fade in and out over half a second.
  const auto step = static_cast<float>(std::clamp((t - m->raisedT) * 2.0, 0.0, 1.0));
  m->raisedT = t;
  const float raiseTo = plain ? 1.0f : faint ? 0.6f : 0.0f;
  m->raised = m->raised < raiseTo ? std::min(raiseTo, m->raised + step) : std::max(raiseTo, m->raised - step);
  m->standing = stands ? std::min(1.0f, m->standing + step) : std::max(0.0f, m->standing - step);
  m->view.setImmersive(m->standing);
  // What stands on the next few hundred metres, made anew every fifty.
  if (m->standing > 0) {
    std::vector<dm::map::SceneItem> items;
    // Their size goes with the zoom, in steps of a tenth.
    const double zoom = std::round(cam.zoom * 10) / 10;
    const auto stretch = static_cast<int64_t>(pose.alongM / 50) * 1000 + static_cast<int64_t>(zoom * 10);
    std::unique_lock<std::mutex> l(m->followMutex);
    if (m->propsNew || stretch != m->propsAt) {
      m->propsNew = false;
      m->propsAt = stretch;
      const double metrePx = 512.0 * std::exp2(zoom) / (40075016.7 * std::cos(pose.pos.lat * 3.14159265358979 / 180)), near = dm::map::MapView::nearness(zoom);
      for (const MapHolder::Prop& p : m->props) {
        if (p.alongM < pose.alongM - 40 || p.alongM > pose.alongM + 500) continue;
        double bearing = 0;
        const dm::LatLon at = m->road.place(p.alongM, &bearing);
        items.push_back({p.kind, at, bearing, m->road.known() ? m->road.halfM(p.alongM) : p.halfM, p.oneWay});
      }
      for (const auto& k : m->markers) {
        if (k.kind != dm::map::MarkerKind::Camera || k.alongM < pose.alongM - 40 || k.alongM > pose.alongM + 500) continue;
        double bearing = 0;
        const dm::LatLon at = m->road.place(k.alongM, &bearing);
        items.push_back({dm::map::SceneItem::SpeedCamera, at, bearing, m->road.known() ? m->road.halfM(k.alongM) : 3.2, false});
      }
      // Clear of the route's line, which is wider than the road until the view is close.
      dm::map::SceneMesh mesh = dm::map::buildScene(items, pose.pos, dm::map::sceneScale(metrePx, density, dm::map::MapView::routePx(zoom, density) * (1 - near)));
      m->road.add(mesh, pose.alongM, static_cast<dm::map::Theme>(m->theme.load()));
      l.unlock();
      m->view.setScene(std::move(mesh));
    }
  }
  m->view.setBuildings(m->raised);
  m->view.setDensity(density);
  dm::map::LabelOptions& lo = m->labelOptions;
  lo.density = density;
  lo.setStreetNames(m->streetNames);
  lo.keepClear.clear();
  if (keepClear) {
    const jsize n = env->GetArrayLength(keepClear);
    std::vector<float>& v = m->keepClear;
    v.resize(static_cast<size_t>(n));
    env->GetFloatArrayRegion(keepClear, 0, n, v.data());
    for (jsize i = 0; i + 3 < n; i += 4) {
      const size_t k = static_cast<size_t>(i);
      lo.keepClear.push_back({v[k], v[k + 1], v[k + 2], v[k + 3]});
    }
  }
  dm::map::MarkerOptions& mo = m->markerOptions;
  mo.keepClear = lo.keepClear;  // not the arrow, which is next: lights at the turn belong on it
  // Keep road names and numbers off the turn arrow.
  if (!m->arrowPts.empty()) {
    float x0 = 1e9f, y0 = 1e9f, x1 = -1e9f, y1 = -1e9f;
    for (const auto& p : m->arrowPts) {
      double sx, sy;
      if (!cam.project(dm::map::Camera::mercX(p.lon) * cam.worldSize, dm::map::Camera::mercY(p.lat) * cam.worldSize, &sx, &sy))
        continue;
      x0 = std::min(x0, static_cast<float>(sx));
      y0 = std::min(y0, static_cast<float>(sy));
      x1 = std::max(x1, static_cast<float>(sx));
      y1 = std::max(y1, static_cast<float>(sy));
    }
    const float pad = 14 * density;
    if (x1 >= x0) lo.keepClear.push_back({x0 - pad, y0 - pad, x1 + pad, y1 + pad});
  }
  // Cameras, lights and bumps on the road, and the plate naming the next road.
  // Not while the whole route is shown, except the destination.
  {
    mo.density = density;
    mo.carAlongM = pose.alongM;
    // Written over the last frame's, whose texts have their room already.
    std::vector<dm::map::RouteMarker>& marks = m->shownMarkers;
    size_t n = 0;
    auto show = [&](dm::map::MarkerKind kind, double alongM, dm::LatLon pos, const std::string& text) {
      if (n == marks.size()) marks.emplace_back();
      dm::map::RouteMarker& to = marks[n++];
      to.kind = kind;
      to.alongM = alongM;
      to.pos = pos;
      to.text = text;
    };
    bool overview;
    {
      std::lock_guard<std::mutex> v(m->viewMutex);
      overview = m->overview;
    }
    std::lock_guard<std::mutex> l(m->followMutex);
    for (const auto& k : m->markers) {
      // The light itself stands there: no picture of one as well.
      if (k.kind == dm::map::MarkerKind::Signal && m->standing > 0.5f && k.alongM - pose.alongM < 200) continue;
      if (!overview || k.kind == dm::map::MarkerKind::Destination) show(k.kind, k.alongM, k.kind == dm::map::MarkerKind::Destination && !std::isnan(m->place.lat) ? m->place : k.pos, k.text);
    }
    if (!overview && !m->driving && cam.zoom > 12.5)
      for (const auto& k : m->places) show(k.kind, k.alongM, k.pos, k.text);
    if (cam.zoom > 14.5)
      for (const auto& k : m->ends) show(k.kind, k.alongM, k.pos, k.text);
    // A P on each car park that is open to all or for customers, close up. Not at speed: nobody parks there.
    if (m->parks && cam.zoom > 16.2 && !(m->driving && m->raised > 0.9f && cam.zoom < 17.6)) {
      const auto cell = static_cast<int64_t>(std::floor(cam.lat * 400)) * 1'000'000 + static_cast<int64_t>(std::floor(cam.lon * 250));
      if (cell != m->parkingFor) {
        m->parkingFor = cell;
        m->parking.clear();
        for (const dm::CarPark& c : m->parks->in(cam.lat - 0.004, cam.lon - 0.0065, cam.lat + 0.004, cam.lon + 0.0065)) {
          if (c.entrance || c.who == dm::CarPark::Private || c.kind == dm::CarPark::Street || (c.corners.size() >= 3 && c.groundM2 < 350)) continue;
          dm::LatLon at{0, 0};
          for (const dm::LatLon& p : c.corners) at.lat += p.lat / static_cast<double>(c.corners.size()), at.lon += p.lon / static_cast<double>(c.corners.size());
          m->parking.push_back({dm::map::MarkerKind::Parking, 0, at, {}});
        }
      }
      for (const auto& k : m->parking) show(k.kind, k.alongM, k.pos, k.text);
    }
    if (!overview && !m->nextRoad.empty() && pose.toTurnM > 0 && pose.toTurnM < 500) {
      const double scale = std::exp2(std::clamp(17.0 - cam.zoom, 0.0, 2.0));
      const double at = pose.alongM + pose.toTurnM + pose.turnLengthM + 70 * scale;
      dm::LatLon p;
      if (m->follow.placeOn(at, &p)) show(dm::map::MarkerKind::NextRoad, at, p, m->nextRoad);
    }
    marks.resize(n);
    dm::map::placeMarkers(cam, marks, mo, m->marks);
  }
  for (const auto& k : m->marks.out) lo.keepClear.push_back(dm::map::markerBox(k));
  m->view.setLabelOptions(lo);
  try {
    m->view.render(cam);
  } catch (const std::exception&) {
    // A shader that will not build: leave the frame cleared.
  }
  m->frame.fill(m->view.labels(), m->marks.out);
  return pose.valid;
}

// The last frame's labels into [into], LabelFrame::kStride numbers each; how many there are. Too many for it: nothing is
// written, and the caller comes again with more room.
JNIEXPORT jint JNICALL Java_com_drivemate_app_map_MapEngine_nativeLabels(JNIEnv* env, jclass, jlong h, jfloatArray into) {
  const dm::map::LabelFrame& f = holder(h)->frame;
  const jsize n = static_cast<jsize>(f.data().size());
  if (n <= env->GetArrayLength(into)) env->SetFloatArrayRegion(into, 0, n, f.data().data());
  return f.count();
}

// A text of the last frame by its number, as UTF-8 (real UTF-8, which NewStringUTF would not accept for every character).
JNIEXPORT jbyteArray JNICALL Java_com_drivemate_app_map_MapEngine_nativeLabelText(JNIEnv* env, jclass, jlong h, jint id) {
  const std::string& s = holder(h)->frame.text(id);
  jbyteArray out = env->NewByteArray(static_cast<jsize>(s.size()));
  if (out) env->SetByteArrayRegion(out, 0, static_cast<jsize>(s.size()), reinterpret_cast<const jbyte*>(s.data()));
  return out;
}

}  // extern "C"
