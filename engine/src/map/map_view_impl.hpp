#pragma once
// The inside of the map (MapView::Impl): what it keeps, and what its parts do. map_tiles.cpp loads the squares and hands them to the
// graphics chip; map_scene_gl.cpp draws what stands on the ground; map_route_gl.cpp the route, traffic and the car; map_frame.cpp a whole frame.

#include "dm/map/map_view.hpp"

#include <GLES3/gl3.h>

#include <atomic>
#include <utility>
#include <algorithm>
#include <cmath>
#include <condition_variable>
#include <deque>
#include <iterator>
#include <map>
#include <mutex>
#include <stdexcept>
#include <thread>
#include <unordered_map>
#include <unordered_set>

#include "dm/map/heights.hpp"
#include "dm/terrain.hpp"
#include "dm/map/mvt.hpp"
#include "dm/map/pmtiles.hpp"
#include "dm/map/route_markers.hpp"
#include "dm/map/tile_geometry.hpp"

#include "map_shaders.hpp"

namespace dm::map {
namespace parts {

constexpr double kPi = 3.14159265358979323846;
constexpr double kBuildingZoom = 15.7, kBuildingReachM = 900.0;
// Slow, stopped, closed. A closed road is striped white as well, so that nobody has to tell two reds apart.
// Last, where a provider's map says something else than ours: under the others.
constexpr int kLevels = 4;
constexpr int kStopped = 1, kClosed = 2, kDiffers = 3;
constexpr double kNearRouteDp = 14.0;  // the route's line close up in the immersive view, without its edge
constexpr double kBesideM = 65.0;       // buildings further than this from the route are not raised: they say nothing about the way
constexpr int kHalo = 48;  // corners of the car's halo
constexpr double kCarDp = 21, kHaloDp = 1.75 * kCarDp;  // half its length, and the halo's radius
constexpr double kRouteUnits = 16777216.0;  // route coordinates: Mercator x 2^24, from the route's origin

inline GLuint compile(GLenum type, const char* src) {
  const GLuint s = glCreateShader(type);
  glShaderSource(s, 1, &src, nullptr);
  glCompileShader(s);
  GLint ok = 0;
  glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
  if (!ok) {
    char log[1024];
    glGetShaderInfoLog(s, sizeof log, nullptr, log);
    throw std::runtime_error(std::string("Map shader failed: ") + log);
  }
  return s;
}

constexpr int kBacks = 8;  // u_back in the route's shader

struct Program {
  GLuint id = 0;
  GLint matrix = -1, color = -1, half = -1, passed = -1, progress = -1, farW = -1, carW = -1, dash = -1, gap = -1, back = -1, tree = -1, glass = -1;
  void build(const char* vs, const char* fs) {
    const GLuint v = compile(GL_VERTEX_SHADER, vs), f = compile(GL_FRAGMENT_SHADER, fs);
    id = glCreateProgram();
    glAttachShader(id, v);
    glAttachShader(id, f);
    glLinkProgram(id);
    glDeleteShader(v);
    glDeleteShader(f);
    GLint ok = 0;
    glGetProgramiv(id, GL_LINK_STATUS, &ok);
    if (!ok) throw std::runtime_error("Map shader link failed");
    matrix = glGetUniformLocation(id, "u_matrix");
    color = glGetUniformLocation(id, "u_color");
    half = glGetUniformLocation(id, "u_half");
    passed = glGetUniformLocation(id, "u_passed");
    progress = glGetUniformLocation(id, "u_progress");
    farW = glGetUniformLocation(id, "u_farW");
    carW = glGetUniformLocation(id, "u_carW");
    dash = glGetUniformLocation(id, "u_dash");
    back = glGetUniformLocation(id, "u_back");
    gap = glGetUniformLocation(id, "u_gap");
    tree = glGetUniformLocation(id, "u_tree");
    glass = glGetUniformLocation(id, "u_glass");
  }
};

inline void setMatrix(GLint loc, const Mat4& m) {
  float f[16];
  for (int i = 0; i < 16; ++i) f[i] = static_cast<float>(m[i]);
  glUniformMatrix4fv(loc, 1, GL_FALSE, f);
}

inline void setColor(GLint loc, const Rgba& c, float alpha = 1.0f) { glUniform4f(loc, c.r, c.g, c.b, c.a * alpha); }

inline Rgba rgb(uint32_t c) { return {((c >> 16) & 0xFF) / 255.0f, ((c >> 8) & 0xFF) / 255.0f, (c & 0xFF) / 255.0f, 1}; }

inline double haversine(double lat1, double lon1, double lat2, double lon2) {
  const double r = kPi / 180, dlat = (lat2 - lat1) * r, dlon = (lon2 - lon1) * r;
  const double a = std::sin(dlat / 2) * std::sin(dlat / 2) +
                   std::cos(lat1 * r) * std::cos(lat2 * r) * std::sin(dlon / 2) * std::sin(dlon / 2);
  return 2 * 6371008.8 * std::asin(std::min(1.0, std::sqrt(a)));
}

// ---------------------------------------------------------------- data
struct Source {
  std::shared_ptr<PmTiles> file;
  int id = 0;
  // The world outline (Protomaps schema). The UK files are cut to the UK's
  // shape, so where the outline has its own detail (z0-6) it draws whole
  // tiles, without a seam where the UK file's data stops.
  bool overview = false;
  double mx0 = 0, my0 = 0, mx1 = 1, my1 = 1;  // bounds, Mercator 0..1
  bool covers(int z, int x, int y) const {
    const double s = 1.0 / (1 << z);
    return x * s < mx1 && (x + 1) * s > mx0 && y * s < my1 && (y + 1) * s > my0;
  }
};

struct BuiltTile {
  TileGeometry geo;
  HighMesh high;  // buildings with their height; let go of once the GPU has it
  uint32_t highCount = 0;
  std::vector<uint32_t> highIdx;  // its triangles, and whose they are: only some go to the GPU at a time
  std::vector<HighMesh::Part> highParts;
  std::vector<BridgeLine> bridges;  // roads and railways on bridges, places in the tile (0..1)
  std::vector<std::vector<BridgeLine::Point>> middles;  // two-way roads with a line down their middle, the same
  int z = 0, x = 0, y = 0;  // the data tile drawn
};

struct GlTile {
  GLuint vao[3] = {0, 0, 0}, vbo[3] = {0, 0, 0}, ibo[3] = {0, 0, 0};
  size_t bytes = 0;
  std::shared_ptr<BuiltTile> keep;
  uint32_t highShown = 0;  // of the buildings' triangles, those beside the route...
  int64_t highFor = -1;    // ...and for which stretch of which route
};

struct Entry {
  std::shared_ptr<BuiltTile> tile;  // null: no map data here (draw the background)
  uint64_t lastUsed = 0;
};

struct RouteVertex {
  float x, y, nx, ny, dist;
};

// How wide the route is drawn. In dp: 5 for the whole route at once, up to 17 (wider than any road) in the driving view.
inline double routePx(double zoom, double density) { return std::clamp(5.0 + (zoom - 12.5) * 2.4, 5.0, 17.0) * density; }

// The roads and railways on bridges, with about how wide they are.
inline std::vector<BridgeLine> bridgesIn(const Tile& tile) {
  static constexpr double kHalf[] = {2.2, 3.0, 3.3, 3.7, 4.0, 4.5, 6.5};  // service to motorway
  std::vector<BridgeLine> out;
  for (const Layer& layer : tile.layers) {
    if (layer.name != "streets") continue;
    const double scale = 1.0 / static_cast<double>(layer.extent ? layer.extent : 4096);
    for (const Feature& f : layer.features) {
      if (f.type != Feature::Geom::Line || !f.flag("bridge") || f.flag("tunnel")) continue;
      const Classified c = classify(f, layer.name);
      double half = 0;
      if (c.bucket == kRail) half = 3.0;
      else if (c.bucket >= kFirstBridge && c.bucket < kFirstBridge + 7) half = c.link ? 3.0 : kHalf[c.bucket - kFirstBridge];
      if (half <= 0) continue;
      for (const auto& line : f.lines) {
        BridgeLine b;
        b.halfM = half;
        for (const auto& p : line) b.points.push_back({p.x * scale, p.y * scale});
        if (b.points.size() >= 2) out.push_back(std::move(b));
      }
    }
  }
  return out;
}

// The middles of the two-way roads that have a line there: not service roads.
inline std::vector<std::vector<BridgeLine::Point>> middlesIn(const Tile& tile) {
  std::vector<std::vector<BridgeLine::Point>> out;
  for (const Layer& layer : tile.layers) {
    if (layer.name != "streets") continue;
    const double scale = 1.0 / static_cast<double>(layer.extent ? layer.extent : 4096);
    for (const Feature& f : layer.features) {
      if (f.type != Feature::Geom::Line || f.flag("tunnel") || f.flag("rail") || f.flag("oneway") || f.flag("oneway_reverse") || f.flag("link")) continue;
      const Classified c = classify(f, layer.name);
      const int cls = c.bucket >= kFirstBridge && c.bucket < kBucketCount ? c.bucket - kFirstBridge : c.bucket >= kFirstRoad && c.bucket < kFirstBridgeCasing ? c.bucket - kFirstRoad : -1;
      if (cls < 1 || cls > 5) continue;
      for (const auto& line : f.lines) {
        std::vector<BridgeLine::Point> p;
        for (const auto& q : line) p.push_back({q.x * scale, q.y * scale});
        if (p.size() >= 2) out.push_back(std::move(p));
      }
    }
  }
  return out;
}

inline TileKey parentAt(const TileKey& k, int z) {
  const int d = k.z - z;
  return {z, k.x >> d, k.y >> d};
}

struct SourceKey {
  int source;
  TileKey key;
  bool operator==(const SourceKey& o) const { return source == o.source && key == o.key; }
};
struct SourceKeyHash {
  size_t operator()(const SourceKey& k) const { return TileKeyHash()(k.key) * 31 + static_cast<size_t>(k.source); }
};

}  // namespace parts

using namespace parts;

struct MapView::Impl {
  // --- shared with the loader thread
  std::mutex mutex;
  std::condition_variable wake, idle;
  std::vector<std::shared_ptr<Source>> sources;
  int nextSourceId = 0;
  uint64_t sourcesVersion = 0;
  std::deque<TileKey> queue;
  int busy = 0;  // tiles being built right now
  bool stop = false;
  std::vector<std::pair<TileKey, std::shared_ptr<BuiltTile>>> results;
  uint64_t resultsVersion = 0;  // the sources version the results were made with
  std::mutex cacheMutex;        // the data-tile cache below, and GL eviction
  std::unordered_map<SourceKey, std::weak_ptr<BuiltTile>, SourceKeyHash> dataCache;
  std::shared_ptr<const Heights> heights;  // of buildings, if there are any
  std::shared_ptr<const CarParks> parks;
  bool guessHeights = false;               // and a usual one for the others
  std::shared_ptr<const Terrain> terrain;  // of the ground, if there is any
  std::vector<std::thread> workers;  // a few, so tiles build in parallel

