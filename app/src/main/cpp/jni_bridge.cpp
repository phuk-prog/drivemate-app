// JNI bridge between the Kotlin app and the C++ engine.
// Keep this thin: convert types and call the engine, no logic here.

#include <jni.h>

#include <string>
#include <vector>

#include <cmath>

#include "dm/geo.hpp"
#include "dm/gps_filter.hpp"
#include "dm/navigator.hpp"
#include "dm/routing_core.hpp"
#include "dm/way_tags.hpp"
#include "dm/uk_distance.hpp"

namespace {

// Real UTF-8 to a Java string. (NewStringUTF wants "modified UTF-8" and aborts
// on characters outside the basic plane, which map names can contain.)
jstring toJava(JNIEnv* env, const std::string& s) {
  jbyteArray bytes = env->NewByteArray(static_cast<jsize>(s.size()));
  env->SetByteArrayRegion(bytes, 0, static_cast<jsize>(s.size()), reinterpret_cast<const jbyte*>(s.data()));
  jclass str = env->FindClass("java/lang/String");
  jmethodID ctor = env->GetMethodID(str, "<init>", "([BLjava/lang/String;)V");
  jstring charset = env->NewStringUTF("UTF-8");
  auto out = static_cast<jstring>(env->NewObject(str, ctor, bytes, charset));
  env->DeleteLocalRef(charset);
  env->DeleteLocalRef(bytes);
  env->DeleteLocalRef(str);
  return out;
}

}  // namespace

