// Draws the map without a screen (EGL, no window) and saves a PNG, plus the
// labels the app would draw as JSON. Used to check the renderer by eye and in
// CI.
//
//   dm_map_snapshot --map uk-base.pmtiles --map london.pmtiles \
//     --at 51.5080,-0.1281 --zoom 16 --bearing 30 --pitch 55 --theme night \
//     [--core uk.dmcore --to 51.5154,-0.1755 [--drive 600]] --out out.png
//
// With --core and --to, a route is planned from --at; the car is placed
// --drive metres along it, heading its way, and the camera follows it.
//
// --heights uk-heights.dmhigh stands buildings up where their height is known, as on a plain stretch of road (--raise 0.5: half
// faded); the time of a frame is then given with and without them.
//
// --immersive draws lights, crossings and bridges on the route (with --ways), and gives every building a height.
//
// --slow lat,lon,lat,lon colours the roads between two places as live traffic
// (amber; --stopped red; with --one-side only that direction). May be repeated.
//
// With --ways uk.dmcore.ways as well, the picture is the driver's view: the
// app's own camera at --mph, the next turn's arrow, and cameras, lights and
// bumps on the road. The steps are printed.
//
// --frames N then drives on, N frames at 30 a second and --mph, and prints what
// drawing one costs: how often memory is asked for, and the time.
// With --most-asked X it fails when that is more than X times a frame.

#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <GLES3/gl3.h>
#include <zlib.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iterator>
#include <new>
#include <stdexcept>
#include <string>
#include <vector>

#include "dm/guidance.hpp"
#include "dm/map/follow.hpp"
#include "dm/map/label_frame.hpp"
#include "dm/map/map_view.hpp"
#include "dm/map/road_view.hpp"
#include "dm/map/route_markers.hpp"
#include "dm/roadside.hpp"
#include "dm/routing_core.hpp"
#include "dm/way_tags.hpp"

// Counts how often this thread asks for memory, while asked to (--frames).
static thread_local bool gCounting = false;
static thread_local long gAsked = 0;
static thread_local long gBytes = 0;
static void* take(std::size_t n) {
  if (gCounting) ++gAsked, gBytes += static_cast<long>(n);
  if (void* p = std::malloc(n ? n : 1)) return p;
  throw std::bad_alloc();
}
void* operator new(std::size_t n) { return take(n); }
void* operator new[](std::size_t n) { return take(n); }
void operator delete(void* p) noexcept { std::free(p); }
void operator delete[](void* p) noexcept { std::free(p); }
void operator delete(void* p, std::size_t) noexcept { std::free(p); }
void operator delete[](void* p, std::size_t) noexcept { std::free(p); }

namespace {

void fail(const std::string& m) { throw std::runtime_error(m); }

void writePng(const std::string& path, int w, int h, const std::vector<uint8_t>& rgba) {
  auto crc = [](const std::string& type, const std::string& data) {
    uLong c = crc32(0, reinterpret_cast<const Bytef*>(type.data()), static_cast<uInt>(type.size()));
    return crc32(c, reinterpret_cast<const Bytef*>(data.data()), static_cast<uInt>(data.size()));
  };
  auto be32 = [](uint32_t v) {
    std::string s(4, '\0');
    s[0] = static_cast<char>(v >> 24);
    s[1] = static_cast<char>(v >> 16);
    s[2] = static_cast<char>(v >> 8);
    s[3] = static_cast<char>(v);
    return s;
  };
  std::string raw;
  raw.reserve(static_cast<size_t>(h) * (w * 4 + 1));
  for (int y = h - 1; y >= 0; --y) {  // GL rows run bottom to top
    raw.push_back('\0');
    raw.append(reinterpret_cast<const char*>(&rgba[static_cast<size_t>(y) * w * 4]), static_cast<size_t>(w) * 4);
  }
  uLongf len = compressBound(static_cast<uLong>(raw.size()));
  std::string z(len, '\0');
  compress2(reinterpret_cast<Bytef*>(z.data()), &len, reinterpret_cast<const Bytef*>(raw.data()),
            static_cast<uLong>(raw.size()), 6);
  z.resize(len);
  std::string ihdr = be32(static_cast<uint32_t>(w)) + be32(static_cast<uint32_t>(h)) + std::string("\x08\x06\x00\x00\x00", 5);
  std::ofstream f(path, std::ios::binary);
  f << "\x89PNG\r\n\x1a\n";
  for (const auto& [type, data] : {std::pair<std::string, std::string>{"IHDR", ihdr}, {"IDAT", z}, {"IEND", ""}}) {
    f << be32(static_cast<uint32_t>(data.size())) << type << data << be32(static_cast<uint32_t>(crc(type, data)));
  }
}

std::string jsonEscape(const std::string& s) {
  std::string o;
  for (char c : s) {
    if (c == '"' || c == '\\') o.push_back('\\');
    o.push_back(c);
  }
  return o;
}

bool parsePair(const char* s, double* a, double* b) { return std::sscanf(s, "%lf,%lf", a, b) == 2; }

}  // namespace