  // --- GL thread only
  bool glReady = false;
  Program fill, line, route, haze, high, hill, picture, scene;
  // What stands on the road: [0] lights and crossings, [1] bridges.
  GLuint sceneVao[2] = {}, sceneVbo[2] = {}, sceneIbo[2] = {};
  GLsizei sceneKerb = 0, sceneSurface = 0, scenePaint = 0, sceneSolid = 0, sceneBridges = 0, sceneMiddles = 0;
  LatLon sceneOrigin[2];
  double bridgesAtM = -1e9;     // where on the route the bridges were last looked for
  size_t bridgeTiles = 0;       // and in how many squares
  size_t routeDone = 0;         // and on which route
  // Pictures from above. `loaded` belongs to the drawing thread; the rest is behind pictureMutex.
  struct Picture {
    GLuint texture = 0;
    uint64_t lastUsed = 0;
  };
  struct NewPicture {
    TileKey key;
    int width = 0, height = 0;
    std::vector<uint8_t> rgba;
  };
  static constexpr size_t kMostPictures = 96;
  std::unordered_map<TileKey, Picture, TileKeyHash> loaded;
  CoverWork pictureCover;
  mutable std::mutex pictureMutex;
  bool picturesOn = false;
  std::vector<int> picturesWanted;
  std::vector<NewPicture> picturesNew;
  GLuint quadVao = 0, quadVbo = 0;
  // The net of slopes about the camera, and what it was made for.
  GLuint hillVao = 0, hillVbo = 0, hillIbo = 0;
  const Terrain* hillOf = nullptr;
  TileKey hillTile{};
  double hillX = 0, hillY = 0, hillR = 0;
  std::vector<float> hillHigh, hillNet;
  GLuint carVao = 0, carVbo = 0;
  GLuint haloVao = 0, haloVbo = 0;
  GLuint chevVao = 0, chevVbo = 0, chevIbo = 0;
  GLuint routeVao = 0, routeVbo = 0, routeIbo = 0;
  GLsizei routeCount = 0;
  std::vector<std::pair<double, double>> routeBack;  // stretches of the route that run beside an earlier one, the other way
  bool routeDirty = false;
  GLuint altVao = 0, altVbo = 0, altIbo = 0;
  GLsizei altCount = 0;
  bool altDirty = false;
  GLuint leadVao = 0, leadVbo = 0, leadIbo = 0;
  GLsizei leadCount = 0;
  bool leadDirty = false;
  GLuint arrowVao = 0, arrowVbo = 0, arrowIbo = 0;
  GLsizei arrowCount = 0;
  bool arrowDirty = false;
  GLuint deckVao = 0, deckVbo = 0, deckIbo = 0;
  DeckMesh deck;  // under stateMutex
  bool deckDirty = false;
  SceneMesh sceneMesh;  // under stateMutex
  bool sceneDirty = false;
  float immersive = 0;
  double routeEdgePx = 4.0;  // drawing thread only: both edges of the route's line together, in dp
  // Live traffic on the route: [0] slow (orange), [1] stopped (dark red).
  GLuint trafficVao[kLevels] = {}, trafficVbo[kLevels] = {}, trafficIbo[kLevels] = {};
  GLsizei trafficCount[kLevels] = {};
  bool trafficDirty = false;
  // The same on the other roads.
  GLuint roadsVao[kLevels] = {}, roadsVbo[kLevels] = {}, roadsIbo[kLevels] = {};
  GLsizei roadsCount[kLevels] = {};
  bool roadsDirty = false;
  std::unordered_map<TileKey, Entry, TileKeyHash> entries;
  std::unordered_map<const BuiltTile*, GlTile> gl;
  size_t glBytes = 0;  // what they take
  uint64_t frame = 0, seenVersion = 0;
  std::shared_ptr<BuiltTile> target;  // the building driven to
  bool targetLooked = false;
  std::shared_ptr<BuiltTile> mark;  // the landmark that the next turn is told by
  bool markLooked = false;
  LabelPlacer placer;
  const std::vector<ScreenLabel>* labels = nullptr;  // the placer's
  LabelOptions labelOptions;
  // A frame's lists, kept so that the next one asks for no memory.
  struct Item {
    TileKey clip;
    const BuiltTile* tile;
  };
  std::vector<std::shared_ptr<Source>> srcs;  // empty between frames: a map file taken away is let go
  CoverWork cover;
  std::vector<Item> items;
  std::vector<TileKey> missing;
  std::vector<Mat4> matrices;
  std::vector<LabelInput> labelTiles;
  Stats stats;

