// JNI bridge between the Kotlin app and the C++ engine.
// Keep this thin: convert types and call the engine, no logic here.

#include <jni.h>

#include <string>

#include "dm/geo.hpp"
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

}  // extern "C"
