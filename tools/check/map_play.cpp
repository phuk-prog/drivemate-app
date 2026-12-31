// Plays drives through the app's own map bridge (app/src/main/cpp/map_bridge.cpp) on a computer and writes down every picture:
// what the labels are, where they stand and what the pixels add up to. tools/check/same_map.sh builds it with the bridge of two
// versions and compares the two to the letter.
//
//   map_play CORE WAYS ROADSIDE MAPS HEIGHTS TERRAIN PARKS OUT.txt [PICTURES]
//     MAPS: pmtiles files, with commas between. PICTURES: a folder for some of the pictures (raw RGBA, 540 by 1080).
//
// The bridge is included as it is (BRIDGE); INSIDE is how to reach the renderer in it from the handle h. What it asks of Java, a small stand-in answers.
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <GLES3/gl3.h>

#include <cstdio>
#include <cstring>
#include <memory>

#include BRIDGE

#include "dm/guidance.hpp"
#include "dm/map/junctions.hpp"
#include "dm/map/lane_deck.hpp"
#include "dm/roadside.hpp"
#include "dm/routing_core.hpp"
#include "dm/way_tags.hpp"

namespace {

// ---- the stand-in for Java
struct Thing {
  std::vector<uint8_t> bytes;
  std::vector<Thing*> things;
  size_t each = 1;
};
std::vector<std::unique_ptr<Thing>> kept;
template <class T> Thing* arrayOf(const std::vector<T>& v) {
  auto t = std::make_unique<Thing>();
  t->each = sizeof(T);
  t->bytes.resize(v.size() * sizeof(T));
  if (!v.empty()) std::memcpy(t->bytes.data(), v.data(), t->bytes.size());
  kept.push_back(std::move(t));
  return kept.back().get();
}
Thing* thing(jobject o) { return reinterpret_cast<Thing*>(o); }
template <class A> A as(Thing* t) { return reinterpret_cast<A>(t); }
template <class A, class T> void JNICALL readFrom(JNIEnv*, A a, jsize from, jsize n, T* to) { std::memcpy(to, thing(a)->bytes.data() + static_cast<size_t>(from) * sizeof(T), static_cast<size_t>(n) * sizeof(T)); }
template <class A, class T> void JNICALL writeTo(JNIEnv*, A a, jsize from, jsize n, const T* v) { std::memcpy(thing(a)->bytes.data() + static_cast<size_t>(from) * sizeof(T), v, static_cast<size_t>(n) * sizeof(T)); }
template <class A, class T> A JNICALL makeNew(JNIEnv*, jsize n) { return as<A>(arrayOf(std::vector<T>(static_cast<size_t>(n)))); }

JNIEnv* java() {
  static JNINativeInterface_ f{};
  static JNIEnv env;
  f.GetArrayLength = [](JNIEnv*, jarray a) -> jsize { return static_cast<jsize>(thing(a)->things.empty() ? thing(a)->bytes.size() / thing(a)->each : thing(a)->things.size()); };
  f.GetDoubleArrayRegion = readFrom<jdoubleArray, jdouble>;
  f.GetFloatArrayRegion = readFrom<jfloatArray, jfloat>;
  f.GetIntArrayRegion = readFrom<jintArray, jint>;
  f.GetByteArrayRegion = readFrom<jbyteArray, jbyte>;
  f.SetDoubleArrayRegion = writeTo<jdoubleArray, jdouble>;
  f.SetFloatArrayRegion = writeTo<jfloatArray, jfloat>;
  f.SetIntArrayRegion = writeTo<jintArray, jint>;
  f.SetByteArrayRegion = writeTo<jbyteArray, jbyte>;
  f.NewDoubleArray = makeNew<jdoubleArray, jdouble>;
  f.NewFloatArray = makeNew<jfloatArray, jfloat>;
  f.NewIntArray = makeNew<jintArray, jint>;
  f.NewByteArray = makeNew<jbyteArray, jbyte>;
  f.GetStringUTFChars = [](JNIEnv*, jstring s, jboolean*) -> const char* { return reinterpret_cast<const char*>(thing(s)->bytes.data()); };
  f.ReleaseStringUTFChars = [](JNIEnv*, jstring, const char*) {};
  f.NewStringUTF = [](JNIEnv*, const char* s) -> jstring { return as<jstring>(arrayOf(std::vector<char>(s, s + std::strlen(s) + 1))); };
  f.GetObjectArrayElement = [](JNIEnv*, jobjectArray a, jsize i) -> jobject { return as<jobject>(thing(a)->things[static_cast<size_t>(i)]); };
  f.DeleteLocalRef = [](JNIEnv*, jobject) {};
  env.functions = &f;
  return &env;
}

jstring text(const std::string& s) { return java()->NewStringUTF(s.c_str()); }
jbyteArray bytes(const std::string& s) { return as<jbyteArray>(arrayOf(std::vector<char>(s.begin(), s.end()))); }
template <class T> jdoubleArray doubles(const std::vector<T>& v) { return as<jdoubleArray>(arrayOf(std::vector<double>(v.begin(), v.end()))); }
jintArray ints(const std::vector<jint>& v) { return as<jintArray>(arrayOf(v)); }
jdoubleArray points(const std::vector<dm::LatLon>& p) {
  std::vector<double> v;
  for (const dm::LatLon& x : p) v.insert(v.end(), {x.lat, x.lon});
  return doubles(v);
}

#define CALL(name) Java_com_drivemate_app_map_MapEngine_native##name

constexpr int kW = 540, kH = 1080;

void screen() {
  auto get = reinterpret_cast<PFNEGLGETPLATFORMDISPLAYEXTPROC>(eglGetProcAddress("eglGetPlatformDisplayEXT"));
  EGLDisplay d = get(EGL_PLATFORM_SURFACELESS_MESA, EGL_DEFAULT_DISPLAY, nullptr);
  eglInitialize(d, nullptr, nullptr);
  const EGLint want[] = {EGL_RENDERABLE_TYPE, EGL_OPENGL_ES3_BIT, EGL_SURFACE_TYPE, 0, EGL_NONE}, version[] = {EGL_CONTEXT_MAJOR_VERSION, 3, EGL_NONE};
  EGLConfig c;
  EGLint n = 0;
  eglChooseConfig(d, want, &c, 1, &n);
  eglBindAPI(EGL_OPENGL_ES_API);
  if (n < 1 || !eglMakeCurrent(d, EGL_NO_SURFACE, EGL_NO_SURFACE, eglCreateContext(d, c, EGL_NO_CONTEXT, version))) std::fprintf(stderr, "no GL\n"), std::exit(2);
  GLuint fbo, colour, depth;
  glGenFramebuffers(1, &fbo);
  glGenRenderbuffers(1, &colour);
  glGenRenderbuffers(1, &depth);
  glBindRenderbuffer(GL_RENDERBUFFER, colour);
  glRenderbufferStorage(GL_RENDERBUFFER, GL_RGBA8, kW, kH);
  glBindRenderbuffer(GL_RENDERBUFFER, depth);
  glRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH24_STENCIL8, kW, kH);
  glBindFramebuffer(GL_FRAMEBUFFER, fbo);
  glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, colour);
  glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_STENCIL_ATTACHMENT, GL_RENDERBUFFER, depth);
}