  // --- set from any thread, read on the GL thread
  std::mutex stateMutex;
  Theme theme = Theme::Night;
  double density = 2.625;
  double targetLat = std::nan(""), targetLon = std::nan("");
  bool targetNew = false;
  double markLat = std::nan(""), markLon = std::nan("");
  bool markNew = false;
  bool plainHigh = false;  // no trees and no windows: a phone that is getting warm
  int64_t routeGen = 0;    // a new number for each route
  std::vector<RouteVertex> routeVerts;
  std::vector<uint32_t> routeIdx;
  double routeOx = 0, routeOy = 0;
  std::vector<LatLon> routePts;    // and how far along it each is, for the chevrons
  std::vector<double> routeCum;
  std::vector<Chevron> chevrons;  // drawing thread only: the room is kept from frame to frame
  std::vector<RouteVertex> chevVerts;
  std::vector<uint32_t> chevIdx;
  std::vector<RouteVertex> altVerts;  // other routes (route preview), drawn grey underneath
  std::vector<uint32_t> altIdx;
  std::vector<RouteVertex> leadVerts;  // dots from the car to the road, and from the road to the place
  std::vector<uint32_t> leadIdx;
  double leadOx = 0, leadOy = 0;
  double altOx = 0, altOy = 0;
  std::vector<RouteVertex> arrowVerts;  // the next turn's arrow
  std::vector<uint32_t> arrowIdx;
  double arrowOx = 0, arrowOy = 0;
  std::vector<RouteVertex> trafficVerts[kLevels];
  std::vector<uint32_t> trafficIdx[kLevels];
  std::vector<RouteVertex> roadsVerts[kLevels];
  std::vector<uint32_t> roadsIdx[kLevels];
  double roadsOx = 0, roadsOy = 0;
  float buildings = 0;  // how plain buildings with a height are to be seen, 0 to 1
  double progress = 0;
  bool carVisible = false;
  double carLat = 0, carLon = 0, carHeading = 0;

