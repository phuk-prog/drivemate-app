// A drive: the navigator, and driving with no destination.
#include "jni_common.hpp"

namespace {

// Two fields: the arrows ("left|through;right"), and for each lane how far it is to be used (0 not, 1 will do, 2 best)
// with the arrow to follow ("0|2through").
std::string laneFields(const dm::LaneHint& l) {
  std::string arrows, use = l.usual ? "u" : "";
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

struct FreeHolder {
  dm::FreeDrive drive;
  dm::FreeDriveState last;
  FreeHolder(const dm::RoutingCore& c, const dm::TagSource& t) : drive(c, t, roadside()) { drive.setVehicle(vehicle()); }
};
FreeHolder* freeHolder(jlong h) { return reinterpret_cast<FreeHolder*>(h); }

}  // namespace

extern "C" {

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

// The camera file's text (assets/roadside). Returns how many cameras it holds.
JNIEXPORT jint JNICALL Java_com_drivemate_app_engine_Navigation_nativeSetRoadside(JNIEnv* env, jclass, jbyteArray text) {
  std::string s(static_cast<size_t>(env->GetArrayLength(text)), '\0');
  env->GetByteArrayRegion(text, 0, static_cast<jsize>(s.size()), reinterpret_cast<jbyte*>(s.data()));
  auto r = std::make_shared<const dm::Roadside>(dm::Roadside::parse(s));
  std::lock_guard<std::mutex> l(roadsideMutex);
  roadsideNow = r;
  return static_cast<jint>(r->cameraCount());
}

// The same with what to look out for in a file by itself (dm::Roadside::useSpots), as it is quicker. -1: there is no such file made from
// what `stamp` stands for, and nothing was changed. `make`: `text` has it all, and the file is made from it.
JNIEXPORT jint JNICALL Java_com_drivemate_app_engine_Navigation_nativeSetRoadsideKept(JNIEnv* env, jclass, jbyteArray text, jstring path, jlong stamp, jboolean make) {
  auto r = std::make_shared<dm::Roadside>(dm::Roadside::parse(bytesOf(env, text)));
  const char* p = env->GetStringUTFChars(path, nullptr);
  const std::string file = p;
  env->ReleaseStringUTFChars(path, p);
  if (make) r->writeSpots(file, static_cast<uint64_t>(stamp));
  // The file in place of what was read, also when it was made just now: that memory is then free again.
  if (!r->useSpots(file, static_cast<uint64_t>(stamp)) && !make) return -1;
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
                         s.sectionLeftM, double(s.sectionLimitMph), s.sectionWhole ? 1.0 : 0.0, s.sectionWaiting ? 1.0 : 0.0, s.wrongWay ? 1.0 : 0.0,
                         double(s.roadsBefore), s.roadsBeforeSure ? 1.0 : 0.0, s.quietS, static_cast<double>(s.turnMade), s.speedLimitMph > 0 || s.road.speedLimitMph == 0 ? double(s.road.advisedMph) : 0.0, s.forkDoubt ? 1.0 : 0.0};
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
  // The buildings that turns are told by ("after the church"): 5500 and how many decimetres to the right of the route they are.
  for (const dm::Step& s : g.steps)
    if (!s.landmark.empty() && !std::isnan(s.landmarkOffM)) v.insert(v.end(), {5500.0 + std::round(std::clamp(s.landmarkOffM, -49.0, 49.0) * 10), s.landmarkAtM});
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
                std::to_string(st.leaveAtM) + "\t" + branches + "\t" + stageFields(st.stages) + "\t" +
                (st.ring.known ? std::to_string(st.ring.inLane) + "," + std::to_string(st.ring.outLane) + "," + std::to_string(st.lanes.use.size()) + "," + std::to_string(st.ring.most) : ""));
  }
  return strings(env, v);
}

