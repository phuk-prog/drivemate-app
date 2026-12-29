// JNI bridge between the Kotlin app and the C++ engine.
// Keep this thin: convert types and call the engine, no logic here.

#include <jni.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <fstream>
#include <memory>
#include <mutex>
#include <optional>
#include <sstream>
#include <string>
#include <vector>

#include <cmath>

#include "dm/charging.hpp"
#include "dm/doors.hpp"
#include "dm/energy.hpp"
#include "dm/terrain.hpp"
#include "dm/geo.hpp"
#include "dm/gps_filter.hpp"
#include "dm/map/junctions.hpp"
#include "dm/map/lane_deck.hpp"
#include "dm/map/road_view.hpp"
#include "dm/map/route_markers.hpp"
#include "dm/navigator.hpp"
#include "dm/road_rules.hpp"
#include "dm/stops.hpp"
#include "dm/route_summary.hpp"
#include "dm/data_delta.hpp"
#include "dm/roadside.hpp"
#include "dm/free_drive.hpp"
#include "dm/routing_core.hpp"
#include "dm/provider.hpp"
#include "dm/traffic.hpp"
#include "dm/trip_time.hpp"
#include "dm/search/search_index.hpp"
#include "dm/sun.hpp"
#include "dm/walking.hpp"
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

namespace {
// The numbers of [v], then five for each spot: kind, metres ahead, value, latitude, longitude (com.drivemate.app.data.RoadSpot).
template <size_t N>
jdoubleArray withSpots(JNIEnv* env, const jdouble (&v)[N], const std::vector<dm::Roadside::Passed>& spots) {
  std::vector<jdouble> all(v, v + N);
  for (const auto& p : spots) all.insert(all.end(), {static_cast<double>(p.kind), p.atM, p.value, p.place.lat, p.place.lon});
  jdoubleArray out = env->NewDoubleArray(static_cast<jsize>(all.size()));
  env->SetDoubleArrayRegion(out, 0, static_cast<jsize>(all.size()), all.data());
  return out;
}
}  // namespace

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

// ---- GPS filter (one per drive; the Kotlin side owns the handle) ----