  Impl() {
    const unsigned n = std::clamp(std::thread::hardware_concurrency() / 2, 2u, 3u);
    for (unsigned i = 0; i < n; ++i) workers.emplace_back([this] { loop(); });
  }
  // Everything on the GPU, by name. A name means something in its own drawing context only.
  struct Names {
    std::vector<GLuint> vaos, buffers, programs, textures;
    void remove() {
      if (!textures.empty()) glDeleteTextures(static_cast<GLsizei>(textures.size()), textures.data());
      for (const GLuint p : programs) glDeleteProgram(p);
      glDeleteVertexArrays(static_cast<GLsizei>(vaos.size()), vaos.data());
      glDeleteBuffers(static_cast<GLsizei>(buffers.size()), buffers.data());
    }
  };
  int64_t owner = 0;                           // whose drawing context the names below belong to; 0: nobody told us
  std::unordered_map<int64_t, Names> behind;   // what is still in the contexts of others, until they leave
  Names names() const;

  ~Impl() {
    {
      std::lock_guard<std::mutex> l(mutex);
      stop = true;
    }
    wake.notify_all();
    for (auto& w : workers) w.join();
    if (glReady) names().remove();
  }

  // ------------------------------------------------------------ loader
  void loop();

  std::shared_ptr<BuiltTile> resolve(const TileKey& key, const std::vector<std::shared_ptr<Source>>& srcs);

