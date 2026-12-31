// JNI bridge for the map (com.drivemate.app.map.MapEngine): turns what Java gives into what the engine takes, and nothing else.
// What is drawn, and how, is in the engine: dm::map::DriveMap. nativeRender, nativeLabels and nativeLabelText come from the drawing
// thread; the rest from any.

#include <jni.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <string>
#include <vector>

#include "dm/map/drive_map.hpp"

namespace {

struct MapHolder {
  dm::map::DriveMap map;
  std::vector<float> cards;  // drawing thread only: kept, so that a picture asks for no memory
};

dm::map::DriveMap& map(jlong h) { return reinterpret_cast<MapHolder*>(h)->map; }

jstring errorOrNull(JNIEnv* env, const std::string& e) { return e.empty() ? nullptr : env->NewStringUTF(e.c_str()); }

std::string text(JNIEnv* env, jstring s) {
  const char* p = env->GetStringUTFChars(s, nullptr);
  std::string out = p;
  env->ReleaseStringUTFChars(s, p);
  return out;
}

std::string text(JNIEnv* env, jbyteArray utf8) {
  std::string s(static_cast<size_t>(env->GetArrayLength(utf8)), '\0');
  env->GetByteArrayRegion(utf8, 0, static_cast<jsize>(s.size()), reinterpret_cast<jbyte*>(s.data()));
  return s;
}

// Null is an empty one.
std::vector<double> numbers(JNIEnv* env, jdoubleArray a) {
  std::vector<double> v(a ? static_cast<size_t>(env->GetArrayLength(a)) : 0);
  if (!v.empty()) env->GetDoubleArrayRegion(a, 0, static_cast<jsize>(v.size()), v.data());
  return v;
}

std::vector<int> numbers(JNIEnv* env, jintArray a) {
  std::vector<int> v(a ? static_cast<size_t>(env->GetArrayLength(a)) : 0);
  if (!v.empty()) env->GetIntArrayRegion(a, 0, static_cast<jsize>(v.size()), reinterpret_cast<jint*>(v.data()));
  return v;
}

// lat, lon, lat, lon, ...
std::vector<dm::LatLon> places(JNIEnv* env, jdoubleArray a) {
  const std::vector<double> v = numbers(env, a);
  std::vector<dm::LatLon> out;
  out.reserve(v.size() / 2);
  for (size_t i = 0; i + 1 < v.size(); i += 2) out.push_back({v[i], v[i + 1]});
  return out;
}

}  // namespace

