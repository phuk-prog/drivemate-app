// Before a drive: planning, charging, doors, road rules, walking and search.
#include "jni_common.hpp"

extern "C" {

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

JNIEXPORT jboolean JNICALL Java_com_drivemate_app_engine_CarParks_nativeOpen(JNIEnv* env, jclass, jstring path) {
  const char* c = env->GetStringUTFChars(path, nullptr);
  const auto p = dm::CarParks::open(c);
  env->ReleaseStringUTFChars(path, c);
  std::lock_guard<std::mutex> l(liveMutex);
  if (p) carParks = p;
  return p != nullptr;
}

// For each car park: its own, for customers, fee, how far off, how many ways in; then for each of those lat, lon, lat and lon within, sure. And
// the names, as UTF-8.
JNIEXPORT jobjectArray JNICALL Java_com_drivemate_app_engine_CarParks_nativeFor(JNIEnv* env, jclass, jlong coreH, jdouble lat, jdouble lon, jdouble fromLat, jdouble fromLon) {
  const auto p = kept(carParks);
  if (!p) return nullptr;
  std::vector<double> v;
  const auto all = p->forPlace(*core(coreH), {lat, lon}, {fromLat, fromLon});
  jobjectArray names = env->NewObjectArray(static_cast<jsize>(all.size()), env->FindClass("java/lang/Object"), nullptr);
  for (size_t i = 0; i < all.size(); ++i) {
    const auto& c = all[i];
    v.insert(v.end(), {c.own ? 1.0 : 0.0, c.park.who == dm::CarPark::Customers ? 1.0 : 0.0, static_cast<double>(c.park.fee), c.offM, static_cast<double>(c.ways.size())});
    for (const dm::ParkGate& g : c.ways) v.insert(v.end(), {g.at.lat, g.at.lon, g.within.lat, g.within.lon, g.sure ? 1.0 : 0.0});
    jbyteArray name = env->NewByteArray(static_cast<jsize>(c.park.name.size()));
    env->SetByteArrayRegion(name, 0, static_cast<jsize>(c.park.name.size()), reinterpret_cast<const jbyte*>(c.park.name.data()));
    env->SetObjectArrayElement(names, static_cast<jsize>(i), name);
    env->DeleteLocalRef(name);
  }
  jdoubleArray numbers = env->NewDoubleArray(static_cast<jsize>(v.size()));
  env->SetDoubleArrayRegion(numbers, 0, static_cast<jsize>(v.size()), v.data());
  jobjectArray out = env->NewObjectArray(2, env->FindClass("java/lang/Object"), nullptr);
  env->SetObjectArrayElement(out, 0, numbers);
  env->SetObjectArrayElement(out, 1, names);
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

JNIEXPORT jobjectArray JNICALL Java_com_drivemate_app_engine_Planner_nativeRules(JNIEnv* env, jclass, jlong h, jint i, jint minute, jint day) {
  return strings(env, ruleLines(plan(h)->routes.at(static_cast<size_t>(i)), minute, day));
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