  int maxZoomAt(const std::vector<std::shared_ptr<Source>>& srcs, int z, int x, int y) const;

  // ------------------------------------------------------------ GL
  void initGl();

  static constexpr int kNet = 96;  // squares each way

  void initHills();

  // The net is laid anew only when the camera has gone some way or has zoomed. Its corners stay on the same places, so that the hills
  // do not swim.
  void netFor(const Terrain& t, const Camera& cam);

  // Those that are there, the coarser under the finer; what is missing is asked for. Where there is none the map shows as ever.
  void drawPictures(const Camera& cam, Theme th);

  void drawHills(const Terrain& t, const Camera& cam, Theme th);

  static void freeGl(GlTile& g) {
    // Emptied first: some drivers hold on to a deleted buffer's contents.
    glBindVertexArray(0);
    for (const auto* names : {g.vbo, g.ibo})
      for (int k = 0; k < 3; ++k)
        if (names[k]) {
          glBindBuffer(GL_ARRAY_BUFFER, names[k]);
          glBufferData(GL_ARRAY_BUFFER, 0, nullptr, GL_STATIC_DRAW);
        }
    glBindBuffer(GL_ARRAY_BUFFER, 0);
    glDeleteVertexArrays(3, g.vao);
    glDeleteBuffers(3, g.vbo);
    glDeleteBuffers(3, g.ibo);
    g = GlTile{};
  }

