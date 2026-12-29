// The engine by itself: distances, the sun, the GPS filter, opening the road network.
#include "jni_common.hpp"

extern "C" {

JNIEXPORT jstring JNICALL Java_com_drivemate_app_engine_Engine_nativeVersion(JNIEnv* env, jobject) {
  return toJava(env, DM_ENGINE_VERSION);
}

JNIEXPORT jobjectArray JNICALL Java_com_drivemate_app_engine_Engine_nativeDisplayDistance(JNIEnv* env, jobject,
                                                                                          jdouble metres) {
  const dm::DisplayDistance d = dm::displayDistance(metres);
  jobjectArray out = env->NewObjectArray(2, env->FindClass("java/lang/String"), nullptr);
  env->SetObjectArrayElement(out, 0, toJava(env, d.value));
  env->SetObjectArrayElement(out, 1, toJava(env, d.unit));
  return out;
}

JNIEXPORT jstring JNICALL Java_com_drivemate_app_engine_Engine_nativeSpokenDistance(JNIEnv* env, jobject, jdouble metres) {
  return toJava(env, dm::spokenDistance(metres));
}

// Miles and yards, or kilometres and metres, for everything shown and said from now on.
JNIEXPORT void JNICALL Java_com_drivemate_app_engine_Engine_nativeSetKilometres(JNIEnv*, jobject, jboolean on) {
  dm::setDistanceUnits(on == JNI_TRUE ? dm::DistanceUnits::Kilometres : dm::DistanceUnits::Miles);
}

// [kind (0 normal, 1 sun never sets, 2 never rises), sunrise ms, sunset ms] for the UTC day of `ms`.
JNIEXPORT jlongArray JNICALL Java_com_drivemate_app_engine_Engine_nativeSunTimes(JNIEnv* env, jobject, jdouble lat,
                                                                            jdouble lon, jlong ms) {
  const dm::SunTimes s = dm::sunTimes(lat, lon, ms);
  const jlong v[3] = {s.polarDay ? 1 : s.polarNight ? 2 : 0, s.riseMs, s.setMs};
  jlongArray out = env->NewLongArray(3);
  env->SetLongArrayRegion(out, 0, 3, v);
  return out;
}

JNIEXPORT jdouble JNICALL Java_com_drivemate_app_engine_Engine_nativeDistanceM(JNIEnv*, jobject, jdouble lat1,
                                                                               jdouble lon1, jdouble lat2,
                                                                               jdouble lon2) {
  return dm::distanceM({lat1, lon1}, {lat2, lon2});
}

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

// The motion sensors' readings since the last call: time, 0 for the accelerometer or 1 for the gyroscope, x, y, z; and so on.
JNIEXPORT void JNICALL Java_com_drivemate_app_engine_GpsFilter_nativeMotion(JNIEnv* env, jobject, jlong h, jdoubleArray readings, jint count) {
  jdouble v[5];
  for (jint i = 0; i + 5 <= count; i += 5) {
    env->GetDoubleArrayRegion(readings, i, 5, v);
    if (env->ExceptionCheck()) return;
    const dm::Vec3 r{v[2], v[3], v[4]};
    if (v[1] == 0.0) filter(h)->accelerometer(v[0], r);
    else filter(h)->gyroscope(v[0], r);
  }
}

// The satellites' raw signals of one moment, eight numbers each (see GnssSignal). Returns what the phone's accuracy is multiplied by.
JNIEXPORT jdouble JNICALL Java_com_drivemate_app_engine_GpsFilter_nativeSignals(JNIEnv* env, jobject, jlong h, jdouble t, jdoubleArray rows, jint count) {
  std::vector<dm::GnssSignal> all;
  jdouble v[8];
  for (jint i = 0; i + 8 <= count; i += 8) {
    env->GetDoubleArrayRegion(rows, i, 8, v);
    if (env->ExceptionCheck()) return 1.0;
    all.push_back({static_cast<int>(v[0]), static_cast<int>(v[1]), v[2], v[3], v[4] != 0.0, static_cast<int>(v[5]), v[6], v[7]});
  }
  filter(h)->signals().signals(t, all);
  return filter(h)->signals().scale(t);
}

JNIEXPORT jint JNICALL Java_com_drivemate_app_engine_GpsFilter_nativeTracking(JNIEnv*, jobject, jlong h, jdouble t, jboolean driving, jint heat,
                                                                             jboolean saving, jint batteryPct, jboolean charging) {
  return static_cast<jint>(filter(h)->signals().tracking(t, {driving == JNI_TRUE, heat, saving == JNI_TRUE, batteryPct, charging == JNI_TRUE}));
}

JNIEXPORT jboolean JNICALL Java_com_drivemate_app_engine_GpsFilter_nativeUseless(JNIEnv*, jobject, jlong h) {
  return filter(h)->signals().useless() ? JNI_TRUE : JNI_FALSE;
}

JNIEXPORT jlong JNICALL Java_com_drivemate_app_engine_Engine_nativeOpenRoutingCore(JNIEnv* env, jobject, jstring path) {
  const char* p = env->GetStringUTFChars(path, nullptr);
  std::string s(p);
  env->ReleaseStringUTFChars(path, p);
  try {
    auto core = dm::RoutingCore::open(s);
    // Beside it, if it has come: the roads that are shut only at times. Without it they stay shut.
    std::stringstream timed;
    timed << std::ifstream(s.substr(0, s.rfind('/') + 1) + "uk-timed.tsv", std::ios::binary).rdbuf();
    core->setTimed(dm::TimedRoads::read(timed.str()));
    return reinterpret_cast<jlong>(core.release());
  } catch (const std::exception& e) {
    throwIo(env, e.what());
    return 0;
  }
}

JNIEXPORT jboolean JNICALL Java_com_drivemate_app_engine_Engine_nativeApplyDelta(JNIEnv* env, jobject, jstring old,
                                                                                jstring delta, jstring to, jobject progress) {
  auto text = [&](jstring s) {
    const char* p = env->GetStringUTFChars(s, nullptr);
    std::string v(p);
    env->ReleaseStringUTFChars(s, p);
    return v;
  };
  const jmethodID at = env->GetMethodID(env->GetObjectClass(progress), "at", "(D)Z");
  try {
    return dm::applyDelta(text(old), text(delta), text(to), [&](double done) {
      return env->CallBooleanMethod(progress, at, done) == JNI_TRUE && !env->ExceptionCheck();
    });
  } catch (const std::exception& e) {
    if (!env->ExceptionCheck()) throwIo(env, e.what());
    return JNI_FALSE;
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

// The name (or number) of the road at a point, for "where am I": "" when not on a road.
JNIEXPORT jbyteArray JNICALL Java_com_drivemate_app_engine_Engine_nativeRoadAt(JNIEnv* env, jobject, jlong core, jlong ways,
                                                                            jdouble lat, jdouble lon, jdouble heading) {
  std::string name;
  dm::RoutingCore::NearRoad q, best;
  best.distanceM = 1e9;
  // Parked (no heading): any direction; the search only accepts roads within 30 degrees of one.
  for (int k = 0; k < (std::isnan(heading) ? 6 : 1); ++k) {
    const double h = std::isnan(heading) ? k * 30.0 : heading;
    if (reinterpret_cast<dm::RoutingCore*>(core)->nearestRoad({lat, lon}, h, 25.0, &q) && q.distanceM < best.distanceM) best = q;
  }
  q = best;
  if (best.distanceM < 1e8) {
    if (const dm::Tags* t = reinterpret_cast<dm::WayTagsFile*>(ways)->way(q.way)) {
      name = t->get("name");
      if (name.empty()) name = t->get("ref");
    }
  }
  jbyteArray out = env->NewByteArray(static_cast<jsize>(name.size()));
  env->SetByteArrayRegion(out, 0, static_cast<jsize>(name.size()), reinterpret_cast<const jbyte*>(name.data()));
  return out;
}

JNIEXPORT void JNICALL Java_com_drivemate_app_engine_Engine_nativeCloseWays(JNIEnv*, jobject, jlong h) {
  delete reinterpret_cast<dm::WayTagsFile*>(h);
}

JNIEXPORT jdouble JNICALL Java_com_drivemate_app_engine_Engine_nativeTypicalBusyness(JNIEnv*, jobject, jint weekday, jdouble hour) {
  return dm::typicalBusyness(weekday, hour);
}

JNIEXPORT jdouble JNICALL Java_com_drivemate_app_engine_Engine_nativeLearnedPace(JNIEnv* env, jobject, jdoubleArray ratios) {
  std::vector<double> v(static_cast<size_t>(env->GetArrayLength(ratios)));
  env->GetDoubleArrayRegion(ratios, 0, static_cast<jsize>(v.size()), v.data());
  return dm::learnedPace(v);
}

}  // extern "C"