JNIEXPORT jobjectArray JNICALL Java_com_drivemate_app_engine_Navigation_nativeRules(JNIEnv* env, jobject, jlong h, jint minute, jint day) {
  return strings(env, ruleLines(holder(h)->nav.route(), minute, day));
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

JNIEXPORT void JNICALL Java_com_drivemate_app_engine_Navigation_nativeSetSpeech(JNIEnv*, jobject, jlong navH, jdouble leadS, jboolean sayBends, jboolean cameras, jboolean brief, jdouble soundS, jdouble more) {
  holder(navH)->nav.setMore(more);
  holder(navH)->nav.setTurnSound(soundS);
  holder(navH)->nav.setBrief(brief == JNI_TRUE);
  holder(navH)->nav.setSpeech(leadS, sayBends);
  holder(navH)->nav.setCameraWarnings(cameras);
}

JNIEXPORT void JNICALL Java_com_drivemate_app_engine_Navigation_nativeSetAutoReroute(JNIEnv*, jobject, jlong navH, jboolean on) {
  holder(navH)->nav.setAutoReroute(on == JNI_TRUE);
}

// What each line to say from the last update is about: route, step (-1 none) and how far along the route it holds, which warning, and whether it is the last call for a turn: five numbers each.
JNIEXPORT jdoubleArray JNICALL Java_com_drivemate_app_engine_Navigation_nativeCues(JNIEnv* env, jobject, jlong h) {
  std::vector<double> v;
  for (const std::string& line : holder(h)->last.say) {
    const dm::Navigator::Cue c = holder(h)->nav.cueOf(line);
    v.insert(v.end(), {static_cast<double>(c.route), static_cast<double>(c.step), c.untilM, static_cast<double>(static_cast<int>(c.kind)), c.last ? 1.0 : 0.0});
  }
  jdoubleArray out = env->NewDoubleArray(static_cast<jsize>(v.size()));
  env->SetDoubleArrayRegion(out, 0, static_cast<jsize>(v.size()), v.data());
  return out;
}

// Turns the driver knows (dm::Navigator::turnKey, as doubles).
JNIEXPORT void JNICALL Java_com_drivemate_app_engine_Navigation_nativeSetKnownTurns(JNIEnv* env, jobject, jlong navH, jdoubleArray keys) {
  std::vector<double> v(static_cast<size_t>(env->GetArrayLength(keys)));
  env->GetDoubleArrayRegion(keys, 0, static_cast<jsize>(v.size()), v.data());
  std::unordered_set<int64_t> all;
  for (const double k : v) all.insert(static_cast<int64_t>(k));
  holder(navH)->nav.setKnownTurns(std::move(all));
}

// What it takes to work out the cost of missing a step's turn; 0 where that is no question. To be given to nativeMissCost, once.
JNIEXPORT jlong JNICALL Java_com_drivemate_app_engine_Navigation_nativeMissAsk(JNIEnv*, jobject, jlong navH, jint step) {
  const auto a = holder(navH)->nav.missAsk(step);
  return a ? reinterpret_cast<jlong>(new dm::MissAsk(*a)) : 0;
}

// Seconds, or -1 when it cannot be told. Uses the roads only, not the drive: on any thread.
JNIEXPORT jdouble JNICALL Java_com_drivemate_app_engine_Navigation_nativeMissCost(JNIEnv*, jclass, jlong core, jlong ask) {
  const std::unique_ptr<dm::MissAsk> a(reinterpret_cast<dm::MissAsk*>(ask));
  try {
    return dm::missCostS(*reinterpret_cast<dm::RoutingCore*>(core), *a).value_or(-1.0);
  } catch (const std::exception&) {
    return -1.0;
  }
}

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
  const jdouble v[] = {s.sure ? 1.0 : 0.0, double(refStyle(s.refStyle)), double(s.limitMph), s.place.lat, s.place.lon, s.nextCameraM, s.averageCameras ? 1.0 : 0.0, s.wrongWay ? 1.0 : 0.0};
  return withSpots(env, v, s.spots);
}

// [road name, road number, then what to say].
JNIEXPORT jobjectArray JNICALL Java_com_drivemate_app_engine_FreeDrive_nativeTexts(JNIEnv* env, jobject, jlong h) {
  const dm::FreeDriveState& s = freeHolder(h)->last;
  std::vector<std::string> v = {s.name, s.ref};
  v.insert(v.end(), s.say.begin(), s.say.end());
  return strings(env, v);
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

}  // extern "C"