  void upload(const std::shared_ptr<BuiltTile>& t);

  static GLsizei uploadLine(GLuint vao, GLuint vbo, GLuint ibo, const std::vector<RouteVertex>& verts,
                            const std::vector<uint32_t>& idx, GLenum use = GL_STATIC_DRAW) {
    glBindVertexArray(vao);
    glBindBuffer(GL_ARRAY_BUFFER, vbo);
    glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(verts.size() * sizeof(RouteVertex)), verts.data(), use);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, sizeof(RouteVertex), nullptr);
    glEnableVertexAttribArray(1);
    glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, sizeof(RouteVertex), reinterpret_cast<void*>(2 * sizeof(float)));
    glEnableVertexAttribArray(2);
    glVertexAttribPointer(2, 1, GL_FLOAT, GL_FALSE, sizeof(RouteVertex), reinterpret_cast<void*>(4 * sizeof(float)));
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, ibo);
    glBufferData(GL_ELEMENT_ARRAY_BUFFER, static_cast<GLsizeiptr>(idx.size() * 4), idx.data(), use);
    glBindVertexArray(0);
    return static_cast<GLsizei>(idx.size());
  }

  void uploadRoutes();

  // The building driven to: looked for once, when it is near enough to see.
  void lookForTarget(const Camera& cam, const std::vector<std::shared_ptr<Source>>& srcs);

  void drawTarget(const Camera& cam, Theme th, double roadScale);

  // Buildings with a known height, close to and see-through, before the route, so that they never cover it.
  void drawBuildings(const Camera& cam, Theme th, const std::vector<const BuiltTile*>& tiles);

  // Which of a tile's buildings: those beside the next stretch of the route, or all of them without one.
  void chooseBuildings(const BuiltTile& t, GlTile& g, int64_t stretch, const std::vector<BridgeLine::Point>& way);

  // The landmark of the next turn, solid among the others.
  void lookForMark(const Camera& cam);
  void drawMark(const Camera& cam, Theme th);

  void uploadScene(int k, const SceneMesh& m);

  // The bridges on and over the next stretch of the route: looked for again every sixty metres, or when more of the map has come.
  void lookForBridges(const std::vector<const BuiltTile*>& tiles);

  void takeScene();

  // The route's own road, among the others: its kerb under all of them, its surface over those on the ground and the edges of bridges. Then the paint on the rest.
  void drawRoad(const Camera& cam, Theme th, bool kerb, float near);

  float sceneStrength();

  void useScene(const Camera& cam, int k);

  // Zebra stripes, studs and stop lines: over the route's line, which covers the whole road, and under the turn's arrow.
  void drawPaint(const Camera& cam, Theme th);

  // Lights and beacons, then the bridges over them, see-through so that the route under them is not lost.
  void drawStanding(const Camera& cam, Theme th);

  bool render(const Camera& cam);

  void drawLine(const Camera& cam, GLuint vao, GLsizei count, double ox, double oy, double prog, double fillPx,
                Rgba casing, Rgba fillC, Rgba passedCasing, Rgba passedFill, int stripes = 0, bool bare = false);  // stripes: 1 a closed road's, 2 standing traffic's

  // The colours of trouble on the roads round about: narrower than the route, which stays on top.
  void drawRoadTraffic(const Camera& cam, Theme th);

  // The road before the junction lane by lane, over the route's line: a lane is as wide as it is, but never too narrow to see its arrow.
  void drawDeck(const Camera& cam, Theme th);

  double laneStrength(const Camera& cam);

  void drawRoute(const Camera& cam, Theme th);

  // The light the route throws on the road: two soft bands. Each spot once, or every bend would shine twice.
  void drawGlow(const Camera& cam, const RouteLook& look, double ox, double oy, double prog, double fillPx);

  // Arrow heads along the route ahead, the way to go: painted on the road, so they stay where they are as the car passes over them.
  void drawChevrons(const Camera& cam, const RouteLook& look, double ox, double oy, double prog, double fillPx);

  // A haze towards the horizon: the far map fades into the sky colour, which
  // hides the low-detail far tiles and reads as distance.
  void drawHaze(const Camera& cam, Theme th);

  struct CarPart {
    GLint first;
    GLsizei count;
    bool glass;
  };
  struct CarShapes {
    std::vector<float> verts;
    std::vector<CarPart> parts[4];
  };
  // The outlines, front at y = -1, each a convex shape cut into triangles.
  static const CarShapes& carShapes() {
    static const CarShapes all = [] {
      CarShapes s;
      s.verts = {0, -1, 0.72f, 0.78f, 0, 0.38f, 0, -1, 0, 0.38f, -0.72f, 0.78f};
      s.parts[0].push_back({0, 6, false});
      auto add = [&s](int icon, bool glass, const std::vector<std::pair<float, float>>& p) {
        const GLint first = static_cast<GLint>(s.verts.size() / 2);
        for (size_t i = 1; i + 1 < p.size(); ++i)
          for (const size_t k : {size_t{0}, i, i + 1}) s.verts.insert(s.verts.end(), {p[k].first, p[k].second});
        s.parts[icon].push_back({first, static_cast<GLsizei>(3 * (p.size() - 2)), glass});
      };
      add(1, false, {{-0.36f, -1}, {0.36f, -1}, {0.5f, -0.82f}, {0.5f, 0.86f}, {0.38f, 1}, {-0.38f, 1}, {-0.5f, 0.86f}, {-0.5f, -0.82f}});
      add(1, true, {{-0.42f, -0.55f}, {0.42f, -0.55f}, {0.34f, -0.22f}, {-0.34f, -0.22f}});
      add(1, true, {{-0.34f, 0.52f}, {0.34f, 0.52f}, {0.4f, 0.74f}, {-0.4f, 0.74f}});
      add(2, false, {{-0.46f, -1}, {0.46f, -1}, {0.56f, -0.86f}, {0.56f, 1}, {-0.56f, 1}, {-0.56f, -0.86f}});
      add(2, true, {{-0.46f, -0.8f}, {0.46f, -0.8f}, {0.42f, -0.5f}, {-0.42f, -0.5f}});
      add(3, false, {{0, -1}, {0.13f, -0.8f}, {0.15f, 0.8f}, {0, 1}, {-0.15f, 0.8f}, {-0.13f, -0.8f}});
      add(3, false, {{-0.44f, -0.52f}, {0.44f, -0.52f}, {0.44f, -0.38f}, {-0.44f, -0.38f}});
      add(3, true, {{-0.2f, -0.1f}, {0.2f, -0.1f}, {0.24f, 0.35f}, {-0.24f, 0.35f}});
      return s;
    }();
    return all;
  }
  std::atomic<int> carIcon{0};

  void drawCar(const Camera& cam, Theme th);

  // The triangles of pieces that no place on the map uses any more.
  void freeUnused();

  void evict(const std::vector<TileKey>& wanted);
};

}  // namespace dm::map
