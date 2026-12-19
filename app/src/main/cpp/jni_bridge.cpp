// JNI bridge between the Kotlin app and the C++ engine.
// Keep this thin: convert types and call the engine, no logic here.

#include <jni.h>

#include <string>
#include <vector>

#include <cmath>

#include "dm/geo.hpp"
#include "dm/gps_filter.hpp"
#include "dm/routing_core.hpp"
#include "dm/uk_distance.hpp"

namespace {

jstring toJava(JNIEnv* env, const std::string& s) { return env->NewStringUTF(s.c_str()); }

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
  const jdouble v[6] = {e.pos.lat, e.pos.lon, e.speedMps, e.headingDeg, e.accuracyM, e.coasting ? 1.0 : 0.0};
  jdoubleArray out = env->NewDoubleArray(6);
  env->SetDoubleArrayRegion(out, 0, 6, v);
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

}  // extern "C"
