#pragma once
// What the parts of the JNI bridge (jni_*.cpp) have in common: turning things into Java and back, and what is loaded once for the whole app.
// Keep the bridge thin: convert types and call the engine, no logic here.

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
#include "dm/car_parks.hpp"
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

namespace bridge {

// Real UTF-8 to a Java string. (NewStringUTF wants "modified UTF-8" and aborts
// on characters outside the basic plane, which map names can contain.)
inline jstring toJava(JNIEnv* env, const std::string& s) {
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

// The numbers of [v], then five for each spot: kind, metres ahead, value, latitude, longitude (com.drivemate.app.data.RoadSpot).
template <size_t N>
inline jdoubleArray withSpots(JNIEnv* env, const jdouble (&v)[N], const std::vector<dm::Roadside::Passed>& spots) {
  std::vector<jdouble> all(v, v + N);
  for (const auto& p : spots) all.insert(all.end(), {static_cast<double>(p.kind), p.atM, p.value, p.place.lat, p.place.lon});
  jdoubleArray out = env->NewDoubleArray(static_cast<jsize>(all.size()));
  env->SetDoubleArrayRegion(out, 0, static_cast<jsize>(all.size()), all.data());
  return out;
}

inline jdoubleArray toJava(JNIEnv* env, const dm::GpsEstimate& e) {
  const jdouble v[13] = {e.pos.lat, e.pos.lon, e.speedMps, e.headingDeg, e.accuracyM, e.coasting ? 1.0 : 0.0, e.t, e.courseDeg, e.sensedMps, e.sensedSigma,
                         static_cast<double>(e.track), e.receivedAgeS, e.acceptedAgeS};
  jdoubleArray out = env->NewDoubleArray(13);
  env->SetDoubleArrayRegion(out, 0, 13, v);
  return out;
}
inline dm::GpsFilter* filter(jlong h) { return reinterpret_cast<dm::GpsFilter*>(h); }

inline dm::RoutingCore* core(jlong h) { return reinterpret_cast<dm::RoutingCore*>(h); }
inline void throwIo(JNIEnv* env, const char* message) {
  env->ThrowNew(env->FindClass("java/io/IOException"), message);
}

// Motorway junction numbers from the installed map packs, for every navigator.
inline dm::map::TileJunctions& junctions() {
  static dm::map::TileJunctions j;
  return j;
}

// The UK's speed cameras and average-speed zones, for every navigator. Each
// keeps the one it started with, so replacing it never pulls it from under a drive.
inline std::mutex roadsideMutex;
inline std::shared_ptr<const dm::Roadside> roadsideNow;
inline std::shared_ptr<const dm::Roadside> roadside() {
  std::lock_guard<std::mutex> l(roadsideMutex);
  return roadsideNow;
}

// What the driver has said about roads, for drives started after it.
inline std::mutex answersMutex;
inline std::vector<dm::Answer> answersNow;

inline std::vector<std::string> split(const std::string& s, char by) {
  std::vector<std::string> v;
  for (size_t at = 0;;) {
    const size_t end = s.find(by, at);
    v.push_back(s.substr(at, end == std::string::npos ? end : end - at));
    if (end == std::string::npos) return v;
    at = end + 1;
  }
}
inline std::vector<std::string> fromJava(JNIEnv* env, jobjectArray a) {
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
inline std::mutex liveMutex;
inline std::shared_ptr<const dm::LiveRoads> liveNow;
// What is driven, and the roads its rules keep it off; live trouble and rules together, worked out when either changes.
inline std::shared_ptr<dm::RoadRules> rules;
inline std::shared_ptr<const dm::LiveRoads> rulesNow, bothNow;
inline dm::Vehicle vehicleNow;
inline std::shared_ptr<const dm::LiveRoads> live() {
  std::lock_guard<std::mutex> l(liveMutex);
  return bothNow;
}
inline dm::Vehicle vehicle() {
  std::lock_guard<std::mutex> l(liveMutex);
  return vehicleNow;
}
inline std::shared_ptr<dm::RoadRules> roadRules() {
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
inline NavHolder* holder(jlong h) { return reinterpret_cast<NavHolder*>(h); }

inline jobjectArray strings(JNIEnv* env, const std::vector<std::string>& v) {
  jobjectArray out = env->NewObjectArray(static_cast<jsize>(v.size()), env->FindClass("java/lang/String"), nullptr);
  for (size_t i = 0; i < v.size(); ++i) {
    jstring s = toJava(env, v[i]);
    env->SetObjectArrayElement(out, static_cast<jsize>(i), s);
    env->DeleteLocalRef(s);
  }
  return out;
}

inline int refStyle(dm::RefStyle r) {
  switch (r) {
    case dm::RefStyle::Motorway: return 1;
    case dm::RefStyle::Primary: return 2;
    case dm::RefStyle::Other: return 3;
    default: return 0;
  }
}

// Where our map said something else on the roads driven, each as: limit or lanes (0/1), rank, road, OpenStreetMap way,
// one way (0/1), heading, our mph, our lanes, "lat,lon;...", the provider's mph and lanes - tab separated.
inline std::string lineOf(const dm::Difference& d) {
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

inline std::vector<dm::LatLon> pointsOf(JNIEnv* env, jdoubleArray latLon) {
  std::vector<double> v(static_cast<size_t>(env->GetArrayLength(latLon)));
  env->GetDoubleArrayRegion(latLon, 0, static_cast<jsize>(v.size()), v.data());
  std::vector<dm::LatLon> out;
  for (size_t i = 0; i + 1 < v.size(); i += 2) out.push_back({v[i], v[i + 1]});
  return out;
}

struct PlanHolder {
  std::vector<dm::Route> routes;
  std::vector<dm::RouteSummary> summaries;
  dm::LatLon to;
};
inline PlanHolder* plan(jlong h) { return reinterpret_cast<PlanHolder*>(h); }

inline std::shared_ptr<const dm::Terrain> ground;  // under liveMutex
inline std::shared_ptr<const std::vector<dm::Charger>> chargers;
inline std::shared_ptr<const dm::Doors> doors;
inline std::shared_ptr<const dm::CarParks> carParks;

constexpr auto kept = [](const auto& what) {
  std::lock_guard<std::mutex> l(liveMutex);
  return what;
};

inline std::string bytesOf(JNIEnv* env, jbyteArray text) {
  std::string s(static_cast<size_t>(env->GetArrayLength(text)), '\0');
  env->GetByteArrayRegion(text, 0, static_cast<jsize>(s.size()), reinterpret_cast<jbyte*>(s.data()));
  return s;
}

// 1 motorways, 2 tolls, 4 ferries, 8 unpaved; 16 the shortest, 32 the least fuel, 64 it is electric; 128 the easier junctions (nativePlan only); 256 the most scenic.
inline dm::RouteOptions avoidOptions(int avoid) {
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

// "C name low high banned note atM" and "L kind value endsThere atM", tab separated.
inline std::vector<std::string> ruleLines(const dm::Route& r, int minute, int day) {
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

inline std::vector<dm::LatLon> latLons(JNIEnv* env, jdoubleArray a) {
  const jsize n = env->GetArrayLength(a);
  std::vector<double> v(static_cast<size_t>(n));
  env->GetDoubleArrayRegion(a, 0, n, v.data());
  std::vector<dm::LatLon> out;
  for (size_t i = 0; i + 1 < v.size(); i += 2) out.push_back({v[i], v[i + 1]});
  return out;
}

inline jdoubleArray doubles(JNIEnv* env, const std::vector<double>& v) {
  jdoubleArray r = env->NewDoubleArray(static_cast<jsize>(v.size()));
  env->SetDoubleArrayRegion(r, 0, static_cast<jsize>(v.size()), v.data());
  return r;
}

}  // namespace bridge

using namespace bridge;