struct SlowRoad {
  dm::LatLon a, b;
  int level = 1;
  bool oneSide = false;
};

int main(int argc, char** argv) {
  std::vector<SlowRoad> slow;
  bool oneSide = false;
  try {
    std::vector<std::string> maps;
    dm::LatLon target{std::nan(""), 0}, mark{std::nan(""), 0};
    bool bare = false; std::string parks; std::vector<std::vector<dm::LatLon>> leads; std::vector<dm::LatLon> gates; dm::LatLon flatAt{std::nan(""), 0};
    struct Jam { double a, b; int l; };
    std::vector<Jam> jam;
    std::string out = "map.png", theme = "night", core, ways, roadside, heights;
    float raise = 1;
    double mph = 25, density = 0;
    std::vector<std::array<float, 4>> cards;
    std::vector<dm::LatLon> arrow;
    dm::map::FollowConfig followCfg;  // --tilt and --junction-tilt: the driver's view at other tilts than the app's
    dm::map::Camera cam;
    cam.width = 1080;
    cam.height = 2160;
    double toLat = NAN, toLon = NAN, drive = 0, arrowAt = -1, arrowLen = 0;
    bool car = false, immersive = false;
    int frames = 0;
    double mostAsked = -1;
    bool tooMuch = false;
    for (int i = 1; i < argc; ++i) {
      const std::string a = argv[i];
      auto next = [&]() -> const char* {
        if (i + 1 >= argc) fail("Missing value after " + a);
        return argv[++i];
      };
      if (a == "--map") maps.push_back(next());
      else if (a == "--at") parsePair(next(), &cam.lat, &cam.lon);
      else if (a == "--zoom") cam.zoom = std::atof(next());
      else if (a == "--bearing") cam.bearingDeg = std::atof(next());
      else if (a == "--pitch") cam.pitchDeg = std::atof(next());
      else if (a == "--theme") theme = next();
      else if (a == "--size") std::sscanf(next(), "%dx%d", &cam.width, &cam.height);
      else if (a == "--center-y") cam.centerY = std::atof(next());
      else if (a == "--core") core = next();
      else if (a == "--ways") ways = next();
      else if (a == "--roadside") roadside = next();
      else if (a == "--heights") heights = next();
      else if (a == "--immersive") immersive = true;
      else if (a == "--raise") raise = static_cast<float>(std::atof(next()));
      else if (a == "--mph") mph = std::atof(next());
      else if (a == "--clear") {  // a card, in pixels: no names under it (may be repeated)
        std::array<float, 4> b{};
        if (std::sscanf(next(), "%f,%f,%f,%f", &b[0], &b[1], &b[2], &b[3]) != 4) fail("--clear needs x0,y0,x1,y1");
        cards.push_back(b);
      } else if (a == "--tilt") followCfg.pitchDeg = std::atof(next());
      else if (a == "--junction-tilt") followCfg.junctionPitchDeg = std::atof(next());
      else if (a == "--density") density = std::atof(next());
      else if (a == "--to") parsePair(next(), &toLat, &toLon);
      else if (a == "--drive") drive = std::atof(next());
      else if (a == "--car") car = true;
      else if (a == "--slow" || a == "--stopped") {
        SlowRoad r;
        r.level = a == "--slow" ? 1 : 2;
        r.oneSide = oneSide;
        if (std::sscanf(next(), "%lf,%lf,%lf,%lf", &r.a.lat, &r.a.lon, &r.b.lat, &r.b.lon) != 4) fail("--slow needs lat,lon,lat,lon");
        slow.push_back(r);
      } else if (a == "--one-side") oneSide = true;
      else if (a == "--mark") parsePair(next(), &mark.lat, &mark.lon);
      else if (a == "--bare") bare = true;
      else if (a == "--parks") parks = next();
      else if (a == "--lead") { std::vector<dm::LatLon> l(2); std::sscanf(next(), "%lf,%lf,%lf,%lf", &l[0].lat, &l[0].lon, &l[1].lat, &l[1].lon); leads.push_back(l); }
      else if (a == "--gate") { dm::LatLon p; parsePair(next(), &p.lat, &p.lon); gates.push_back(p); }
      else if (a == "--flat-at") { parsePair(next(), &flatAt.lat, &flatAt.lon); }
      else if (a == "--jam") { double p, q; int l; std::sscanf(next(), "%lf,%lf,%d", &p, &q, &l); jam.push_back({p, q, l}); }
      else if (a == "--target") {
        double la, lo;
        parsePair(next(), &la, &lo);
        target = {la, lo};
      } else if (a == "--arrow-at") arrowAt = std::atof(next());
      else if (a == "--arrow-len") arrowLen = std::atof(next());  // round a roundabout: metres from entry to exit
      else if (a == "--frames") frames = std::atoi(next());
      else if (a == "--most-asked") mostAsked = std::atof(next());
      else if (a == "--out") out = next();
      else fail("Unknown option " + a);
    }
    if (maps.empty()) fail("Give at least one --map");

    // --- EGL without a window: a context and an off-screen framebuffer.
    auto getPlatformDisplay =
        reinterpret_cast<PFNEGLGETPLATFORMDISPLAYEXTPROC>(eglGetProcAddress("eglGetPlatformDisplayEXT"));
    EGLDisplay dpy = getPlatformDisplay ? getPlatformDisplay(EGL_PLATFORM_SURFACELESS_MESA, EGL_DEFAULT_DISPLAY, nullptr)
                                        : eglGetDisplay(EGL_DEFAULT_DISPLAY);
    if (dpy == EGL_NO_DISPLAY || !eglInitialize(dpy, nullptr, nullptr)) fail("No EGL display");
    const EGLint cfgAttr[] = {EGL_RENDERABLE_TYPE, EGL_OPENGL_ES3_BIT, EGL_SURFACE_TYPE, 0, EGL_NONE};
    EGLConfig cfg;
    EGLint n = 0;
    if (!eglChooseConfig(dpy, cfgAttr, &cfg, 1, &n) || n < 1) fail("No EGL config for OpenGL ES 3");
    eglBindAPI(EGL_OPENGL_ES_API);
    const EGLint ctxAttr[] = {EGL_CONTEXT_MAJOR_VERSION, 3, EGL_NONE};
    EGLContext ctx = eglCreateContext(dpy, cfg, EGL_NO_CONTEXT, ctxAttr);
    if (ctx == EGL_NO_CONTEXT || !eglMakeCurrent(dpy, EGL_NO_SURFACE, EGL_NO_SURFACE, ctx)) fail("No GL context");

    const int w = cam.width, h = cam.height;
    GLuint msFbo, msColor, msStencil, fbo, color;
    glGenFramebuffers(1, &msFbo);
    glGenRenderbuffers(1, &msColor);
    glGenRenderbuffers(1, &msStencil);
    glBindRenderbuffer(GL_RENDERBUFFER, msColor);
    glRenderbufferStorageMultisample(GL_RENDERBUFFER, 4, GL_RGBA8, w, h);
    glBindRenderbuffer(GL_RENDERBUFFER, msStencil);
    glRenderbufferStorageMultisample(GL_RENDERBUFFER, 4, GL_DEPTH24_STENCIL8, w, h);
    glBindFramebuffer(GL_FRAMEBUFFER, msFbo);
    glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, msColor);
    glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_STENCIL_ATTACHMENT, GL_RENDERBUFFER, msStencil);
    if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) fail("Framebuffer incomplete");
    glGenFramebuffers(1, &fbo);
    glGenRenderbuffers(1, &color);
    glBindRenderbuffer(GL_RENDERBUFFER, color);
    glRenderbufferStorage(GL_RENDERBUFFER, GL_RGBA8, w, h);
    glBindFramebuffer(GL_FRAMEBUFFER, fbo);
    glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, color);

    if (density <= 0) density = w / 412.0;  // a Pixel 8 is ~412 dp wide
    std::vector<dm::map::RouteMarker> markers;
    dm::map::MapView view;
    view.setDensity(static_cast<float>(density));
    for (const auto& m : maps) view.addSource(m);
    if (!heights.empty()) view.setHeights(heights);
    view.setGuessHeights(immersive);
    view.setTarget(target.lat, target.lon);
    view.setTheme(theme == "day" ? dm::map::Theme::Day : theme == "black" ? dm::map::Theme::Black : theme == "sun" ? dm::map::Theme::Sun : dm::map::Theme::Night);

    if (!core.empty() && !std::isnan(toLat)) {
      auto rc = dm::RoutingCore::open(core);
      std::vector<dm::FlowLine> flow;
      for (const auto& r : slow) flow.push_back({rc->routes(r.a, r.b, dm::RouteOptions{}).front().points, r.level, r.oneSide});
      view.setRoadTraffic(flow);
      const auto routes = rc->routes({cam.lat, cam.lon}, {toLat, toLon}, dm::RouteOptions{});
      const auto& pts = routes.front().points;
      view.setRoute(pts);
      // Walk `drive` metres along the route for the car.
      double done = 0;
      size_t i = 0;
      for (; i + 1 < pts.size(); ++i) {
        const double seg = dm::distanceM(pts[i], pts[i + 1]);
        if (done + seg >= drive) break;
        done += seg;
      }
      if (i + 1 >= pts.size()) i = pts.size() - 2;
      const double seg = std::max(dm::distanceM(pts[i], pts[i + 1]), 1e-6);
      const double f = std::clamp((drive - done) / seg, 0.0, 1.0);
      cam.lat = pts[i].lat + (pts[i + 1].lat - pts[i].lat) * f;
      cam.lon = pts[i].lon + (pts[i + 1].lon - pts[i].lon) * f;
      // Heading: towards a point ~40 m ahead, for a steadier picture.
      size_t j = i + 1;
      double ahead = dm::distanceM({cam.lat, cam.lon}, pts[j]);
      while (j + 1 < pts.size() && ahead < 40) {
        ahead += dm::distanceM(pts[j], pts[j + 1]);
        ++j;
      }
      cam.bearingDeg = dm::bearingDeg({cam.lat, cam.lon}, pts[j]);
      view.setRouteProgress(drive);
      if (arrowAt >= 0) {
        // The turn arrow: from 30 m before to 22 m after that point on the route (after the exit with --arrow-len).
        dm::map::FollowCamera f;
        f.setRoute(pts);
        view.setTurnArrow(f.routeSlice(arrowAt - 30, arrowAt + arrowLen + 22));
      }
      if (!ways.empty()) {
        const auto tags = dm::WayTagsFile::open(ways);
        const dm::Guidance g = [&] {
          const dm::Roadside side = dm::Roadside::read(roadside);
          return dm::buildGuidance(routes.front(), *tags, {toLat, toLon}, nullptr, &side);
        }();
        const dm::Step* turn = nullptr;
        for (const auto& s : g.steps) {
          std::printf("step %5.0f m  exit %d  lanes %zu  round %.0f m  %s\n", s.atM, s.roundaboutExit, s.lanes.arrows.size(), std::max(0.0, s.leaveAtM - s.atM), s.text.c_str());
          if (!turn && std::max(s.atM, s.leaveAtM) > drive && s.type != dm::Maneuver::Arrive && s.type != dm::Maneuver::Continue) turn = &s;
        }
        dm::map::FollowCamera follow(followCfg);
        dm::map::RoadView road;
        road.setRoute(pts);
        if (immersive) {
          std::vector<dm::LatLon> line;
          std::vector<double> cum;
          road.setRoads(g.runs, g.gapsAtM, g.decks);
          road.inLane(&line, &cum);
          view.setRoute(line, cum);
          view.setRouteProgress(drive);
          follow.setRoute(line, cum);
        } else {
          follow.setRoute(pts);
        }
        follow.setClose(immersive);
        dm::map::FollowInput in;
        in.pos = {cam.lat, cam.lon};
        in.headingDeg = cam.bearingDeg;
        in.onRoute = true;
        in.alongM = drive;
        in.speedMps = mph * 0.44704;
        if (turn) {
          in.nextTurnAtM = turn->atM;
          const bool slip = turn->type == dm::Maneuver::ExitLeft || turn->type == dm::Maneuver::ExitRight;  // as DriveMateApp.kt tells the map
          if (!slip && turn->leaveAtM > turn->atM) in.nextTurnEndM = turn->leaveAtM;
          in.closeUp = slip;
        }
        double deckEnd = -1;
        for (const auto& d : g.decks) {
          std::printf("lanes drawn %.0f to %.0f m: %zu%s\n", d.fromM, d.toM, d.lanes.arrows.size(), d.twoWay ? ", two-way" : "");
          if (deckEnd < 0 && d.toM > drive && d.fromM - drive < 400) {
            view.setLaneDeck(dm::map::buildDeck(follow.routeSlice(d.fromM, d.toM), d.lanes, d.twoWay));
            deckEnd = d.toM;
            if (immersive) follow.setLanes(d.fromM, d.toM);
          }
        }
        std::vector<dm::map::MapView::TrafficLine> tl;
        for (const auto& j : jam) tl.push_back({follow.routeSlice(j.a, j.b), j.a, j.l});
        view.setTraffic(tl);
        dm::map::FollowPose pose;
        for (int k = 0; k < 200; ++k) {  // let the easing settle, standing still in time
          in.t = k * 0.1;
          follow.update(in);
          pose = follow.frame(in.t);
        }
        cam.zoom = pose.zoom;
        cam.pitchDeg = pose.pitchDeg;
        cam.bearingDeg = pose.bearingDeg;
        if (immersive) cam.lat = pose.pos.lat, cam.lon = pose.pos.lon;
        auto add = [&](dm::map::MarkerKind kind, double at, const std::string& text = "") {
          const auto p = follow.routeSlice(at - 0.5, at + 0.5);
          if (!p.empty()) markers.push_back({kind, at, p.back(), text});
        };
        for (double at : g.camerasAtM) add(dm::map::MarkerKind::Camera, at);
        for (double at : g.signalsAtM)
          if (!immersive || at - drive > 200) add(dm::map::MarkerKind::Signal, at);
        if (immersive) {
          std::vector<dm::map::SceneItem> items;
          for (const dm::RoadProp& p : g.props) {
            if (p.atM < drive - 40 || p.atM > drive + 500) continue;
            double bearing = 0;
            const dm::LatLon at = road.place(p.atM, &bearing);
            std::printf("on the road %5.0f m: %s, %.1f m to the edge%s\n", p.atM - drive, p.kind == dm::RoadProp::Signal ? "lights" : p.kind == dm::RoadProp::Zebra ? "zebra" : "signal crossing", p.halfM, p.oneWay ? ", one way" : "");
            items.push_back({static_cast<dm::map::SceneItem::Kind>(p.kind), at, bearing, road.halfM(p.atM), p.oneWay});
          }
          const double metrePx = 512.0 * std::exp2(cam.zoom) / (40075016.7 * std::cos(cam.lat * 3.14159265358979 / 180));
          auto mesh = dm::map::buildScene(items, {cam.lat, cam.lon}, dm::map::sceneScale(metrePx, density, dm::map::MapView::routePx(cam.zoom, density) * (1 - dm::map::MapView::nearness(cam.zoom))));
          road.add(mesh, drive, theme == "day" ? dm::map::Theme::Day : dm::map::Theme::Night);
          view.setScene(std::move(mesh));
          view.setImmersive(1);
        }
        for (double at : g.humpsAtM) add(dm::map::MarkerKind::Hump, at);
        add(dm::map::MarkerKind::Destination, g.pointAtM.back());
        if (turn && turn->atM - drive < 500) {
          const double scale = std::exp2(std::clamp(17.0 - cam.zoom, 0.0, 2.0));
          const double end = std::max(turn->atM, turn->leaveAtM);
          const bool lanes = deckEnd > 0 && cam.zoom > dm::map::MapView::kDeckZoom + 0.25 && deckEnd < turn->atM + 5;  // as drive_map_frame.cpp
          arrow = follow.routeSlice(lanes ? std::max(turn->atM - 30 * scale, deckEnd - 3) : turn->atM - 30 * scale, end + 22 * scale);
          view.setTurnArrow(arrow);
          add(dm::map::MarkerKind::NextRoad, end + 70 * scale, turn->road);
        }
        std::printf("view zoom %.2f pitch %.0f; %zu cameras %zu lights %zu bumps\n", cam.zoom, cam.pitchDeg,
                    g.camerasAtM.size(), g.signalsAtM.size(), g.humpsAtM.size());
      }
      car = true;
      std::printf("route %.0f m, %.0f s; car at %.5f,%.5f heading %.0f\n", routes.front().metres,
                  routes.front().seconds, cam.lat, cam.lon, cam.bearingDeg);
    }
    view.setLandmark(mark.lat, mark.lon);
    view.setPlainBuildings(bare);
    if (!parks.empty()) view.setCarParks(dm::CarParks::open(parks));
    view.setLeads(leads);
    if (!parks.empty() && !std::isnan(flatAt.lat)) for (auto& c : dm::CarParks::open(parks)->in(flatAt.lat - .004, flatAt.lon - .0065, flatAt.lat + .004, flatAt.lon + .0065)) {
      if (c.entrance || c.who == dm::CarPark::Private || c.kind == dm::CarPark::Street || c.groundM2 < 350) continue;
      dm::LatLon at{0, 0}; for (auto& p : c.corners) at.lat += p.lat / c.corners.size(), at.lon += p.lon / c.corners.size();
      markers.push_back({dm::map::MarkerKind::Parking, 0, at, {}}); }
    if (leads.size() && !gates.empty()) for (auto& m : markers) if (m.kind == dm::map::MarkerKind::Destination) m.pos = leads.back().back();
    for (auto& g : gates) markers.push_back({dm::map::MarkerKind::WayIn, 0, g, {}});
    if (!std::isnan(flatAt.lat)) { view.setCar(car, cam.lat, cam.lon, cam.bearingDeg); cam.lat = flatAt.lat; cam.lon = flatAt.lon; cam.bearingDeg = 0; cam.pitchDeg = 0; }
    if (std::isnan(flatAt.lat)) view.setCar(car, cam.lat, cam.lon, cam.bearingDeg);
    dm::map::LabelOptions lo;
    lo.density = static_cast<float>(density);
    cam.update();
    dm::map::MarkerOptions mo;
    mo.density = lo.density;
    mo.carAlongM = drive;
    if (car) {
      // As the app does: no names on the car, under the cards or on the turn arrow.
      const float r = 56 * lo.density, x = cam.width / 2.0f, y = static_cast<float>(cam.height * cam.centerY);
      cards.push_back({x - r, y - r, x + r, y + r});
      mo.keepClear = lo.keepClear = cards;
      if (!arrow.empty()) {
        std::array<float, 4> b{1e9f, 1e9f, -1e9f, -1e9f};
        for (const auto& p : arrow) {
          double sx, sy;
          if (!cam.project(dm::map::Camera::mercX(p.lon) * cam.worldSize, dm::map::Camera::mercY(p.lat) * cam.worldSize, &sx, &sy)) continue;
          b = {std::min(b[0], float(sx)), std::min(b[1], float(sy)), std::max(b[2], float(sx)), std::max(b[3], float(sy))};
        }
        const float pad = 14 * lo.density;
        if (b[2] >= b[0]) lo.keepClear.push_back({b[0] - pad, b[1] - pad, b[2] + pad, b[3] + pad});
      }
    }
    const auto marks = dm::map::placeMarkers(cam, markers, mo);
    for (const auto& m : marks) lo.keepClear.push_back(dm::map::markerBox(m));
    view.setLabelOptions(lo);
    glBindFramebuffer(GL_FRAMEBUFFER, msFbo);
    // Render until every tile is loaded and uploaded.
    bool done = false;
    for (int pass = 0; pass < 50 && !done; ++pass) {
      done = view.render(cam);
      if (!done) view.waitIdle();
    }
    // Time a frame with everything ready: the middle one of nine.
    auto frame = [&](float buildings) {
      view.setBuildings(buildings);
      std::vector<double> took;
      for (int k = 0; k < 9; ++k) {
        const auto t0 = std::chrono::steady_clock::now();
        view.render(cam);
        glFinish();
        took.push_back(std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count());
      }
      std::sort(took.begin(), took.end());
      return took[4];
    };
    const double flat = frame(0), ms = heights.empty() && !immersive ? flat : frame(raise);
    if (!heights.empty() || immersive) std::printf("buildings: frame %.1f ms flat, %.1f ms with heights (software GL)\n", flat, ms);

    glBindFramebuffer(GL_READ_FRAMEBUFFER, msFbo);
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, fbo);
    glBlitFramebuffer(0, 0, w, h, 0, 0, w, h, GL_COLOR_BUFFER_BIT, GL_NEAREST);
    glBindFramebuffer(GL_READ_FRAMEBUFFER, fbo);
    std::vector<uint8_t> px(static_cast<size_t>(w) * h * 4);
    glReadPixels(0, 0, w, h, GL_RGBA, GL_UNSIGNED_BYTE, px.data());
    writePng(out, w, h, px);
    // A blank or one-colour picture means nothing was drawn.
    std::vector<uint32_t> colours;
    for (size_t i = 0; i < px.size(); i += 4 * 97) colours.push_back(px[i] << 16 | px[i + 1] << 8 | px[i + 2]);
    std::sort(colours.begin(), colours.end());
    const size_t distinct = static_cast<size_t>(std::unique(colours.begin(), colours.end()) - colours.begin());

    const auto st = view.stats();
    std::printf("%s: %d tiles (%d stand-ins), %.1f MB geometry, frame %.0f ms (software GL), %zu labels, complete=%d\n",
                out.c_str(), st.tilesDrawn, st.tilesFallback, st.geometryMb, ms, view.labels().size(), done);

    std::ofstream lj(out + ".labels.json");
    lj << "[\n";
    const auto& labels = view.labels();
    for (size_t i = 0; i < labels.size(); ++i) {
      const auto& l = labels[i];
      lj << "  {\"kind\": " << static_cast<int>(l.kind) << ", \"text\": \"" << jsonEscape(l.text) << "\", \"x\": " << l.x
         << ", \"y\": " << l.y << ", \"angle\": " << l.angle << ", \"size\": " << l.size << ", \"alpha\": " << l.alpha
         << ", \"curve\": " << l.curve << "}" << (i + 1 < labels.size() || !marks.empty() ? "," : "") << "\n";
    }
    // The markers, most important last (drawn on top), as the app gets them.
    for (size_t i = marks.size(); i-- > 0;) {
      const auto& m = marks[i];
      lj << "  {\"kind\": " << static_cast<int>(m.kind) << ", \"text\": \"" << jsonEscape(m.text) << "\", \"x\": " << m.x
         << ", \"y\": " << m.y << ", \"angle\": 0, \"size\": " << m.size << ", \"alpha\": " << m.alpha << "}"
         << (i ? "," : "") << "\n";
    }
    lj << "]\n";

    if (frames > 0) {
      glBindFramebuffer(GL_FRAMEBUFFER, msFbo);
      const auto cards0 = mo.keepClear;
      std::vector<double> times;
      dm::map::MarkerWork work;
      dm::map::LabelFrame frame;
      size_t sum = 0;  // of everything the app would draw on top: the same before and after a change
      for (int k = -60; k < frames; ++k) {  // two seconds first, for the tiles and the lists to grow
        const dm::LatLon on = dm::destination({cam.lat, cam.lon}, cam.bearingDeg, mph * 0.44704 / 30);
        cam.lat = on.lat;
        cam.lon = on.lon;
        mo.carAlongM += mph * 0.44704 / 30;
        cam.update();
        view.setCar(car, cam.lat, cam.lon, cam.bearingDeg);
        if (k == 0) gAsked = gBytes = 0;
        const auto t = std::chrono::steady_clock::now();
        gCounting = true;
        dm::map::placeMarkers(cam, markers, mo, work);
        const auto& seen = work.out;
        lo.keepClear = cards0;
        for (const auto& m : seen) lo.keepClear.push_back(dm::map::markerBox(m));
        view.setLabelOptions(lo);
        const bool ready = view.render(cam);
        frame.fill(view.labels(), seen);
        gCounting = false;
        if (k >= 0) times.push_back(std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t).count());
        if (!ready) view.waitIdle();
        for (const auto& l : view.labels())
          for (float f : {l.x, l.y, l.angle, l.size, l.alpha}) sum = sum * 31 + std::hash<float>()(f) + std::hash<std::string>()(l.text);
        for (const auto& m : seen)
          for (float f : {m.x, m.y, m.size, m.alpha}) sum = sum * 31 + std::hash<float>()(f) + std::hash<std::string>()(m.text);
      }
      std::sort(times.begin(), times.end());
      std::printf("frames %d: memory asked for %.1f times a frame, %.1f KB a frame; middle %.2f ms, 95%% %.2f ms (software GL); check %016zx\n", frames,
                  static_cast<double>(gAsked) / frames, static_cast<double>(gBytes) / 1024.0 / frames, times[times.size() / 2], times[times.size() * 95 / 100], sum);
      tooMuch = mostAsked >= 0 && static_cast<double>(gAsked) / frames > mostAsked;
    }
    eglMakeCurrent(dpy, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
    eglDestroyContext(dpy, ctx);
    eglTerminate(dpy);
    if (distinct < 4) {
      std::fprintf(stderr, "dm_map_snapshot: the picture is nearly blank (%zu colours)\n", distinct);
      return 3;
    }
    if (tooMuch) {
      std::fprintf(stderr, "dm_map_snapshot: a frame asks for memory more than %.1f times\n", mostAsked);
      return 4;
    }
    return done ? 0 : 2;
  } catch (const std::exception& e) {
    std::fprintf(stderr, "dm_map_snapshot: %s\n", e.what());
    return 1;
  }
}