extern "C" {

JNIEXPORT jlong JNICALL Java_com_drivemate_app_map_MapEngine_nativeCreate(JNIEnv*, jclass) { return reinterpret_cast<jlong>(new MapHolder()); }

JNIEXPORT void JNICALL Java_com_drivemate_app_map_MapEngine_nativeDestroy(JNIEnv*, jclass, jlong h) {
  map(h).view().contextLost();  // the GL context goes with the view; nothing to delete here
  delete reinterpret_cast<MapHolder*>(h);
}

JNIEXPORT jstring JNICALL Java_com_drivemate_app_map_MapEngine_nativeAddFile(JNIEnv* env, jclass, jlong h, jstring path) {
  std::string err;
  try {
    map(h).view().addSource(text(env, path));
  } catch (const std::exception& e) {
    err = e.what();
  }
  return errorOrNull(env, err);
}

JNIEXPORT jstring JNICALL Java_com_drivemate_app_map_MapEngine_nativeAddFd(JNIEnv* env, jclass, jlong h, jint fd, jlong offset, jlong length) {
  std::string err;
  try {
    map(h).view().addSourceFd(fd, offset, length);
  } catch (const std::exception& e) {
    err = e.what();
  }
  return errorOrNull(env, err);
}

JNIEXPORT void JNICALL Java_com_drivemate_app_map_MapEngine_nativeClearFiles(JNIEnv*, jclass, jlong h) { map(h).view().clearSources(); }

// In the order of MapEngine.Look.
JNIEXPORT void JNICALL Java_com_drivemate_app_map_MapEngine_nativeSetTheme(JNIEnv*, jclass, jlong h, jint theme) { map(h).setTheme(static_cast<dm::map::Theme>(theme < 0 || theme > 3 ? 1 : theme)); }

JNIEXPORT void JNICALL Java_com_drivemate_app_map_MapEngine_nativeSetHeights(JNIEnv* env, jclass, jlong h, jstring path) { map(h).view().setHeights(text(env, path)); }

JNIEXPORT void JNICALL Java_com_drivemate_app_map_MapEngine_nativeSetTerrain(JNIEnv* env, jclass, jlong h, jstring path) { map(h).view().setTerrain(text(env, path)); }

// Car parks (uk-parks.dmpark): drawn with their outline, and a P on those that are not private.
JNIEXPORT void JNICALL Java_com_drivemate_app_map_MapEngine_nativeSetCarParks(JNIEnv* env, jclass, jlong h, jstring path) { map(h).setCarParks(dm::CarParks::open(text(env, path))); }

// What lies before and after the route. gates: lat, lon of the ways into the car parks at its end. leads: lines of dots, lat, lon, ..., a NaN
// (twice) between one and the next. lat, lon: the place itself, for its pin; NaN: the pin stands at the end of the route.
JNIEXPORT void JNICALL Java_com_drivemate_app_map_MapEngine_nativeSetEnds(JNIEnv* env, jclass, jlong h, jdoubleArray gates, jdoubleArray leads, jdouble lat, jdouble lon) {
  std::vector<std::vector<dm::LatLon>> lines(1);
  for (const dm::LatLon& p : places(env, leads))
    if (std::isnan(p.lat)) lines.emplace_back();
    else lines.back().push_back(p);
  map(h).setEnds(places(env, gates), lines, {lat, lon});
}

JNIEXPORT void JNICALL Java_com_drivemate_app_map_MapEngine_nativeSetPictures(JNIEnv*, jclass, jlong h, jboolean on) { map(h).view().setPictures(on == JNI_TRUE); }

JNIEXPORT jintArray JNICALL Java_com_drivemate_app_map_MapEngine_nativeWantedPictures(JNIEnv* env, jclass, jlong h) {
  const std::vector<int> v = map(h).view().wantedPictures();
  jintArray out = env->NewIntArray(static_cast<jsize>(v.size()));
  env->SetIntArrayRegion(out, 0, static_cast<jsize>(v.size()), reinterpret_cast<const jint*>(v.data()));
  return out;
}

JNIEXPORT void JNICALL Java_com_drivemate_app_map_MapEngine_nativeAddPicture(JNIEnv* env, jclass, jlong h, jint z, jint x, jint y, jint width, jint height, jbyteArray rgba) {
  std::vector<uint8_t> v(static_cast<size_t>(env->GetArrayLength(rgba)));
  env->GetByteArrayRegion(rgba, 0, static_cast<jsize>(v.size()), reinterpret_cast<jbyte*>(v.data()));
  map(h).view().addPicture(z, x, y, width, height, std::move(v));
}

JNIEXPORT void JNICALL Java_com_drivemate_app_map_MapEngine_nativeSetImmersive(JNIEnv*, jclass, jlong h, jboolean guess, jboolean now, jboolean bare) { map(h).setImmersive(guess == JNI_TRUE, now == JNI_TRUE, bare == JNI_TRUE); }

JNIEXPORT void JNICALL Java_com_drivemate_app_map_MapEngine_nativeSetBuildings(JNIEnv*, jclass, jlong h, jboolean on) { map(h).setBuildings(on == JNI_TRUE); }

JNIEXPORT void JNICALL Java_com_drivemate_app_map_MapEngine_nativeSetTarget(JNIEnv*, jclass, jlong h, jdouble lat, jdouble lon) { map(h).view().setTarget(lat, lon); }

// Route points as lat, lon, lat, lon, ... (empty: no route).
JNIEXPORT void JNICALL Java_com_drivemate_app_map_MapEngine_nativeSetRoute(JNIEnv* env, jclass, jlong h, jdoubleArray latLon) { map(h).setRoute(places(env, latLon)); }

// The lanes to draw on the road, as dm::map::writeDecks has them.
JNIEXPORT void JNICALL Java_com_drivemate_app_map_MapEngine_nativeSetLanes(JNIEnv* env, jclass, jlong h, jbyteArray utf8) { map(h).setLanes(text(env, utf8)); }

// Cameras, lights, bumps and the destination on the route: kinds (MarkerKind)
// and metres along it. Call after nativeSetRoute.
JNIEXPORT void JNICALL Java_com_drivemate_app_map_MapEngine_nativeSetMarkers(JNIEnv* env, jclass, jlong h, jintArray kinds, jdoubleArray along) { map(h).setMarkers(numbers(env, kinds), numbers(env, along)); }

// Fuel, parking and the like round about: their kinds (MarkerKind), places (lat, lon, ...) and prices ("" for none), with a line for each.
JNIEXPORT void JNICALL Java_com_drivemate_app_map_MapEngine_nativeSetPlaces(JNIEnv* env, jclass, jlong h, jintArray kinds, jdoubleArray latLon, jbyteArray texts) {
  const std::vector<int> k = numbers(env, kinds);
  const std::vector<dm::LatLon> at = places(env, latLon);
  const std::string s = text(env, texts);
  std::vector<dm::map::RouteMarker> all;
  size_t from = 0;
  for (size_t i = 0; i < std::min(k.size(), at.size()); ++i) {
    const size_t end = std::min(s.find('\n', from), s.size());
    all.push_back({static_cast<dm::map::MarkerKind>(k[i]), 0, at[i], from < s.size() ? s.substr(from, end - from) : std::string()});
    from = std::min(end + 1, s.size());
  }
  map(h).setPlaces(std::move(all));
}

JNIEXPORT void JNICALL Java_com_drivemate_app_map_MapEngine_nativeSetStreetNames(JNIEnv*, jclass, jlong h, jboolean on) { map(h).setStreetNames(on == JNI_TRUE); }

// The road after the next turn, for the plate on the map ("" for none).
JNIEXPORT void JNICALL Java_com_drivemate_app_map_MapEngine_nativeSetNextRoad(JNIEnv* env, jclass, jlong h, jbyteArray utf8) { map(h).setNextRoad(text(env, utf8)); }

JNIEXPORT void JNICALL Java_com_drivemate_app_map_MapEngine_nativeUpdateCar(JNIEnv*, jclass, jlong h, jdouble t, jdouble lat, jdouble lon, jdouble speed, jdouble heading,
                                                                           jboolean onRoute, jdouble along, jdouble nextTurnAt, jdouble nextTurnEnd,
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
  map(h).updateCar(in);
}

// Other routes (lat, lon, ... each), drawn grey under the route; null clears them.
JNIEXPORT void JNICALL Java_com_drivemate_app_map_MapEngine_nativeSetAlternatives(JNIEnv* env, jclass, jlong h, jobjectArray routes) {
  std::vector<std::vector<dm::LatLon>> all;
  const jsize n = routes ? env->GetArrayLength(routes) : 0;
  for (jsize r = 0; r < n; ++r) {
    auto a = static_cast<jdoubleArray>(env->GetObjectArrayElement(routes, r));
    all.push_back(places(env, a));
    env->DeleteLocalRef(a);
  }
  map(h).view().setAlternatives(all);
}

// Show this box flat and north-up inside what the cards leave free: top and bottom as fractions
// of the height, left of the width; follow(false) goes back to following the car.
JNIEXPORT void JNICALL Java_com_drivemate_app_map_MapEngine_nativeShowBox(JNIEnv*, jclass, jlong h, jdouble south, jdouble west, jdouble north, jdouble east, jfloat topFrac,
                                                                         jfloat bottomFrac, jfloat leftFrac) { map(h).showBox(south, west, north, east, topFrac, bottomFrac, leftFrac); }

JNIEXPORT void JNICALL Java_com_drivemate_app_map_MapEngine_nativeFollow(JNIEnv*, jclass, jlong h) { map(h).follow(); }

JNIEXPORT void JNICALL Java_com_drivemate_app_map_MapEngine_nativeRecentre(JNIEnv*, jclass, jlong h) { map(h).recentre(); }

JNIEXPORT void JNICALL Java_com_drivemate_app_map_MapEngine_nativeGesture(JNIEnv*, jclass, jlong h, jfloat x, jfloat y, jfloat dx, jfloat dy, jfloat scale) { map(h).gesture(x, y, dx, dy, scale); }

JNIEXPORT jdoubleArray JNICALL Java_com_drivemate_app_map_MapEngine_nativePointAt(JNIEnv* env, jclass, jlong h, jfloat x, jfloat y) {
  dm::LatLon at;
  if (!map(h).pointAt(x, y, &at)) return nullptr;
  const jdouble coords[] = {at.lat, at.lon};
  auto out = env->NewDoubleArray(2);
  if (out) env->SetDoubleArrayRegion(out, 0, 2, coords);
  return out;
}

// Where places (lat, lon, ...) are on the screen, in pixels: x, y, ...; NaN behind the viewer. Null before the first picture.
JNIEXPORT jfloatArray JNICALL Java_com_drivemate_app_map_MapEngine_nativeScreenAt(JNIEnv* env, jclass, jlong h, jdoubleArray latLon) {
  std::vector<std::array<float, 2>> at;
  if (!map(h).screenAt(places(env, latLon), &at)) return nullptr;
  const auto n = static_cast<jsize>(2 * at.size());
  auto out = env->NewFloatArray(n);
  if (out && n) env->SetFloatArrayRegion(out, 0, n, at.front().data());
  return out;
}

// Live traffic: stretches along the route (metres) with a level each (1 slow, 2 stopped).
JNIEXPORT void JNICALL Java_com_drivemate_app_map_MapEngine_nativeSetTraffic(JNIEnv* env, jclass, jlong h, jdoubleArray from, jdoubleArray to, jintArray levels) {
  const std::vector<double> f = numbers(env, from), t = numbers(env, to);
  const std::vector<int> level = numbers(env, levels);
  std::vector<std::array<double, 3>> all;
  for (size_t i = 0; i < std::min({f.size(), t.size(), level.size()}); ++i) all.push_back({f[i], t[i], static_cast<double>(level[i])});
  map(h).setTraffic(std::move(all));
}

// Troubled roads round about, as TrafficLayer.nativeReadTile gives them.
JNIEXPORT void JNICALL Java_com_drivemate_app_map_MapEngine_nativeSetRoadTraffic(JNIEnv* env, jclass, jlong h, jdoubleArray roads) {
  const std::vector<double> v = numbers(env, roads);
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
  map(h).view().setRoadTraffic(lines);
}

JNIEXPORT void JNICALL Java_com_drivemate_app_map_MapEngine_nativeSetZoom(JNIEnv*, jclass, jlong h, jdouble zoom) { map(h).setZoom(zoom); }

// Looking around (Home): flatter and at a fixed zoom. Off: the driving view.
JNIEXPORT void JNICALL Java_com_drivemate_app_map_MapEngine_nativeSetBrowse(JNIEnv*, jclass, jlong h, jboolean browse, jdouble zoom) { map(h).setBrowse(browse == JNI_TRUE, zoom); }

// One tilt and slower zooming, for those a moving map makes ill.
JNIEXPORT void JNICALL Java_com_drivemate_app_map_MapEngine_nativeSetCalm(JNIEnv*, jclass, jlong h, jboolean on) { map(h).setCalm(on == JNI_TRUE); }

// What stands for the car, in the order of CarIcon.
JNIEXPORT void JNICALL Java_com_drivemate_app_map_MapEngine_nativeSetCarIcon(JNIEnv*, jclass, jlong h, jint icon) { map(h).view().setCarIcon(icon); }

// How the map lies on a drive, in the order of MapView (dm::map::FollowView).
JNIEXPORT void JNICALL Java_com_drivemate_app_map_MapEngine_nativeSetView(JNIEnv*, jclass, jlong h, jint view) { map(h).setFollowView(static_cast<dm::map::FollowView>(view)); }

// What the camera did in the last picture, in the order of MapEngine.CameraMode.
JNIEXPORT jint JNICALL Java_com_drivemate_app_map_MapEngine_nativeMode(JNIEnv*, jclass, jlong h) { return map(h).mode(); }

JNIEXPORT void JNICALL Java_com_drivemate_app_map_MapEngine_nativeContextLost(JNIEnv*, jclass, jlong h, jlong who) { map(h).view().contextLost(who); }

JNIEXPORT void JNICALL Java_com_drivemate_app_map_MapEngine_nativeLeave(JNIEnv*, jclass, jlong h, jlong who) { map(h).view().leave(who); }

// Draws a frame at time t (seconds, elapsedRealtime). keepClear: x0, y0, x1, y1, ...
// in pixels, where labels must not go. Returns false when there is no position yet
// (the caller shows a placeholder).
JNIEXPORT jboolean JNICALL Java_com_drivemate_app_map_MapEngine_nativeRender(JNIEnv* env, jclass, jlong h, jdouble t, jint width, jint height, jfloat density,
                                                                            jfloat centerY, jfloatArray keepClear, jfloat centerX) {
  std::vector<float>& cards = reinterpret_cast<MapHolder*>(h)->cards;
  cards.resize(keepClear ? static_cast<size_t>(env->GetArrayLength(keepClear)) : 0);
  if (!cards.empty()) env->GetFloatArrayRegion(keepClear, 0, static_cast<jsize>(cards.size()), cards.data());
  return map(h).draw(t, width, height, density, centerY, centerX, cards);
}

// The last frame's labels into [into], LabelFrame::kStride numbers each; how many there are. Too many for it: nothing is
// written, and the caller comes again with more room.
JNIEXPORT jint JNICALL Java_com_drivemate_app_map_MapEngine_nativeLabels(JNIEnv* env, jclass, jlong h, jfloatArray into) {
  const dm::map::LabelFrame& f = map(h).labels();
  const jsize n = static_cast<jsize>(f.data().size());
  if (n <= env->GetArrayLength(into)) env->SetFloatArrayRegion(into, 0, n, f.data().data());
  return f.count();
}

// A text of the last frame by its number, as UTF-8 (real UTF-8, which NewStringUTF would not accept for every character).
JNIEXPORT jbyteArray JNICALL Java_com_drivemate_app_map_MapEngine_nativeLabelText(JNIEnv* env, jclass, jlong h, jint id) {
  const std::string& s = map(h).labels().text(id);
  jbyteArray out = env->NewByteArray(static_cast<jsize>(s.size()));
  if (out) env->SetByteArrayRegion(out, 0, static_cast<jsize>(s.size()), reinterpret_cast<const jbyte*>(s.data()));
  return out;
}

}  // extern "C"