namespace {
jdoubleArray toJava(JNIEnv* env, const dm::GpsEstimate& e) {
  const jdouble v[13] = {e.pos.lat, e.pos.lon, e.speedMps, e.headingDeg, e.accuracyM, e.coasting ? 1.0 : 0.0, e.t, e.courseDeg, e.sensedMps, e.sensedSigma,
                         static_cast<double>(e.track), e.receivedAgeS, e.acceptedAgeS};
  jdoubleArray out = env->NewDoubleArray(13);
  env->SetDoubleArrayRegion(out, 0, 13, v);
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

// ---- Small map updates ----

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

namespace {
// Motorway junction numbers from the installed map packs, for every navigator.
dm::map::TileJunctions& junctions() {
  static dm::map::TileJunctions j;
  return j;
}

// The UK's speed cameras and average-speed zones, for every navigator. Each
// keeps the one it started with, so replacing it never pulls it from under a drive.
std::mutex roadsideMutex;
std::shared_ptr<const dm::Roadside> roadsideNow;
std::shared_ptr<const dm::Roadside> roadside() {
  std::lock_guard<std::mutex> l(roadsideMutex);
  return roadsideNow;
}

// What the driver has said about roads, for drives started after it.
std::mutex answersMutex;
std::vector<dm::Answer> answersNow;

std::vector<std::string> split(const std::string& s, char by) {
  std::vector<std::string> v;
  for (size_t at = 0;;) {
    const size_t end = s.find(by, at);
    v.push_back(s.substr(at, end == std::string::npos ? end : end - at));
    if (end == std::string::npos) return v;
    at = end + 1;
  }
}
std::vector<std::string> fromJava(JNIEnv* env, jobjectArray a) {
  std::vector<std::string> v;
  for (jsize i = 0; i < env->GetArrayLength(a); ++i) {
    auto js = static_cast<jstring>(env->GetObjectArrayElement(a, i));
    const char* c = env->GetStringUTFChars(js, nullptr);
    v.emplace_back(c);
    env->ReleaseStringUTFChars(js, c);
    env->DeleteLocalRef(js);
  }
  return v;
}

// Live trouble on the roads, for plans and drives from now on; null when none is known.
std::mutex liveMutex;
std::shared_ptr<const dm::LiveRoads> liveNow;
// What is driven, and the roads its rules keep it off; live trouble and rules together, worked out when either changes.
std::shared_ptr<dm::RoadRules> rules;
std::shared_ptr<const dm::LiveRoads> rulesNow, bothNow;
dm::Vehicle vehicleNow;
std::shared_ptr<const dm::LiveRoads> live() {
  std::lock_guard<std::mutex> l(liveMutex);
  return bothNow;
}
dm::Vehicle vehicle() {
  std::lock_guard<std::mutex> l(liveMutex);
  return vehicleNow;
}
std::shared_ptr<dm::RoadRules> roadRules() {
  std::lock_guard<std::mutex> l(liveMutex);
  return rules;
}

// The navigator and the state of its last update, so Kotlin can read the texts.
struct NavHolder {
  dm::Navigator nav;
  dm::NavState last;
  std::shared_ptr<const dm::Roadside> side;
  NavHolder(const dm::RoutingCore& c, const dm::TagSource& t) : nav(c, t), side(roadside()) {
    nav.setJunctions(&junctions());
    nav.setRoadside(side.get());
    nav.setClock([] { return static_cast<int64_t>(std::time(nullptr)); });
    std::lock_guard<std::mutex> l(answersMutex);
    nav.setAnswers(answersNow);
  }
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

// The region map packs to read motorway junction numbers from (replaces the list).
JNIEXPORT void JNICALL Java_com_drivemate_app_engine_Navigation_nativeSetMapFiles(JNIEnv* env, jclass,
                                                                                jobjectArray paths) {
  junctions().clear();
  const jsize n = env->GetArrayLength(paths);
  for (jsize i = 0; i < n; ++i) {
    auto js = static_cast<jstring>(env->GetObjectArrayElement(paths, i));
    const char* c = env->GetStringUTFChars(js, nullptr);
    junctions().addFile(c);
    env->ReleaseStringUTFChars(js, c);
    env->DeleteLocalRef(js);
  }
}

// What the arrival time allows for: the usual delay for the time, and the driver's own pace.
JNIEXPORT void JNICALL Java_com_drivemate_app_engine_Navigation_nativeSetConditions(JNIEnv*, jobject, jlong h, jdouble busyness,
                                                                                  jdouble pace, jdouble minute) {
  holder(h)->nav.setConditions({busyness, pace, minute});
}

JNIEXPORT jdouble JNICALL Java_com_drivemate_app_engine_Engine_nativeTypicalBusyness(JNIEnv*, jobject, jint weekday, jdouble hour) {
  return dm::typicalBusyness(weekday, hour);
}

JNIEXPORT jdouble JNICALL Java_com_drivemate_app_engine_Engine_nativeLearnedPace(JNIEnv* env, jobject, jdoubleArray ratios) {
  std::vector<double> v(static_cast<size_t>(env->GetArrayLength(ratios)));
  env->GetDoubleArrayRegion(ratios, 0, static_cast<jsize>(v.size()), v.data());
  return dm::learnedPace(v);
}

// The camera file's text (assets/roadside). Returns how many cameras it holds.
JNIEXPORT jint JNICALL Java_com_drivemate_app_engine_Navigation_nativeSetRoadside(JNIEnv* env, jclass, jbyteArray text) {
  std::string s(static_cast<size_t>(env->GetArrayLength(text)), '\0');
  env->GetByteArrayRegion(text, 0, static_cast<jsize>(s.size()), reinterpret_cast<jbyte*>(s.data()));
  auto r = std::make_shared<const dm::Roadside>(dm::Roadside::parse(s));
  std::lock_guard<std::mutex> l(roadsideMutex);
  roadsideNow = r;
  return static_cast<jint>(r->cameraCount());
}

// The driver's answers, each as: limit or lanes (0/1), both ways (0/1), mph, lanes, "lat,lon;lat,lon;..." - tab separated.
JNIEXPORT void JNICALL Java_com_drivemate_app_engine_Navigation_nativeSetAnswers(JNIEnv* env, jclass, jobjectArray lines) {
  std::vector<dm::Answer> list;
  for (const std::string& line : fromJava(env, lines)) {
    const auto f = split(line, '\t');
    if (f.size() != 5) continue;
    dm::Answer a;
    a.kind = f[0] == "1" ? dm::Difference::Kind::Lanes : dm::Difference::Kind::Limit;
    a.bothWays = f[1] == "1";
    a.mph = std::atoi(f[2].c_str());
    a.lanes = f[3];
    for (const std::string& p : split(f[4], ';')) {
      dm::LatLon at;
      if (std::sscanf(p.c_str(), "%lf,%lf", &at.lat, &at.lon) == 2) a.points.push_back(at);
    }
    list.push_back(std::move(a));
  }
  std::lock_guard<std::mutex> l(answersMutex);
  answersNow = std::move(list);
}

// A provider's limits (from, to, mph) and lanes (from, to, and "left|through;right*right": after the * the arrow to follow, on the lanes to use).
JNIEXPORT void JNICALL Java_com_drivemate_app_engine_Navigation_nativeSetProvider(JNIEnv* env, jobject, jlong h, jdoubleArray limits,
                                                                                jdoubleArray laneAt, jobjectArray lanes) {
  auto read = [&](jdoubleArray a) {
    std::vector<double> v(static_cast<size_t>(env->GetArrayLength(a)));
    env->GetDoubleArrayRegion(a, 0, static_cast<jsize>(v.size()), v.data());
    return v;
  };
  const auto l = read(limits), at = read(laneAt);
  const auto texts = fromJava(env, lanes);
  std::vector<dm::LimitStretch> ls;
  for (size_t i = 0; i + 2 < l.size(); i += 3) ls.push_back({l[i], l[i + 1], static_cast<int>(l[i + 2])});
  std::vector<dm::LaneStretch> ns;
  for (size_t i = 0; i < texts.size() && 2 * i + 1 < at.size(); ++i) {
    dm::LaneStretch s{at[2 * i], at[2 * i + 1], {}};
    std::vector<std::string> follow;
    for (const std::string& lane : split(texts[i], '|')) {
      const size_t star = lane.find('*');
      s.lanes.arrows.push_back(lane.substr(0, star));
      s.lanes.use.push_back(star != std::string::npos);
      follow.push_back(star == std::string::npos ? "" : lane.substr(star + 1));
    }
    // Known for every lane to use, or left to the engine.
    bool all = true;
    for (size_t k = 0; k < follow.size(); ++k) all &= !s.lanes.use[k] || !follow[k].empty();
    if (all) s.lanes.follow = follow;
    ns.push_back(std::move(s));
  }
  holder(h)->nav.setProvider(ls, ns);
}

// Where our map said something else on the roads driven, each as: limit or lanes (0/1), rank, road, OpenStreetMap way,
// one way (0/1), heading, our mph, our lanes, "lat,lon;...", the provider's mph and lanes - tab separated.
namespace {
std::string lineOf(const dm::Difference& d) {
    std::string road = d.road;
    std::replace(road.begin(), road.end(), '\t', ' ');
    char b[64];
    std::snprintf(b, sizeof b, "\t%.0f\t%d\t", d.headingDeg, d.mapMph);
    std::string s = std::to_string(static_cast<int>(d.kind)) + "\t" + std::to_string(d.rank) + "\t" + road + "\t" +
                    std::to_string(d.way) + "\t" + (d.oneWay ? "1" : "0") + b + d.mapLanes + "\t";
    for (size_t i = 0; i < d.points.size(); ++i) {
      std::snprintf(b, sizeof b, "%s%.6f,%.6f", i ? ";" : "", d.points[i].lat, d.points[i].lon);
      s += b;
    }
    return s + "\t" + std::to_string(d.theirMph) + "\t" + d.theirLanes + "\t" + d.mapSays + "\t" + d.theirSays;
}
}  // namespace

JNIEXPORT jobjectArray JNICALL Java_com_drivemate_app_engine_Navigation_nativeDifferences(JNIEnv* env, jobject, jlong h) {
  std::vector<std::string> v;
  for (const auto& d : holder(h)->nav.differences()) v.push_back(lineOf(d));
  return strings(env, v);
}

// What else the provider says of our route: from, to and FactStretch::Kind in threes, and a text for each. asked: 1 tolls, 2 unpaved, 4 numbers.
JNIEXPORT void JNICALL Java_com_drivemate_app_engine_Navigation_nativeCompareRoads(JNIEnv* env, jobject, jlong h, jdoubleArray at, jobjectArray texts, jint asked) {
  std::vector<double> v(static_cast<size_t>(env->GetArrayLength(at)));
  env->GetDoubleArrayRegion(at, 0, static_cast<jsize>(v.size()), v.data());
  const auto t = fromJava(env, texts);
  std::vector<dm::FactStretch> facts;
  for (size_t i = 0; i < t.size() && 3 * i + 2 < v.size(); ++i) facts.push_back({v[3 * i], v[3 * i + 1], static_cast<dm::FactStretch::Kind>(static_cast<int>(v[3 * i + 2])), t[i]});
  holder(h)->nav.compareRoads(facts, (asked & 1) != 0, (asked & 2) != 0, (asked & 4) != 0);
}

// Those still to come: where each begins and ends along the route, then as nativeDifferences.
JNIEXPORT jobjectArray JNICALL Java_com_drivemate_app_engine_Navigation_nativeDifferencesAhead(JNIEnv* env, jobject, jlong h) {
  std::vector<std::string> v;
  for (const auto& d : holder(h)->nav.differencesAhead()) v.push_back(std::to_string(d.fromM) + "\t" + std::to_string(d.toM) + "\t" + lineOf(d));
  return strings(env, v);
}

// The driver's own limit for the road the car is on; the stretch and what was shown before, or null when it is not on the route.
JNIEXPORT jstring JNICALL Java_com_drivemate_app_engine_Navigation_nativeCorrectLimit(JNIEnv* env, jobject, jlong h, jint mph) {
  const auto d = holder(h)->nav.correctLimit(mph);
  return d ? toJava(env, lineOf(*d)) : nullptr;
}

// The live trouble known now, for this drive's reroutes; and planning again from the car with it (true when done).
JNIEXPORT void JNICALL Java_com_drivemate_app_engine_Navigation_nativeUseLive(JNIEnv*, jobject, jlong h) {
  holder(h)->nav.setLive(live());
  holder(h)->nav.setVehicle(vehicle());
}
JNIEXPORT jboolean JNICALL Java_com_drivemate_app_engine_Navigation_nativeReplan(JNIEnv*, jobject, jlong h, jdouble lat, jdouble lon,
                                                                               jdouble heading) {
  try {
    return holder(h)->nav.replan({lat, lon}, heading);
  } catch (const std::exception&) {
    return JNI_FALSE;
  }
}
// The stop still to come, as lat, lon; empty when there is none.
JNIEXPORT jdoubleArray JNICALL Java_com_drivemate_app_engine_Navigation_nativeStop(JNIEnv* env, jobject, jlong h) {
  std::vector<double> v;
  for (const dm::LatLon& s : holder(h)->nav.stops()) v.insert(v.end(), {s.lat, s.lon});
  jdoubleArray out = env->NewDoubleArray(static_cast<jsize>(v.size()));
  env->SetDoubleArrayRegion(out, 0, static_cast<jsize>(v.size()), v.data());
  return out;
}

namespace {
std::vector<dm::LatLon> pointsOf(JNIEnv* env, jdoubleArray latLon) {
  std::vector<double> v(static_cast<size_t>(env->GetArrayLength(latLon)));
  env->GetDoubleArrayRegion(latLon, 0, static_cast<jsize>(v.size()), v.data());
  std::vector<dm::LatLon> out;
  for (size_t i = 0; i + 1 < v.size(); i += 2) out.push_back({v[i], v[i + 1]});
  return out;
}
}  // namespace

// What can be seen beside the road near the turns: kind, lat, lon, ...; and the word for each kind.
JNIEXPORT void JNICALL Java_com_drivemate_app_engine_Navigation_nativeSetLandmarks(JNIEnv* env, jobject, jlong h, jdoubleArray at, jobjectArray words) {
  std::vector<double> v(static_cast<size_t>(env->GetArrayLength(at)));
  env->GetDoubleArrayRegion(at, 0, static_cast<jsize>(v.size()), v.data());
  std::vector<dm::Landmark> all;
  for (size_t i = 0; i + 2 < v.size(); i += 3) all.push_back({static_cast<int>(v[i]), {v[i + 1], v[i + 2]}});
  std::vector<std::string> w;
  for (jsize i = 0; i < env->GetArrayLength(words); ++i) {
    auto s = static_cast<jstring>(env->GetObjectArrayElement(words, i));
    const char* c = env->GetStringUTFChars(s, nullptr);
    w.emplace_back(c ? c : "");
    if (c) env->ReleaseStringUTFChars(s, c);
    env->DeleteLocalRef(s);
  }
  holder(h)->nav.setLandmarks(all, w);
}

// All the stops still to be made: lat, lon, ... Null when there is a way through them, else why not (the old ones stay).
JNIEXPORT jstring JNICALL Java_com_drivemate_app_engine_Navigation_nativeSetStops(JNIEnv* env, jobject, jlong h, jdoubleArray stops,
                                                                                jdouble fromLat, jdouble fromLon, jdouble heading) {
  std::string err;
  if (!holder(h)->nav.setStops(pointsOf(env, stops), {fromLat, fromLon}, heading, &err)) return toJava(env, err);
  return nullptr;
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
//  offRoute, rerouted, arrived, onRouteLat, onRouteLon, roadRefStyle, motorway, alongM, onRoute, thenGapM, lowerLimitMph, lowerLimitInM]
JNIEXPORT jdoubleArray JNICALL Java_com_drivemate_app_engine_Navigation_nativeUpdate(
    JNIEnv* env, jobject, jlong h, jdouble t, jdouble lat, jdouble lon, jdouble speed, jdouble heading, jdouble acc,
    jboolean coasting, jdouble course, jdouble sensed, jdouble sensedSigma) {
  dm::GpsEstimate e;
  e.t = t;
  e.pos = {lat, lon};
  e.speedMps = speed;
  e.headingDeg = heading;
  e.accuracyM = acc;
  e.coasting = coasting;
  e.courseDeg = course;
  e.sensedMps = sensed;
  e.sensedSigma = sensedSigma;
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
                         (s.active && s.match.onRoute && !s.offRoute) ? 1.0 : 0.0, s.thenGapM, double(s.lowerLimitMph), s.lowerLimitInM, s.sectionMph, s.sectionActive ? 1.0 : 0.0,
                         s.nextCameraM, double(s.camerasAhead), s.nextSignalM, double(s.signalsAhead),
                         s.nextHumpM, double(s.humpsAhead),
                         double(static_cast<int>(s.incident.kind)), s.incidentInM, s.incident.delayS,
                         double(n->nav.differences().size()), s.liveDelayS, s.laneRangeM, double(s.passIndex), s.toPassM, s.turnRound ? 1.0 : 0.0, double(s.laneStage),
                         double(s.bendKind), s.bendRight ? 1.0 : 0.0, s.bendInM, double(s.stopsLeft), s.toStopM, s.toStopS,
                         s.sectionLeftM, double(s.sectionLimitMph), s.sectionWhole ? 1.0 : 0.0, s.sectionWaiting ? 1.0 : 0.0};
  return withSpots(env, v, s.spots);
}

// Things on the current route for the map: MarkerKind and metres along it, in pairs.
JNIEXPORT jdoubleArray JNICALL Java_com_drivemate_app_engine_Navigation_nativeRouteMarkers(JNIEnv* env, jobject, jlong h) {
  const dm::Guidance& g = holder(h)->nav.guidance();
  std::vector<double> v;
  auto add = [&](dm::map::MarkerKind k, double at) { v.insert(v.end(), {static_cast<double>(k), at}); };
  for (double at : g.camerasAtM) add(dm::map::MarkerKind::Camera, at);
  for (double at : g.signalsAtM) add(dm::map::MarkerKind::Signal, at);
  for (double at : g.humpsAtM) add(dm::map::MarkerKind::Hump, at);
  // For the immersive view, in one number with what it is: thousands, 1 to 3; five hundreds, one way; and half the road's width in decimetres.
  for (const dm::RoadProp& p : g.props) v.insert(v.end(), {1000.0 * (1 + p.kind) + (p.oneWay ? 500 : 0) + std::round(p.halfM * 10), p.atM});
  // Where the limit changes: 4000 and the new one. Not a change that is over at once, nor one in the first metres.
  int limit = g.pieces.empty() ? 0 : g.pieces[0].speedLimitMph;
  for (size_t i = 1; i < g.pieces.size() && i < g.pointAtM.size(); ++i) {
    const int now = g.pieces[i].speedLimitMph;
    if (now <= 0 || now == limit) continue;
    size_t k = i + 1;
    while (k < g.pieces.size() && g.pieces[k].speedLimitMph == now && g.pointAtM[k] - g.pointAtM[i] < 60) ++k;
    if (k < g.pointAtM.size() && g.pointAtM[k] - g.pointAtM[i] < 60) continue;
    if (limit > 0 && now < 200) v.insert(v.end(), {4000.0 + now, g.pointAtM[i]});
    limit = now;
  }
  if (!g.pointAtM.empty()) add(dm::map::MarkerKind::Destination, g.pointAtM.back());
  jdoubleArray out = env->NewDoubleArray(static_cast<jsize>(v.size()));
  env->SetDoubleArrayRegion(out, 0, static_cast<jsize>(v.size()), v.data());
  return out;
}

// The whole drive on one line (dm::routeRail) from the last update: the car's place, then kind, place, start, end, minutes and count of each mark.
JNIEXPORT jdoubleArray JNICALL Java_com_drivemate_app_engine_Navigation_nativeRail(JNIEnv* env, jobject, jlong h, jdouble gap) {
  const dm::Rail r = holder(h)->nav.rail(holder(h)->last.match.alongM, gap);
  std::vector<double> v = {r.car};
  for (const dm::RailMark& m : r.marks) v.insert(v.end(), {static_cast<double>(m.kind), m.at, m.fromAt, m.toAt, static_cast<double>(m.minutes), static_cast<double>(m.count)});
  jdoubleArray out = env->NewDoubleArray(static_cast<jsize>(v.size()));
  env->SetDoubleArrayRegion(out, 0, static_cast<jsize>(v.size()), v.data());
  return out;
}

// The lanes to draw on the road before its junctions, as text for the map (dm::map::writeDecks).
JNIEXPORT jbyteArray JNICALL Java_com_drivemate_app_engine_Navigation_nativeRouteLanes(JNIEnv* env, jobject, jlong h) {
  const auto& g = holder(h)->nav.guidance();
  const std::string s = dm::map::writeDecks(g.decks) + dm::map::writeRoads(g.runs, g.gapsAtM);
  jbyteArray out = env->NewByteArray(static_cast<jsize>(s.size()));
  env->SetByteArrayRegion(out, 0, static_cast<jsize>(s.size()), reinterpret_cast<const jbyte*>(s.data()));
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

// From the last update: [road name, road number, live trouble ahead in words, then what to say, one entry each].
JNIEXPORT jobjectArray JNICALL Java_com_drivemate_app_engine_Navigation_nativeTexts(JNIEnv* env, jobject, jlong h) {
  const dm::NavState& s = holder(h)->last;
  std::vector<std::string> v = {s.road.name, s.road.ref,
                                s.incident.kind == dm::IncidentKind::None ? "" : dm::incidentTitle(s.incident)};
  v.insert(v.end(), s.say.begin(), s.say.end());
  return strings(env, v);
}

JNIEXPORT void JNICALL Java_com_drivemate_app_engine_Navigation_nativeSection(
    JNIEnv*, jobject, jlong h, jdouble lat, jdouble lon, jdouble endLat, jdouble endLon) {
  holder(h)->nav.setSection({lat, lon}, {endLat, endLon});
}

namespace {
// Two fields: the arrows ("left|through;right"), and for each lane how far it is to be used (0 not, 1 will do, 2 best)
// with the arrow to follow ("0|2through").
std::string laneFields(const dm::LaneHint& l) {
  std::string arrows, use;
  for (size_t k = 0; k < l.arrows.size(); ++k) {
    arrows += (k ? "|" : "") + l.arrows[k];
    use += k ? "|" : "";
    use += !l.use[k] ? "0" : l.best.size() == l.use.size() && !l.best[k] ? "1" : "2";
    if (l.use[k] && k < l.follow.size()) use += l.follow[k];
  }
  return arrows + "\t" + use;
}
// The stages, each as laneFields with a '~' for the tab, between '#'; "" when there are none.
std::string stageFields(const std::vector<dm::LaneStage>& stages) {
  std::string out;
  for (size_t k = 0; k < stages.size(); ++k) {
    std::string f = laneFields(stages[k].lanes);
    f[f.find('\t')] = '~';
    out += (k ? "#" : "") + f;
  }
  return out;
}
}  // namespace

// The lanes at junctions the route goes straight through (Guidance::passes): road, then the two lane fields.
JNIEXPORT jobjectArray JNICALL Java_com_drivemate_app_engine_Navigation_nativePasses(JNIEnv* env, jobject, jlong h) {
  std::vector<std::string> v;
  for (const dm::LanePass& p : holder(h)->nav.guidance().passes) v.push_back(p.road + "\t" + laneFields(p.lanes) + "\t" + stageFields(p.stages) + "\t" + std::to_string(p.ring));
  return strings(env, v);
}

// Step fields are tab-separated. The last field lists the chosen then alternative
// branch bearings, measured relative to the incoming direction.

JNIEXPORT jobjectArray JNICALL Java_com_drivemate_app_engine_Navigation_nativeSteps(JNIEnv* env, jobject, jlong h) {
  std::vector<std::string> v;
  for (const dm::Step& st : holder(h)->nav.guidance().steps) {
    std::string branches;
    for (double angle : st.branches) branches += (branches.empty() ? "" : ",") + std::to_string(angle);
    std::string arms;
    for (size_t k = 0; k < st.ringArmsDeg.size(); ++k) arms += (k ? "," : "") + std::to_string(static_cast<int>(st.ringArmsDeg[k]));
    v.push_back(std::to_string(static_cast<int>(st.type)) + "\t" + std::to_string(st.roundaboutExit) + "\t" + st.road +
                "\t" + st.ref + "\t" + std::to_string(refStyle(st.refStyle)) + "\t" + st.towards + "\t" + st.text +
                "\t" + laneFields(st.lanes) + "\t" + std::to_string(st.turnDeg) + "\t" + std::to_string(st.atM) +
                "\t" + st.junction + "\t" + arms + "\t" + std::to_string(st.ringExitDeg) + "\t" +
                std::to_string(st.leaveAtM) + "\t" + branches + "\t" + stageFields(st.stages));
  }
  return strings(env, v);
}


// ---------------------------------------------------------------- route preview
namespace {
struct PlanHolder {
  std::vector<dm::Route> routes;
  std::vector<dm::RouteSummary> summaries;
  dm::LatLon to;
};
PlanHolder* plan(jlong h) { return reinterpret_cast<PlanHolder*>(h); }

std::shared_ptr<const dm::Terrain> ground;  // under liveMutex
std::shared_ptr<const std::vector<dm::Charger>> chargers;
std::shared_ptr<const dm::Doors> doors;

constexpr auto kept = [](const auto& what) {
  std::lock_guard<std::mutex> l(liveMutex);
  return what;
};

std::string bytesOf(JNIEnv* env, jbyteArray text) {
  std::string s(static_cast<size_t>(env->GetArrayLength(text)), '\0');
  env->GetByteArrayRegion(text, 0, static_cast<jsize>(s.size()), reinterpret_cast<jbyte*>(s.data()));
  return s;
}

// 1 motorways, 2 tolls, 4 ferries, 8 unpaved; 16 the shortest, 32 the least fuel, 64 it is electric; 128 the easier junctions (nativePlan only); 256 the most scenic.
dm::RouteOptions avoidOptions(int avoid) {
  dm::RouteOptions o;
  o.avoidMotorways = (avoid & 1) != 0;
  o.avoidTolls = (avoid & 2) != 0;
  o.avoidFerries = (avoid & 4) != 0;
  o.avoidUnpaved = (avoid & 8) != 0;
  if (avoid & 16) o.goal = dm::RouteGoal::Shortest;
  if (avoid & 256) {
    o.goal = dm::RouteGoal::Scenic;
    o.terrain = kept(ground);
  }
  if (avoid & 32) {
    o.goal = dm::RouteGoal::LeastFuel;
    o.energy = std::make_shared<const dm::EnergyModel>(dm::EnergyModel::of(vehicle(), (avoid & 64) != 0));
    o.terrain = kept(ground);
  }
  return o;
}
}  // namespace

JNIEXPORT jboolean JNICALL Java_com_drivemate_app_engine_Planner_nativeTerrain(JNIEnv* env, jclass, jstring path) {
  const char* p = env->GetStringUTFChars(path, nullptr);
  const auto t = dm::Terrain::open(p);
  env->ReleaseStringUTFChars(path, p);
  std::lock_guard<std::mutex> l(liveMutex);
  if (t) ground = t;
  return t != nullptr;
}

JNIEXPORT jint JNICALL Java_com_drivemate_app_engine_Charging_nativeLoad(JNIEnv* env, jclass, jbyteArray text) {
  auto list = std::make_shared<const std::vector<dm::Charger>>(dm::parseChargers(bytesOf(env, text)));
  std::lock_guard<std::mutex> l(liveMutex);
  chargers = list;
  return static_cast<jint>(list->size());
}

// "state endShare driveS chargeS", then for each stop its place, name, network, kW, cars at once, day last seen, arrive, leave, minutes
// and the place and name of another one near it (nothing when there is none). Tab separated.
JNIEXPORT jobjectArray JNICALL Java_com_drivemate_app_engine_Charging_nativePlan(JNIEnv* env, jclass, jlong coreH, jdoubleArray at, jint avoid, jdoubleArray battery) {
  const auto list = kept(chargers);
  jdouble p[5], b[6];
  env->GetDoubleArrayRegion(at, 0, 5, p);
  env->GetDoubleArrayRegion(battery, 0, 6, b);
  dm::BatteryOf of;
  of.fullM = b[0], of.nowShare = b[1], of.reserveShare = b[2], of.plug = static_cast<int>(b[3]), of.kwh = b[4], of.mostKw = b[5];
  dm::RouteOptions o = avoidOptions(avoid & 15);
  o.headingDeg = p[4];
  o.live = live();
  try {
    const auto t = kept(ground);
    static const std::vector<dm::Charger> none;
    const auto& all = list ? *list : none;
    const dm::ChargePlan plan = dm::planCharging(*core(coreH), {p[0], p[1]}, {p[2], p[3]}, o, all, of, t.get());
    const auto num = [](double v) { return std::to_string(v); };
    std::vector<std::string> out{num(static_cast<int>(plan.state)) + "\t" + num(plan.endShare) + "\t" + num(plan.driveS) + "\t" + num(plan.chargeS)};
    for (const auto& s : plan.stops) {
      const dm::Charger& c = all[static_cast<size_t>(s.charger)];
      double kw = 0;
      for (int k = 0; k < 3; ++k)
        if (of.plug < 0 || of.plug == k) kw = std::max(kw, c.kw[k]);
      std::string line = num(c.pos.lat) + "\t" + num(c.pos.lon) + "\t" + c.name + "\t" + c.network + "\t" + num(kw) + "\t" + std::to_string(c.cars) + "\t" + c.seen + "\t" + num(s.arriveShare) + "\t" +
                         num(s.leaveShare) + "\t" + num(s.minutes);
      if (s.spare >= 0) {
        const dm::Charger& x = all[static_cast<size_t>(s.spare)];
        line += "\t" + num(x.pos.lat) + "\t" + num(x.pos.lon) + "\t" + (x.name.empty() ? x.network : x.name);
      }
      out.push_back(line);
    }
    return strings(env, out);
  } catch (const std::exception& e) {
    throwIo(env, e.what());
    return nullptr;
  }
}

JNIEXPORT jint JNICALL Java_com_drivemate_app_engine_Doors_nativeLoad(JNIEnv* env, jclass, jbyteArray text) {
  const auto d = dm::Doors::parse(bytesOf(env, text));
  std::lock_guard<std::mutex> l(liveMutex);
  doors = d;
  return static_cast<jint>(d->size());
}

// lat, lon, kind (the letter's number) for each way in, the best first.
JNIEXPORT jdoubleArray JNICALL Java_com_drivemate_app_engine_Doors_nativeOf(JNIEnv* env, jclass, jstring name, jdouble lat, jdouble lon) {
  const auto d = kept(doors);
  std::vector<double> v;
  if (d) {
    const char* n = env->GetStringUTFChars(name, nullptr);
    for (const dm::Door& x : d->of(n, {lat, lon})) v.insert(v.end(), {x.pos.lat, x.pos.lon, static_cast<double>(x.kind)});
    env->ReleaseStringUTFChars(name, n);
  }
  jdoubleArray out = env->NewDoubleArray(static_cast<jsize>(v.size()));
  env->SetDoubleArrayRegion(out, 0, static_cast<jsize>(v.size()), v.data());
  return out;
}

// The quickest order for stops (lat, lon, ...): their places in it, then the driving time as given and as found.
JNIEXPORT jdoubleArray JNICALL Java_com_drivemate_app_engine_Planner_nativeBestOrder(JNIEnv* env, jclass, jlong coreH, jdouble fromLat, jdouble fromLon,
                                                                                   jdoubleArray stops, jdouble toLat, jdouble toLon, jint avoid) {
  const dm::StopOrder o = dm::bestOrder(*core(coreH), {fromLat, fromLon}, pointsOf(env, stops), {toLat, toLon}, avoidOptions(avoid & 15));
  std::vector<double> v(o.order.begin(), o.order.end());
  v.insert(v.end(), {o.wasS, o.nowS});
  jdoubleArray out = env->NewDoubleArray(static_cast<jsize>(v.size()));
  env->SetDoubleArrayRegion(out, 0, static_cast<jsize>(v.size()), v.data());
  return out;
}

// Up to 3 routes for the preview. Throws IOException when there is no route.
JNIEXPORT jlong JNICALL Java_com_drivemate_app_engine_Planner_nativePlan(JNIEnv* env, jclass, jlong coreH, jlong waysH,
                                                                        jdouble fromLat, jdouble fromLon, jdouble toLat,
                                                                        jdouble toLon, jdouble heading, jint avoid,
                                                                        jdouble busyness, jdouble pace,
                                                                        jdoubleArray stopsAt, jint minute, jdouble weekMinute) {
  std::vector<double> stops(static_cast<size_t>(env->GetArrayLength(stopsAt)));
  env->GetDoubleArrayRegion(stopsAt, 0, static_cast<jsize>(stops.size()), stops.data());
  auto p = std::make_unique<PlanHolder>();
  p->to = {toLat, toLon};
  dm::RouteOptions o = avoidOptions(avoid);
  o.headingDeg = heading;
  // The easier junctions: more ways to choose from, and each hard one counts as minutes.
  const bool easy = (avoid & 128) != 0;
  constexpr double kHardS = 180.0;
  constexpr size_t kShown = 3;
  o.wanted = easy ? 6 : static_cast<int>(kShown);
  const dm::RouteGoal goal = o.goal;
  o.live = live();
  o.departUtcS = static_cast<int64_t>(std::time(nullptr));
  try {
    if (stops.size() < 2) {
      p->routes = core(coreH)->routes({fromLat, fromLon}, {toLat, toLon}, o);
    } else {
      o.wanted = 1;
      dm::LatLon at{fromLat, fromLon};
      dm::Route whole;
      for (size_t i = 0; i + 1 < stops.size(); i += 2) {
        const dm::LatLon stop{stops[i], stops[i + 1]};
        whole = dm::joinRoutes(whole, core(coreH)->routes(at, stop, o).front());
        at = stop;
        o.headingDeg = std::nan("");
        o.departUtcS = 0;  // how long the stop takes is not known
      }
      p->routes = {dm::joinRoutes(whole, core(coreH)->routes(at, {toLat, toLon}, o).front())};
    }
    const auto* tags = reinterpret_cast<dm::WayTagsFile*>(waysH);
    const auto side = roadside();
    std::vector<std::pair<dm::RouteSummary, dm::Route>> all;
    for (auto& r : p->routes) {
      auto s = dm::summarizeRoute(r, *tags, {busyness, pace, weekMinute}, vehicle(), side.get());
      all.emplace_back(std::move(s), std::move(r));
    }
    // Quickest first by the time it really takes: lights and busy roads can make the router's favourite slower.
    // With live trouble, by that too; a way that is shut comes last.
    // So does one with a limit this vehicle is over.
    const auto r = roadRules();
    const dm::Vehicle v = vehicle();
    std::unordered_map<const void*, int> over;
    for (const auto& x : all)
      if (r)
        for (const auto& l : r->passed(x.second, v, minute)) over[x.second.points.data()] += l.endsThere ? 0 : 1;
    // The shortest or the thriftiest, when that was asked for, stays first unless it is shut or too low.
    auto time = [&](const auto& x) {
      const auto o = over.find(x.second.points.data());
      return (goal != dm::RouteGoal::Quickest && x.second.goal == goal ? 0.0 : x.first.seconds) + (easy ? kHardS * x.first.hard : 0.0) + x.second.liveDelayS + (x.second.closed ? 1e6 : 0.0) + (o == over.end() ? 0.0 : 1e5 * o->second);
    };
    std::stable_sort(all.begin(), all.end(), [&](const auto& a, const auto& b) { return time(a) < time(b); });
    if (all.size() > kShown) all.resize(kShown);
    p->routes.clear();
    for (auto& [s, r] : all) {
      p->summaries.push_back(std::move(s));
      p->routes.push_back(std::move(r));
    }
  } catch (const std::exception& e) {
    throwIo(env, e.what());
    return 0;
  }
  return reinterpret_cast<jlong>(p.release());
}

namespace {
// "C name low high banned note atM" and "L kind value endsThere atM", tab separated.
std::vector<std::string> ruleLines(const dm::Route& r, int minute, int day) {
  std::vector<std::string> out;
  const auto rr = roadRules();
  if (!rr) return out;
  const dm::Vehicle v = vehicle();
  for (const auto& c : rr->charges(r, v, minute, day))
    out.push_back("C\t" + c.name + "\t" + std::to_string(c.lowPence) + "\t" + std::to_string(c.highPence) + "\t" + (c.banned ? "1" : "0") + "\t" + c.note + "\t" + std::to_string(c.atM));
  for (const auto& l : rr->passed(r, v, minute))
    out.push_back(std::string("L\t") + l.kind + "\t" + std::to_string(l.value) + "\t" + (l.endsThere ? "1" : "0") + "\t" + std::to_string(l.atM));
  return out;
}
}  // namespace

JNIEXPORT jobjectArray JNICALL Java_com_drivemate_app_engine_Planner_nativeRules(JNIEnv* env, jclass, jlong h, jint i, jint minute, jint day) {
  return strings(env, ruleLines(plan(h)->routes.at(static_cast<size_t>(i)), minute, day));
}

JNIEXPORT jobjectArray JNICALL Java_com_drivemate_app_engine_Navigation_nativeRules(JNIEnv* env, jobject, jlong h, jint minute, jint day) {
  return strings(env, ruleLines(holder(h)->nav.route(), minute, day));
}

JNIEXPORT jboolean JNICALL Java_com_drivemate_app_engine_RoadRules_nativeLoad(JNIEnv* env, jclass, jbyteArray text) {
  std::string s(static_cast<size_t>(env->GetArrayLength(text)), '\0');
  env->GetByteArrayRegion(text, 0, static_cast<jsize>(s.size()), reinterpret_cast<jbyte*>(s.data()));
  auto r = dm::RoadRules::read(s);
  std::lock_guard<std::mutex> l(liveMutex);
  rules = r;
  return r != nullptr;
}

JNIEXPORT jboolean JNICALL Java_com_drivemate_app_engine_RoadRules_nativeBound(JNIEnv*, jclass, jlong coreH) {
  const auto r = roadRules();
  return r && r->boundTo(*core(coreH));
}

// Made anew and then put in place: a plan may be reading the old ones.
JNIEXPORT jboolean JNICALL Java_com_drivemate_app_engine_RoadRules_nativeBind(JNIEnv* env, jclass, jlong coreH, jstring cache) {
  auto r = roadRules();
  if (!r) return false;
  if (r->boundTo(*core(coreH))) return true;
  auto fresh = std::make_shared<dm::RoadRules>(*r);
  const char* c = env->GetStringUTFChars(cache, nullptr);
  fresh->bind(*core(coreH), c);
  env->ReleaseStringUTFChars(cache, c);
  std::lock_guard<std::mutex> l(liveMutex);
  rules = fresh;
  return true;
}

JNIEXPORT void JNICALL Java_com_drivemate_app_engine_RoadRules_nativeUse(JNIEnv*, jclass, jlong coreH, jint kind, jdouble height, jdouble width, jdouble length,
                                                                        jdouble weight, jboolean clean, jboolean avoid, jdouble lat, jdouble lon, jint minute, jdouble axle) {
  dm::Vehicle v{static_cast<dm::Vehicle::Class>(kind), height, width, length, weight, clean == JNI_TRUE, avoid == JNI_TRUE};
  v.axleT = axle;
  const auto r = roadRules();
  const auto roads = r && r->boundTo(*core(coreH)) ? r->roads(v, {lat, lon}, minute) : nullptr;
  std::lock_guard<std::mutex> l(liveMutex);
  vehicleNow = v;
  rulesNow = roads;
  bothNow = dm::together(liveNow, rulesNow);
}

JNIEXPORT jobjectArray JNICALL Java_com_drivemate_app_engine_RoadRules_nativeDates(JNIEnv* env, jclass) {
  const auto r = roadRules();
  return strings(env, r ? std::vector<std::string>{r->pricesDate(), r->mapDate()} : std::vector<std::string>{"", ""});
}

JNIEXPORT void JNICALL Java_com_drivemate_app_engine_Planner_nativeFree(JNIEnv*, jclass, jlong h) { delete plan(h); }

JNIEXPORT jint JNICALL Java_com_drivemate_app_engine_Planner_nativeCount(JNIEnv*, jclass, jlong h) {
  return static_cast<jint>(plan(h)->routes.size());
}

// metres, seconds, motorway metres, toll (0/1), ferry (0/1), seconds on clear roads, closed (0/1), what it was chosen for, cameras, humps, traffic lights, hard junctions
JNIEXPORT jdoubleArray JNICALL Java_com_drivemate_app_engine_Planner_nativeInfo(JNIEnv* env, jclass, jlong h, jint i) {
  const auto& s = plan(h)->summaries.at(static_cast<size_t>(i));
  const jdouble v[] = {s.metres, s.seconds, s.motorwayM, s.toll ? 1.0 : 0.0, s.ferry ? 1.0 : 0.0, s.quietSeconds,
                       plan(h)->routes.at(static_cast<size_t>(i)).closed ? 1.0 : 0.0,
                       static_cast<double>(plan(h)->routes.at(static_cast<size_t>(i)).goal),
                       static_cast<double>(s.cameras), static_cast<double>(s.humps), static_cast<double>(s.lights), static_cast<double>(s.hard)};
  jdoubleArray out = env->NewDoubleArray(12);
  env->SetDoubleArrayRegion(out, 0, 12, v);
  return out;
}

JNIEXPORT jstring JNICALL Java_com_drivemate_app_engine_Planner_nativeFirstAction(JNIEnv* env, jclass, jlong h, jint i) {
  return env->NewStringUTF(plan(h)->summaries.at(static_cast<size_t>(i)).firstAction.c_str());
}

JNIEXPORT jobjectArray JNICALL Java_com_drivemate_app_engine_Planner_nativeVia(JNIEnv* env, jclass, jlong h, jint i) {
  return strings(env, plan(h)->summaries.at(static_cast<size_t>(i)).via);
}

JNIEXPORT jdoubleArray JNICALL Java_com_drivemate_app_engine_Planner_nativePoints(JNIEnv* env, jclass, jlong h, jint i) {
  const auto& pts = plan(h)->routes.at(static_cast<size_t>(i)).points;
  std::vector<double> v;
  v.reserve(pts.size() * 2);
  for (const auto& p : pts) v.insert(v.end(), {p.lat, p.lon});
  jdoubleArray out = env->NewDoubleArray(static_cast<jsize>(v.size()));
  env->SetDoubleArrayRegion(out, 0, static_cast<jsize>(v.size()), v.data());
  return out;
}

JNIEXPORT void JNICALL Java_com_drivemate_app_engine_Navigation_nativeStartWith(JNIEnv*, jobject, jlong navH, jlong planH,
                                                                               jint i, jint avoid) {
  PlanHolder* p = plan(planH);
  holder(navH)->nav.setOptions(avoidOptions(avoid));
  holder(navH)->nav.startWith(p->routes.at(static_cast<size_t>(i)), p->to);
}

// Adds a stop on the way to the destination. Returns null when planned, else why not.
JNIEXPORT jstring JNICALL Java_com_drivemate_app_engine_Navigation_nativeAddStop(
    JNIEnv* env, jobject, jlong navH, jdouble stopLat, jdouble stopLon, jdouble fromLat, jdouble fromLon, jdouble heading) {
  std::string err;
  if (!holder(navH)->nav.addStop({stopLat, stopLon}, {fromLat, fromLon}, heading, &err)) return toJava(env, err);
  return nullptr;
}

JNIEXPORT void JNICALL Java_com_drivemate_app_engine_Navigation_nativeClearStop(JNIEnv*, jobject, jlong navH) {
  holder(navH)->nav.clearStop();
}

JNIEXPORT void JNICALL Java_com_drivemate_app_engine_Navigation_nativeSetSpeech(JNIEnv*, jobject, jlong navH, jdouble leadS, jboolean sayBends, jboolean cameras, jboolean brief) {
  holder(navH)->nav.setBrief(brief == JNI_TRUE);
  holder(navH)->nav.setSpeech(leadS, sayBends);
  holder(navH)->nav.setCameraWarnings(cameras);
}

JNIEXPORT void JNICALL Java_com_drivemate_app_engine_Navigation_nativeSetAutoReroute(JNIEnv*, jobject, jlong navH, jboolean on) {
  holder(navH)->nav.setAutoReroute(on == JNI_TRUE);
}

// What each line to say from the last update is about: route, step (-1 none) and how far along the route it holds, three numbers each.
JNIEXPORT jdoubleArray JNICALL Java_com_drivemate_app_engine_Navigation_nativeCues(JNIEnv* env, jobject, jlong h) {
  std::vector<double> v;
  for (const std::string& line : holder(h)->last.say) {
    const dm::Navigator::Cue c = holder(h)->nav.cueOf(line);
    v.insert(v.end(), {static_cast<double>(c.route), static_cast<double>(c.step), c.untilM, static_cast<double>(static_cast<int>(c.kind))});
  }
  jdoubleArray out = env->NewDoubleArray(static_cast<jsize>(v.size()));
  env->SetDoubleArrayRegion(out, 0, static_cast<jsize>(v.size()), v.data());
  return out;
}

// ---------------------------------------------------------------- driving with no destination
namespace {
struct FreeHolder {
  dm::FreeDrive drive;
  dm::FreeDriveState last;
  FreeHolder(const dm::RoutingCore& c, const dm::TagSource& t) : drive(c, t, roadside()) { drive.setVehicle(vehicle()); }
};
FreeHolder* freeHolder(jlong h) { return reinterpret_cast<FreeHolder*>(h); }
}  // namespace

JNIEXPORT jlong JNICALL Java_com_drivemate_app_engine_FreeDrive_nativeCreate(JNIEnv*, jobject, jlong core, jlong ways) {
  return reinterpret_cast<jlong>(new FreeHolder(*reinterpret_cast<dm::RoutingCore*>(core), *reinterpret_cast<dm::WayTagsFile*>(ways)));
}

JNIEXPORT void JNICALL Java_com_drivemate_app_engine_FreeDrive_nativeDestroy(JNIEnv*, jobject, jlong h) { delete freeHolder(h); }

// One position: [sure, road number style, limit, place on the road, metres to the next camera or -1, 1 where it begins a section].
JNIEXPORT jdoubleArray JNICALL Java_com_drivemate_app_engine_FreeDrive_nativeUpdate(JNIEnv* env, jobject, jlong h, jdouble t, jdouble lat, jdouble lon,
                                                                                   jdouble speed, jdouble heading, jint track, jdouble leadS, jboolean cameras) {
  dm::GpsEstimate e;
  e.t = t;
  e.pos = {lat, lon};
  e.speedMps = speed;
  e.headingDeg = heading;
  e.track = static_cast<dm::TrackState>(track);
  e.valid = true;
  FreeHolder* f = freeHolder(h);
  f->drive.setSpeech(leadS, cameras == JNI_TRUE);
  try {
    f->last = f->drive.update(e);
  } catch (const std::exception&) {
    f->last = dm::FreeDriveState{};
  }
  const dm::FreeDriveState& s = f->last;
  const jdouble v[] = {s.sure ? 1.0 : 0.0, double(refStyle(s.refStyle)), double(s.limitMph), s.place.lat, s.place.lon, s.nextCameraM, s.averageCameras ? 1.0 : 0.0};
  return withSpots(env, v, s.spots);
}

// [road name, road number, then what to say].
JNIEXPORT jobjectArray JNICALL Java_com_drivemate_app_engine_FreeDrive_nativeTexts(JNIEnv* env, jobject, jlong h) {
  const dm::FreeDriveState& s = freeHolder(h)->last;
  std::vector<std::string> v = {s.name, s.ref};
  v.insert(v.end(), s.say.begin(), s.say.end());
  return strings(env, v);
}

// ---------------------------------------------------------------- search
// ---- On foot ----

JNIEXPORT jlong JNICALL Java_com_drivemate_app_engine_WalkPaths_nativeOpen(JNIEnv* env, jclass, jstring path) {
  const char* c = env->GetStringUTFChars(path, nullptr);
  auto w = dm::WalkPaths::open(c);
  env->ReleaseStringUTFChars(path, c);
  return reinterpret_cast<jlong>(w.release());
}

JNIEXPORT void JNICALL Java_com_drivemate_app_engine_WalkPaths_nativeClose(JNIEnv*, jclass, jlong h) { delete reinterpret_cast<dm::WalkPaths*>(h); }

// [metres, seconds, short of the end, lat, lon, ...] and "at, turn, text" lines; null when there is no way.
JNIEXPORT jobjectArray JNICALL Java_com_drivemate_app_engine_WalkPaths_nativeRoute(JNIEnv* env, jclass, jlong h, jlong coreH, jlong waysH, jdouble fromLat,
                                                                                 jdouble fromLon, jdouble toLat, jdouble toLon) {
  dm::WalkRoute r;
  if (!reinterpret_cast<dm::WalkPaths*>(h)->route(*core(coreH), reinterpret_cast<dm::WayTagsFile*>(waysH), {fromLat, fromLon}, {toLat, toLon}, &r)) return nullptr;
  std::vector<double> v = {r.metres, r.seconds, r.endShortM};
  for (const dm::LatLon& p : r.points) v.insert(v.end(), {p.lat, p.lon});
  std::vector<std::string> lines;
  for (const auto& s : r.steps) lines.push_back(std::to_string(s.atM) + "\t" + std::to_string(s.turnDeg) + "\t" + s.text);
  jdoubleArray numbers = env->NewDoubleArray(static_cast<jsize>(v.size()));
  env->SetDoubleArrayRegion(numbers, 0, static_cast<jsize>(v.size()), v.data());
  jobjectArray out = env->NewObjectArray(2, env->FindClass("java/lang/Object"), nullptr);
  env->SetObjectArrayElement(out, 0, numbers);
  env->SetObjectArrayElement(out, 1, strings(env, lines));
  return out;
}

JNIEXPORT jlong JNICALL Java_com_drivemate_app_engine_Search_nativeOpen(JNIEnv* env, jclass, jstring path) {
  const char* c = env->GetStringUTFChars(path, nullptr);
  std::string err;
  jlong h = 0;
  try {
    h = reinterpret_cast<jlong>(dm::search::SearchIndex::open(c).release());
  } catch (const std::exception& e) {
    err = e.what();
  }
  env->ReleaseStringUTFChars(path, c);
  if (!err.empty()) throwIo(env, err.c_str());
  return h;
}

JNIEXPORT void JNICALL Java_com_drivemate_app_engine_Search_nativeClose(JNIEnv*, jclass, jlong h) {
  delete reinterpret_cast<dm::search::SearchIndex*>(h);
}

// Results as [kind, lat, lon, distance m] each, and their texts (name, area) as
// UTF-8 strings each ended by a zero byte, in `texts`.
JNIEXPORT jdoubleArray JNICALL Java_com_drivemate_app_engine_Search_nativeQuery(JNIEnv* env, jclass, jlongArray files,
                                                                              jbyteArray query, jdouble lat, jdouble lon,
                                                                              jboolean hasNear, jint limit,
                                                                              jobjectArray texts) {
  std::vector<const dm::search::SearchIndex*> ix;
  const jsize n = env->GetArrayLength(files);
  std::vector<jlong> hs(static_cast<size_t>(n));
  env->GetLongArrayRegion(files, 0, n, hs.data());
  for (jlong h : hs) ix.push_back(reinterpret_cast<const dm::search::SearchIndex*>(h));
  // The query as real UTF-8 bytes.
  std::string qs(static_cast<size_t>(env->GetArrayLength(query)), '\0');
  env->GetByteArrayRegion(query, 0, static_cast<jsize>(qs.size()), reinterpret_cast<jbyte*>(qs.data()));
  std::optional<dm::LatLon> near;
  if (hasNear) near = dm::LatLon{lat, lon};
  const auto r = dm::search::searchAll(ix, qs, near, static_cast<size_t>(limit));
  std::vector<double> v;
  std::string all;
  for (const auto& x : r) {
    v.insert(v.end(), {static_cast<double>(x.kind), x.pos.lat, x.pos.lon, x.distanceM});
    all += x.name;
    all.push_back('\0');
    all += x.context;
    all.push_back('\0');
  }
  jbyteArray b = env->NewByteArray(static_cast<jsize>(all.size()));
  env->SetByteArrayRegion(b, 0, static_cast<jsize>(all.size()), reinterpret_cast<const jbyte*>(all.data()));
  env->SetObjectArrayElement(texts, 0, b);
  env->DeleteLocalRef(b);
  jdoubleArray out = env->NewDoubleArray(static_cast<jsize>(v.size()));
  env->SetDoubleArrayRegion(out, 0, static_cast<jsize>(v.size()), v.data());
  return out;
}


// ---------------------------------------------------------------- traffic
namespace {
std::vector<dm::LatLon> latLons(JNIEnv* env, jdoubleArray a) {
  const jsize n = env->GetArrayLength(a);
  std::vector<double> v(static_cast<size_t>(n));
  env->GetDoubleArrayRegion(a, 0, n, v.data());
  std::vector<dm::LatLon> out;
  for (size_t i = 0; i + 1 < v.size(); i += 2) out.push_back({v[i], v[i + 1]});
  return out;
}
}  // namespace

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

namespace {
jdoubleArray doubles(JNIEnv* env, const std::vector<double>& v) {
  jdoubleArray r = env->NewDoubleArray(static_cast<jsize>(v.size()));
  env->SetDoubleArrayRegion(r, 0, static_cast<jsize>(v.size()), v.data());
  return r;
}
}  // namespace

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

// What nativeLayIncidents returned, for the current route.
JNIEXPORT void JNICALL Java_com_drivemate_app_engine_Navigation_nativeSetIncidents(JNIEnv* env, jobject, jlong h, jdoubleArray laid) {
  std::vector<double> v(static_cast<size_t>(env->GetArrayLength(laid)));
  env->GetDoubleArrayRegion(laid, 0, static_cast<jsize>(v.size()), v.data());
  std::vector<dm::RouteIncident> list;
  for (size_t i = 0; i + 4 < v.size(); i += 5)
    list.push_back({v[i], v[i + 1], static_cast<dm::IncidentKind>(static_cast<int>(v[i + 2])), v[i + 3] != 0, v[i + 4]});
  holder(h)->nav.setIncidents(std::move(list));
}

// Live delays from a provider on the current route: its points, its slow pieces with what each costs, and the
// whole delay from `along` metres on. A total below 0: not known (any more).
JNIEXPORT void JNICALL Java_com_drivemate_app_engine_Navigation_nativeSetDelays(JNIEnv* env, jobject, jlong h, jdoubleArray theirs,
                                                                                jintArray starts, jintArray ends, jdoubleArray delays,
                                                                                jdouble total, jdouble along) {
  if (total < 0) {
    holder(h)->nav.setDelays(std::nullopt);
    return;
  }
  const jsize n = env->GetArrayLength(starts);
  if (env->GetArrayLength(ends) != n || env->GetArrayLength(delays) != n) return;
  std::vector<jint> s(static_cast<size_t>(n)), e(static_cast<size_t>(n));
  std::vector<jdouble> d(static_cast<size_t>(n));
  env->GetIntArrayRegion(starts, 0, n, s.data());
  env->GetIntArrayRegion(ends, 0, n, e.data());
  env->GetDoubleArrayRegion(delays, 0, n, d.data());
  std::vector<dm::TrafficPiece> pieces;
  for (size_t i = 0; i < s.size(); ++i) pieces.push_back({s[i], e[i], 1, d[i]});
  holder(h)->nav.setDelays(dm::layDelays(holder(h)->nav.route().points, latLons(env, theirs), pieces, total, along));
}

// Places of these kinds (newline-separated UTF-8) near a point, as for nativeQuery.
// The town or village a point is in or near ("" if none), as UTF-8.
JNIEXPORT jbyteArray JNICALL Java_com_drivemate_app_engine_Search_nativeNearestPlace(JNIEnv* env, jclass, jlongArray files,
                                                                                   jdouble lat, jdouble lon) {
  const jsize n = env->GetArrayLength(files);
  std::vector<jlong> hs(static_cast<size_t>(n));
  env->GetLongArrayRegion(files, 0, n, hs.data());
  std::string name;
  for (jlong h : hs) {
    name = reinterpret_cast<const dm::search::SearchIndex*>(h)->nearestPlace({lat, lon});
    if (!name.empty()) break;
  }
  jbyteArray out = env->NewByteArray(static_cast<jsize>(name.size()));
  env->SetByteArrayRegion(out, 0, static_cast<jsize>(name.size()), reinterpret_cast<const jbyte*>(name.data()));
  return out;
}

JNIEXPORT jdoubleArray JNICALL Java_com_drivemate_app_engine_Search_nativeNearby(JNIEnv* env, jclass, jlongArray files,
                                                                               jbyteArray kinds, jdouble lat, jdouble lon,
                                                                               jdouble radius, jint limit,
                                                                               jobjectArray texts) {
  std::string k(static_cast<size_t>(env->GetArrayLength(kinds)), '\0');
  env->GetByteArrayRegion(kinds, 0, static_cast<jsize>(k.size()), reinterpret_cast<jbyte*>(k.data()));
  std::vector<std::string> list;
  size_t start = 0;
  for (size_t i = 0; i <= k.size(); ++i)
    if (i == k.size() || k[i] == '\n') {
      if (i > start) list.push_back(k.substr(start, i - start));
      start = i + 1;
    }
  const jsize n = env->GetArrayLength(files);
  std::vector<jlong> hs(static_cast<size_t>(n));
  env->GetLongArrayRegion(files, 0, n, hs.data());
  std::vector<dm::search::Result> all;
  for (jlong h : hs) {
    auto r = reinterpret_cast<const dm::search::SearchIndex*>(h)->nearby(list, {lat, lon}, radius, static_cast<size_t>(limit));
    all.insert(all.end(), r.begin(), r.end());
  }
  std::sort(all.begin(), all.end(), [](const auto& a, const auto& b) { return a.distanceM < b.distanceM; });
  if (all.size() > static_cast<size_t>(limit)) all.resize(static_cast<size_t>(limit));
  std::vector<double> v;
  std::string t;
  for (const auto& x : all) {
    v.insert(v.end(), {static_cast<double>(x.kind), x.pos.lat, x.pos.lon, x.distanceM});
    t += x.name;
    t.push_back('\0');
    t += x.context;
    t.push_back('\0');
  }
  jbyteArray b = env->NewByteArray(static_cast<jsize>(t.size()));
  env->SetByteArrayRegion(b, 0, static_cast<jsize>(t.size()), reinterpret_cast<const jbyte*>(t.data()));
  env->SetObjectArrayElement(texts, 0, b);
  env->DeleteLocalRef(b);
  jdoubleArray out = env->NewDoubleArray(static_cast<jsize>(v.size()));
  env->SetDoubleArrayRegion(out, 0, static_cast<jsize>(v.size()), v.data());
  return out;
}

}  // extern "C"
