// JNI bridge between the Kotlin app and the C++ engine.
// Keep this thin: convert types and call the engine, no logic here.

#include <jni.h>

#include <string>

#include <cmath>

#include "dm/geo.hpp"
#include "dm/gps_filter.hpp"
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

}  // extern "C"
