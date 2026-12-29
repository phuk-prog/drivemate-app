// What comes from online services, laid on our roads.
#include "jni_common.hpp"

namespace {

// A provider's incidents: points one after another, `counts` for each.
std::vector<dm::Incident> incidents(JNIEnv* env, jdoubleArray points, jintArray counts, jintArray categories, jdoubleArray delays) {
  const auto n = static_cast<size_t>(env->GetArrayLength(counts));
  std::vector<jint> c(n), k(n);
  std::vector<double> d(n);
  env->GetIntArrayRegion(counts, 0, static_cast<jsize>(n), c.data());
  env->GetIntArrayRegion(categories, 0, static_cast<jsize>(n), k.data());
  env->GetDoubleArrayRegion(delays, 0, static_cast<jsize>(n), d.data());
  const auto all = latLons(env, points);
  std::vector<dm::Incident> list;
  size_t at = 0;
  for (size_t i = 0; i < n; ++i) {
    const size_t end = std::min(all.size(), at + static_cast<size_t>(std::max(0, c[i])));
    list.push_back({{all.begin() + static_cast<std::ptrdiff_t>(at), all.begin() + static_cast<std::ptrdiff_t>(end)}, k[i], d[i]});
    at = end;
  }
  return list;
}

}  // namespace

extern "C" {

// Provider traffic onto our route: returns from, to, level for each stretch.
JNIEXPORT jdoubleArray JNICALL Java_com_drivemate_app_online_TrafficLayer_nativeLay(JNIEnv* env, jclass,
                                                                                  jdoubleArray ours, jdoubleArray theirs,
                                                                                  jintArray starts, jintArray ends,
                                                                                  jintArray levels) {
  const jsize n = env->GetArrayLength(starts);
  std::vector<jint> s(static_cast<size_t>(n)), e(static_cast<size_t>(n)), l(static_cast<size_t>(n));
  env->GetIntArrayRegion(starts, 0, n, s.data());
  env->GetIntArrayRegion(ends, 0, n, e.data());
  env->GetIntArrayRegion(levels, 0, n, l.data());
  std::vector<dm::TrafficPiece> pieces;
  for (size_t i = 0; i < s.size(); ++i) pieces.push_back({s[i], e[i], l[i]});
  const auto out = dm::layTraffic(latLons(env, ours), latLons(env, theirs), pieces);
  std::vector<double> v;
  for (const auto& t : out) v.insert(v.end(), {t.fromM, t.toM, static_cast<double>(t.level)});
  jdoubleArray r = env->NewDoubleArray(static_cast<jsize>(v.size()));
  env->SetDoubleArrayRegion(r, 0, static_cast<jsize>(v.size()), v.data());
  return r;
}

JNIEXPORT jint JNICALL Java_com_drivemate_app_online_TrafficLayer_nativeLevel(JNIEnv*, jclass, jint magnitude,
                                                                            jdouble speedKmh, jboolean closed) {
  return dm::trafficLevel(magnitude, speedKmh, closed);
}

// The UK limit for a provider's km/h, or 0; and our word for its lane arrow, or "".
JNIEXPORT jint JNICALL Java_com_drivemate_app_online_TrafficLayer_nativeUkLimit(JNIEnv*, jclass, jdouble kmh) { return dm::ukLimitMph(kmh); }

JNIEXPORT jstring JNICALL Java_com_drivemate_app_online_TrafficLayer_nativeLaneArrow(JNIEnv* env, jclass, jstring name) {
  const char* c = env->GetStringUTFChars(name, nullptr);
  const std::string s = dm::laneArrow(c);
  env->ReleaseStringUTFChars(name, c);
  return toJava(env, s);
}

// The tiles of road traffic to have around a place: zoom, x, y for each, the car's own first.
JNIEXPORT jintArray JNICALL Java_com_drivemate_app_online_TrafficLayer_nativeTiles(JNIEnv* env, jclass, jdouble lat, jdouble lon) {
  std::vector<jint> v;
  for (const auto& t : dm::flowTilesAround({lat, lon})) v.insert(v.end(), {t.z, t.x, t.y});
  jintArray r = env->NewIntArray(static_cast<jsize>(v.size()));
  env->SetIntArrayRegion(r, 0, static_cast<jsize>(v.size()), v.data());
  return r;
}

// The troubled roads in one tile, each as: level, one side only (0/1), number of points, then lat, lon, ...
JNIEXPORT jdoubleArray JNICALL Java_com_drivemate_app_online_TrafficLayer_nativeReadTile(JNIEnv* env, jclass, jbyteArray data,
                                                                                       jint z, jint x, jint y) {
  std::string bytes(static_cast<size_t>(env->GetArrayLength(data)), '\0');
  env->GetByteArrayRegion(data, 0, static_cast<jsize>(bytes.size()), reinterpret_cast<jbyte*>(bytes.data()));
  std::vector<double> v;
  try {
    for (const auto& l : dm::readFlowTile(std::move(bytes), z, x, y)) {
      v.insert(v.end(), {static_cast<double>(l.level), l.oneSide ? 1.0 : 0.0, static_cast<double>(l.points.size())});
      for (const auto& p : l.points) v.insert(v.end(), {p.lat, p.lon});
    }
  } catch (const std::exception& e) {
    throwIo(env, e.what());
    return nullptr;
  }
  return doubles(env, v);
}

// A provider's incidents (points one after another, `counts` for each) onto our route:
// from, to, kind, queue (0/1), delay in seconds for each one worth a warning.
JNIEXPORT jdoubleArray JNICALL Java_com_drivemate_app_online_TrafficLayer_nativeLayIncidents(
    JNIEnv* env, jclass, jdoubleArray route, jdoubleArray points, jintArray counts, jintArray categories, jdoubleArray delays) {
  const auto list = incidents(env, points, counts, categories, delays);
  std::vector<double> v;
  for (const auto& i : dm::layIncidents(latLons(env, route), list))
    v.insert(v.end(), {i.fromM, i.toM, static_cast<double>(static_cast<int>(i.kind)), i.queue ? 1.0 : 0.0, i.delayS});
  return doubles(env, v);
}

// The same incidents on this core's roads, for planning from now on; none when `core` is 0. Returns how many roads they are on.
JNIEXPORT jint JNICALL Java_com_drivemate_app_online_TrafficLayer_nativeSetLive(
    JNIEnv* env, jclass, jlong coreH, jdoubleArray points, jintArray counts, jintArray categories, jdoubleArray delays) {
  std::shared_ptr<const dm::LiveRoads> roads;
  if (coreH) roads = core(coreH)->liveRoads(dm::liveLines(incidents(env, points, counts, categories, delays)));
  std::lock_guard<std::mutex> l(liveMutex);
  liveNow = roads;
  bothNow = dm::together(liveNow, rulesNow);
  return roads ? static_cast<jint>(roads->extraMs.size()) : 0;
}

// The areas to ask about for a trip: south, west, north, east for each.
JNIEXPORT jdoubleArray JNICALL Java_com_drivemate_app_online_TrafficLayer_nativeTripBoxes(JNIEnv* env, jclass, jdoubleArray route) {
  std::vector<double> v;
  for (const auto& b : dm::tripBoxes(latLons(env, route))) v.insert(v.end(), {b.south, b.west, b.north, b.east});
  return doubles(env, v);
}

// How many metres of `other` are not on `route`.
JNIEXPORT jdouble JNICALL Java_com_drivemate_app_online_TrafficLayer_nativeNewRoad(JNIEnv* env, jclass, jdoubleArray route, jdoubleArray other) {
  return dm::LineOnRoute(latLons(env, route)).offRouteM(latLons(env, other));
}

}  // extern "C"