// ---- one drive
struct Scene {
  const char* name;
  dm::LatLon from, to;
  double startM, mph;
  int theme;       // Day, Night, Black, Sun: in the order of MapEngine.Look
  bool immersive;
};

std::vector<std::string> split(const std::string& s) {
  std::vector<std::string> out;
  for (size_t a = 0; a <= s.size();) {
    const size_t b = std::min(s.find(',', a), s.size());
    if (b > a) out.push_back(s.substr(a, b - a));
    a = b + 1;
  }
  return out;
}

}  // namespace

int main(int argc, char** argv) {
  if (argc < 9) return std::fprintf(stderr, "usage: map_play CORE WAYS ROADSIDE MAPS HEIGHTS TERRAIN PARKS OUT [PICTURES]\n"), 2;
  screen();
  JNIEnv* env = java();
  const auto core = dm::RoutingCore::open(argv[1]);
  const auto ways = dm::WayTagsFile::open(argv[2]);
  const dm::Roadside side = dm::Roadside::read(argv[3]);
  std::FILE* out = std::fopen(argv[8], "w");
  const std::string pictures = argc > 9 ? argv[9] : "";
  const jfloatArray cards = as<jfloatArray>(arrayOf(std::vector<float>{10, 30, 530, 220, 10, 960, 530, 1070}));
  const Scene scenes[] = {
      {"town, night", {53.4083, -2.1494}, {53.4350, -2.1650}, 0, 25, 1, false},
      {"town, close view, day", {53.4083, -2.1494}, {53.4350, -2.1650}, 0, 25, 0, true},
      {"motorway, day", {53.4040, -2.2300}, {53.4500, -2.3400}, 1500, 62, 0, false},
      {"motorway, close view, night", {53.4040, -2.2300}, {53.4500, -2.3400}, 1500, 62, 1, true},
      {"London, day", {51.5080, -0.1281}, {51.5154, -0.1755}, 0, 20, 0, true},
      {"Manchester, black", {53.4790, -2.2450}, {53.4640, -2.2900}, 0, 25, 2, false},
      {"country, bright", {53.2600, -2.1250}, {53.3000, -1.9800}, 1200, 45, 3, true},
      {"where there is only the overview", {52.4796, -1.9026}, {52.5200, -1.9500}, 0, 30, 1, true},
  };
  int all = 0;
  for (const Scene& scene : scenes) {
    const jlong h = CALL(Create)(env, nullptr);
    auto wait = [&] { INSIDE.waitIdle(); };
    CALL(SetTheme)(env, nullptr, h, scene.theme);
    for (const std::string& m : split(argv[4])) CALL(AddFile)(env, nullptr, h, text(m));
    CALL(SetHeights)(env, nullptr, h, text(argv[5]));
    CALL(SetTerrain)(env, nullptr, h, text(argv[6]));
    CALL(SetCarParks)(env, nullptr, h, text(argv[7]));
    CALL(SetBuildings)(env, nullptr, h, JNI_TRUE);
    CALL(SetImmersive)(env, nullptr, h, scene.immersive, scene.immersive, JNI_FALSE);
    std::fprintf(out, "== %s\n", scene.name);

    double t = 100;
    int shot = 0;
    const auto draw = [&](const char* what) {
      // At the same moment again until every tile is there. The clock stands still, so nothing else moves.
      bool there = false;
      for (int k = 0; k < 4; ++k) there = CALL(Render)(env, nullptr, h, t, kW, kH, 1.31f, 0.7f, cards, 0.5f) == JNI_TRUE, wait();
      std::vector<uint8_t> px(static_cast<size_t>(kW) * kH * 4);
      glReadPixels(0, 0, kW, kH, GL_RGBA, GL_UNSIGNED_BYTE, px.data());
      uint64_t sum = 1469598103934665603ULL;
      for (const uint8_t b : px) sum = (sum ^ b) * 1099511628211ULL;
      std::vector<float> l(4000);
      const jfloatArray into = as<jfloatArray>(arrayOf(l));
      const int n = CALL(Labels)(env, nullptr, h, into);
      std::fprintf(out, "%3d %-22s car %d mode %d labels %d pixels %016llx\n", shot, what, there, CALL(Mode)(env, nullptr, h), n, static_cast<unsigned long long>(sum));
      env->GetFloatArrayRegion(into, 0, static_cast<jsize>(l.size()), l.data());
      const size_t stride = static_cast<size_t>(dm::map::LabelFrame::kStride);
      for (size_t k = 0; k < static_cast<size_t>(n) && (k + 1) * stride <= l.size(); ++k) {
        std::fprintf(out, "     ");
        for (size_t j = 0; j < stride; ++j) std::fprintf(out, " %.3f", static_cast<double>(l[k * stride + j]));
        std::fprintf(out, "\n");
      }
      if (!pictures.empty() && shot % 12 == 5)
        if (std::FILE* f = std::fopen((pictures + "/" + std::to_string(all) + "-" + std::to_string(shot) + ".rgba").c_str(), "wb")) std::fwrite(px.data(), 1, px.size(), f), std::fclose(f);
      ++shot;
      kept.resize(1 + static_cast<size_t>(std::find_if(kept.begin(), kept.end(), [&](const auto& k) { return k.get() == thing(cards); }) - kept.begin()));
    };

    draw("no place yet");
    // Looking around at home, with places to go near by.
    CALL(SetBrowse)(env, nullptr, h, JNI_TRUE, 15.8);
    CALL(SetPlaces)(env, nullptr, h, ints({20, 22, 21}), points({dm::destination(scene.from, 40, 200), dm::destination(scene.from, 160, 300), dm::destination(scene.from, 270, 250)}), bytes("134.9\n\n\n"));
    CALL(UpdateCar)(env, nullptr, h, t, scene.from.lat, scene.from.lon, 0, 30, JNI_FALSE, 0, -1, -1, JNI_FALSE, 0, -1);
    draw("at home");
    CALL(Gesture)(env, nullptr, h, 270, 540, 60, -90, 1.4f);
    draw("moved by hand");
    const jdoubleArray where = CALL(PointAt)(env, nullptr, h, 200, 600);
    if (where) std::fprintf(out, "    finger at %.7f %.7f\n", reinterpret_cast<double*>(thing(where)->bytes.data())[0], reinterpret_cast<double*>(thing(where)->bytes.data())[1]);
    CALL(Recentre)(env, nullptr, h);

    // The route, with everything that the app gives with it.
    const auto routes = core->routes(scene.from, scene.to, dm::RouteOptions{});
    const dm::Route& r = routes.front();
    const dm::Guidance g = dm::buildGuidance(r, *ways, scene.to, nullptr, &side);
    CALL(SetRoute)(env, nullptr, h, points(r.points));
    CALL(SetLanes)(env, nullptr, h, bytes(dm::map::writeDecks(g.decks) + dm::map::writeRoads(g.runs, g.gapsAtM)));
    std::vector<jint> kinds;
    std::vector<double> along;
    const auto add = [&](double kind, double at) { kinds.push_back(static_cast<jint>(kind)), along.push_back(at); };
    for (double at : g.camerasAtM) add(10, at);
    for (double at : g.signalsAtM) add(11, at);
    for (double at : g.humpsAtM) add(12, at);
    for (const dm::RoadProp& p : g.props) add(1000.0 * (1 + p.kind) + (p.oneWay ? 500 : 0) + std::round(p.halfM * 10), p.atM);
    for (const dm::Step& s : g.steps)
      if (s.type != dm::Maneuver::Depart) add(5500.0 + 120, s.atM);  // a building at each turn
    for (size_t i = 1; i < g.pieces.size(); ++i)
      if (g.pieces[i].speedLimitMph > 0 && g.pieces[i].speedLimitMph != g.pieces[i - 1].speedLimitMph) add(4000 + g.pieces[i].speedLimitMph, g.pointAtM[i]);
    add(13, g.pointAtM.back());
    CALL(SetMarkers)(env, nullptr, h, ints(kinds), doubles(along));
    const dm::LatLon door = dm::destination(scene.to, 20, 60);
    CALL(SetEnds)(env, nullptr, h, points({dm::destination(scene.to, 100, 40)}), points({scene.to, dm::destination(scene.to, 20, 30), door}), door.lat, door.lon);
    const double end = g.pointAtM.back();
    CALL(SetTraffic)(env, nullptr, h, doubles(std::vector<double>{scene.startM + 300, scene.startM + 700}), doubles(std::vector<double>{scene.startM + 500, scene.startM + 760}), ints({1, 2}));
    std::vector<double> slow{1, 0, 3};
    for (const double b : {10.0, 15.0, 20.0}) {
      const dm::LatLon p = dm::destination(scene.from, b, 30 * b);
      slow.insert(slow.end(), {p.lat, p.lon});
    }
    CALL(SetRoadTraffic)(env, nullptr, h, doubles(slow));
    CALL(SetAlternatives)(env, nullptr, h, nullptr);
    double south = 90, north = -90, west = 180, east = -180;
    for (const dm::LatLon& p : r.points) south = std::min(south, p.lat), north = std::max(north, p.lat), west = std::min(west, p.lon), east = std::max(east, p.lon);
    CALL(ShowBox)(env, nullptr, h, south, west, north, east, 0.2f, 0.4f, 0);
    draw("the whole route");
    CALL(Follow)(env, nullptr, h);
    CALL(SetBrowse)(env, nullptr, h, JNI_FALSE, 0);

    // The drive: a place each second, a picture each half.
    const double mps = scene.mph * 0.44704;
    size_t step = 1;
    for (int half = 0; half < 100; ++half) {
      const double at = std::min(end, scene.startM + half * 0.5 * mps * 1.6);
      t += 0.5;
      if (half % 2 == 0) {
        size_t i = 0;
        while (i + 2 < g.pointAtM.size() && g.pointAtM[i + 1] < at) ++i;
        const double way = dm::bearingDeg(r.points[i], r.points[i + 1]);
        while (step + 1 < g.steps.size() && std::max(g.steps[step].atM, g.steps[step].leaveAtM) + 5 < at) ++step;
        const dm::Step& s = g.steps[step];
        const bool turn = s.type != dm::Maneuver::Arrive, slip = s.type == dm::Maneuver::ExitLeft || s.type == dm::Maneuver::ExitRight;
        const dm::LatLon pos = dm::destination(r.points[i], way, at - g.pointAtM[i]);
        CALL(SetNextRoad)(env, nullptr, h, bytes(turn ? s.road : ""));
        CALL(UpdateCar)(env, nullptr, h, t, pos.lat, pos.lon, mps, way, JNI_TRUE, at, turn ? s.atM : -1, turn && !slip && s.leaveAtM > s.atM ? s.leaveAtM : -1, slip, g.pieces[std::min(i, g.pieces.size() - 1)].speedLimitMph, end);
      }
      if (half == 30) CALL(Gesture)(env, nullptr, h, 270, 540, -50, 80, 0.8f);
      if (half == 34) CALL(Recentre)(env, nullptr, h);
      if (half == 40) CALL(SetZoom)(env, nullptr, h, 16.5);
      if (half == 44) CALL(SetZoom)(env, nullptr, h, std::nan(""));
      if (half == 50) CALL(SetImmersive)(env, nullptr, h, scene.immersive, JNI_FALSE, JNI_TRUE);  // the phone is warm
      if (half == 60) CALL(SetImmersive)(env, nullptr, h, !scene.immersive, !scene.immersive, JNI_FALSE);
      if (half == 70) CALL(SetTheme)(env, nullptr, h, (scene.theme + 1) % 4);
      if (half == 76) CALL(SetStreetNames)(env, nullptr, h, JNI_FALSE);
      if (half == 80) CALL(SetBuildings)(env, nullptr, h, JNI_FALSE);
      if (half == 84) CALL(SetView)(env, nullptr, h, 1), CALL(SetCarIcon)(env, nullptr, h, 1), CALL(SetCalm)(env, nullptr, h, JNI_TRUE);
      if (half == 92) CALL(SetRoute)(env, nullptr, h, nullptr);
      draw("driving");
      // What fades in or out does so within half a second: that is looked at more closely, at six places on the way.
      if (scene.immersive && half < 50 && half % 6 == 4 && half != 34 && half != 40)
        for (const jboolean on : {JNI_FALSE, JNI_TRUE}) {
          CALL(SetImmersive)(env, nullptr, h, JNI_TRUE, on, JNI_FALSE);
          for (int k = 0; k < 5; ++k) t += 0.1, draw("fading");
        }
      if (half % 10 == 0) {
        const jfloatArray s = CALL(ScreenAt)(env, nullptr, h, points({scene.to, scene.from}));
        if (s) std::fprintf(out, "    on the screen %.2f %.2f %.2f %.2f\n", reinterpret_cast<float*>(thing(s)->bytes.data())[0], reinterpret_cast<float*>(thing(s)->bytes.data())[1], reinterpret_cast<float*>(thing(s)->bytes.data())[2], reinterpret_cast<float*>(thing(s)->bytes.data())[3]);
      }
    }
    CALL(Destroy)(env, nullptr, h);
    ++all;
  }
  std::fclose(out);
  std::printf("%d drives\n", all);
  return 0;
}