extern "C" {

JNIEXPORT jstring JNICALL Java_com_drivemate_app_engine_Engine_nativeVersion(JNIEnv* env, jobject) {
  return toJava(env, DM_ENGINE_VERSION);
}

JNIEXPORT jobjectArray JNICALL Java_com_drivemate_app_engine_Engine_nativeDisplayDistance(JNIEnv* env, jobject,
                                                                                          jdouble metres) {
  const dm::DisplayDistance d = dm::ukDisplayDistance(metres);
  jobjectArray out = env->NewObjectArray(2, env->FindClass("java/lang/String"), nullptr);
  env->SetObjectArrayElement(out, 0, toJava(env, d.value));
  env->SetObjectArrayElement(out, 1, toJava(env, d.unit));
  return out;
}

JNIEXPORT jstring JNICALL Java_com_drivemate_app_engine_Engine_nativeSpokenDistance(JNIEnv* env, jobject,
                                                                                    jdouble metres) {
  return toJava(env, dm::ukSpokenDistance(metres));
}

JNIEXPORT jdouble JNICALL Java_com_drivemate_app_engine_Engine_nativeDistanceM(JNIEnv*, jobject, jdouble lat1,
                                                                               jdouble lon1, jdouble lat2,
                                                                               jdouble lon2) {
  return dm::distanceM({lat1, lon1}, {lat2, lon2});
}

// ---- GPS filter (one per drive; the Kotlin side owns the handle) ----

namespace {
jdoubleArray toJava(JNIEnv* env, const dm::GpsEstimate& e) {
  const jdouble v[7] = {e.pos.lat, e.pos.lon, e.speedMps, e.headingDeg, e.accuracyM, e.coasting ? 1.0 : 0.0, e.t};
  jdoubleArray out = env->NewDoubleArray(7);
  env->SetDoubleArrayRegion(out, 0, 7, v);
  return out;
}
dm::GpsFilter* filter(jlong h) { return reinterpret_cast<dm::GpsFilter*>(h); }
}  // namespace

JNIEXPORT jlong JNICALL Java_com_drivemate_app_engine_GpsFilter_nativeCreate(JNIEnv*, jobject) {
  return reinterpret_cast<jlong>(new dm::GpsFilter());
}

JNIEXPORT void JNICALL Java_com_drivemate_app_engine_GpsFilter_nativeDestroy(JNIEnv*, jobject, jlong h) {
  delete filter(h);
}

JNIEXPORT jdoubleArray JNICALL Java_com_drivemate_app_engine_GpsFilter_nativeUpdate(JNIEnv* env, jobject, jlong h,
                                                                                   jdouble t, jdouble lat,
                                                                                   jdouble lon, jdouble acc,
                                                                                   jdouble speed, jdouble bearing) {
  dm::GpsFix f;
  f.t = t;
  f.pos = {lat, lon};
  f.accuracyM = acc;
  f.speedMps = speed;
  f.bearingDeg = bearing;
  return toJava(env, filter(h)->update(f));
}

JNIEXPORT jdoubleArray JNICALL Java_com_drivemate_app_engine_GpsFilter_nativePredict(JNIEnv* env, jobject, jlong h,
                                                                                    jdouble t) {
  return toJava(env, filter(h)->predict(t));
}

// ---- Routing core (one per app; the Kotlin side owns the handle) ----

namespace {
dm::RoutingCore* core(jlong h) { return reinterpret_cast<dm::RoutingCore*>(h); }
void throwIo(JNIEnv* env, const char* message) {
  env->ThrowNew(env->FindClass("java/io/IOException"), message);
}
}  // namespace

JNIEXPORT jlong JNICALL Java_com_drivemate_app_engine_Engine_nativeOpenRoutingCore(JNIEnv* env, jobject, jstring path) {
  const char* p = env->GetStringUTFChars(path, nullptr);
  std::string s(p);
  env->ReleaseStringUTFChars(path, p);
  try {
    return reinterpret_cast<jlong>(dm::RoutingCore::open(s).release());
  } catch (const std::exception& e) {
    throwIo(env, e.what());
    return 0;
  }
}

JNIEXPORT void JNICALL Java_com_drivemate_app_engine_RoutingCore_nativeClose(JNIEnv*, jobject, jlong h) {
  delete core(h);
}

// Each route comes back as a double array:
// [metres, seconds, settled, startShortM, endShortM, pointCount, lat0, lon0, lat1, lon1, ...]
JNIEXPORT jobjectArray JNICALL Java_com_drivemate_app_engine_RoutingCore_nativeRoutes(
    JNIEnv* env, jobject, jlong h, jdouble fromLat, jdouble fromLon, jdouble toLat, jdouble toLon, jint avoid,
    jdouble heading, jint wanted) {
  dm::RouteOptions o;
  o.avoidMotorways = (avoid & 1) != 0;
  o.avoidTolls = (avoid & 2) != 0;
  o.avoidFerries = (avoid & 4) != 0;
  o.avoidUnpaved = (avoid & 8) != 0;
  o.headingDeg = heading;
  o.wanted = wanted;
  std::vector<dm::Route> routes;
  try {
    routes = core(h)->routes({fromLat, fromLon}, {toLat, toLon}, o);
  } catch (const std::exception& e) {
    throwIo(env, e.what());
    return nullptr;
  }
  jobjectArray out = env->NewObjectArray(static_cast<jsize>(routes.size()), env->FindClass("[D"), nullptr);
  for (size_t i = 0; i < routes.size(); ++i) {
    const dm::Route& r = routes[i];
    std::vector<jdouble> v = {r.metres, r.seconds, static_cast<double>(r.settled), r.startShortM, r.endShortM,
                              static_cast<double>(r.points.size())};
    for (const dm::LatLon& p : r.points) {
      v.push_back(p.lat);
      v.push_back(p.lon);
    }
    jdoubleArray a = env->NewDoubleArray(static_cast<jsize>(v.size()));
    env->SetDoubleArrayRegion(a, 0, static_cast<jsize>(v.size()), v.data());
    env->SetObjectArrayElement(out, static_cast<jsize>(i), a);
    env->DeleteLocalRef(a);
  }
  return out;
}

// ---- Road details and the navigator ----

JNIEXPORT jlong JNICALL Java_com_drivemate_app_engine_Engine_nativeOpenWays(JNIEnv* env, jobject, jstring path) {
  const char* p = env->GetStringUTFChars(path, nullptr);
  std::string s(p);
  env->ReleaseStringUTFChars(path, p);
  try {
    return reinterpret_cast<jlong>(dm::WayTagsFile::open(s).release());
  } catch (const std::exception& e) {
    throwIo(env, e.what());
    return 0;
  }
}

JNIEXPORT void JNICALL Java_com_drivemate_app_engine_Engine_nativeCloseWays(JNIEnv*, jobject, jlong h) {
  delete reinterpret_cast<dm::WayTagsFile*>(h);
}

namespace {
// The navigator and the state of its last update, so Kotlin can read the texts.
struct NavHolder {
  dm::Navigator nav;
  dm::NavState last;
  NavHolder(const dm::RoutingCore& c, const dm::TagSource& t) : nav(c, t) {}
};
NavHolder* holder(jlong h) { return reinterpret_cast<NavHolder*>(h); }

jobjectArray strings(JNIEnv* env, const std::vector<std::string>& v) {
  jobjectArray out = env->NewObjectArray(static_cast<jsize>(v.size()), env->FindClass("java/lang/String"), nullptr);
  for (size_t i = 0; i < v.size(); ++i) {
    jstring s = toJava(env, v[i]);
    env->SetObjectArrayElement(out, static_cast<jsize>(i), s);
    env->DeleteLocalRef(s);
  }
  return out;
}

int refStyle(dm::RefStyle r) {
  switch (r) {
    case dm::RefStyle::Motorway: return 1;
    case dm::RefStyle::Primary: return 2;
    case dm::RefStyle::Other: return 3;
    default: return 0;
  }
}
}  // namespace

JNIEXPORT jlong JNICALL Java_com_drivemate_app_engine_Navigation_nativeCreate(JNIEnv*, jobject, jlong core, jlong ways) {
  return reinterpret_cast<jlong>(
      new NavHolder(*reinterpret_cast<dm::RoutingCore*>(core), *reinterpret_cast<dm::WayTagsFile*>(ways)));
}

JNIEXPORT void JNICALL Java_com_drivemate_app_engine_Navigation_nativeDestroy(JNIEnv*, jobject, jlong h) {
  delete holder(h);
}

// Returns null when started, else the reason there is no route.
JNIEXPORT jstring JNICALL Java_com_drivemate_app_engine_Navigation_nativeStart(JNIEnv* env, jobject, jlong h,
                                                                             jdouble fromLat, jdouble fromLon,
                                                                             jdouble toLat, jdouble toLon,
                                                                             jdouble heading) {
  std::string error;
  try {
    if (holder(h)->nav.start({fromLat, fromLon}, {toLat, toLon}, heading, &error)) return nullptr;
  } catch (const std::exception& e) {
    error = e.what();
  }
  return toJava(env, error);
}

// [active, stepIndex, toStepM, thenIndex, exitsPassed, speedLimitMph, remainingM, remainingS,
//  offRoute, rerouted, arrived, onRouteLat, onRouteLon, roadRefStyle, motorway]
JNIEXPORT jdoubleArray JNICALL Java_com_drivemate_app_engine_Navigation_nativeUpdate(
    JNIEnv* env, jobject, jlong h, jdouble t, jdouble lat, jdouble lon, jdouble speed, jdouble heading, jdouble acc,
    jboolean coasting) {
  dm::GpsEstimate e;
  e.t = t;
  e.pos = {lat, lon};
  e.speedMps = speed;
  e.headingDeg = heading;
  e.accuracyM = acc;
  e.coasting = coasting;
  e.valid = true;
  NavHolder* n = holder(h);
  try {
    n->last = n->nav.update(e);
  } catch (const std::exception&) {
    n->last = dm::NavState{};
  }
  const dm::NavState& s = n->last;
  const jdouble v[] = {s.active ? 1.0 : 0.0, double(s.stepIndex), s.toStepM, double(s.thenIndex),
                         double(s.roundaboutExitsPassed), double(s.speedLimitMph), s.remainingM, s.remainingS,
                         s.offRoute ? 1.0 : 0.0, s.rerouted ? 1.0 : 0.0, s.arrived ? 1.0 : 0.0,
                         s.match.snapped.lat, s.match.snapped.lon, double(refStyle(s.road.refStyle)),
                         s.road.motorway ? 1.0 : 0.0, s.match.alongM,
                         (s.active && s.match.onRoute && !s.offRoute) ? 1.0 : 0.0};
  constexpr jsize kCount = sizeof v / sizeof v[0];
  jdoubleArray out = env->NewDoubleArray(kCount);
  env->SetDoubleArrayRegion(out, 0, kCount, v);
  return out;
}

// The current route's points: lat, lon, lat, lon, ... (for the map).
JNIEXPORT jdoubleArray JNICALL Java_com_drivemate_app_engine_Navigation_nativeRoutePoints(JNIEnv* env, jobject, jlong h) {
  const auto& pts = holder(h)->nav.route().points;
  std::vector<double> v;
  v.reserve(pts.size() * 2);
  for (const auto& p : pts) v.insert(v.end(), {p.lat, p.lon});
  jdoubleArray out = env->NewDoubleArray(static_cast<jsize>(v.size()));
  env->SetDoubleArrayRegion(out, 0, static_cast<jsize>(v.size()), v.data());
  return out;
}

// From the last update: [road name, road number, then what to say, one entry each].
JNIEXPORT jobjectArray JNICALL Java_com_drivemate_app_engine_Navigation_nativeTexts(JNIEnv* env, jobject, jlong h) {
  const dm::NavState& s = holder(h)->last;
  std::vector<std::string> v = {s.road.name, s.road.ref};
  v.insert(v.end(), s.say.begin(), s.say.end());
  return strings(env, v);
}

// The current route's steps, one string each, fields separated by tabs:
// type, roundabout exit, road, ref, ref style, towards, text, lane arrows (|), lanes to use (1/0, |), turn degrees, at metres.
JNIEXPORT jobjectArray JNICALL Java_com_drivemate_app_engine_Navigation_nativeSteps(JNIEnv* env, jobject, jlong h) {
  std::vector<std::string> v;
  for (const dm::Step& st : holder(h)->nav.guidance().steps) {
    std::string arrows, use;
    for (size_t k = 0; k < st.lanes.arrows.size(); ++k) {
      arrows += (k ? "|" : "") + st.lanes.arrows[k];
      use += std::string(k ? "|" : "") + (st.lanes.use[k] ? "1" : "0");
    }
    v.push_back(std::to_string(static_cast<int>(st.type)) + "\t" + std::to_string(st.roundaboutExit) + "\t" + st.road +
                "\t" + st.ref + "\t" + std::to_string(refStyle(st.refStyle)) + "\t" + st.towards + "\t" + st.text +
                "\t" + arrows + "\t" + use + "\t" + std::to_string(st.turnDeg) + "\t" + std::to_string(st.atM));
  }
  return strings(env, v);
}

}  // extern "C"
