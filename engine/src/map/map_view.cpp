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

namespace dm::map {
namespace {

constexpr double kPi = 3.14159265358979323846;
constexpr double kBuildingZoom = 15.7, kBuildingReachM = 900.0;
// Slow, stopped, closed. A closed road is striped white as well, so that nobody has to tell two reds apart.
// Last, where a provider's map says something else than ours: under the others.
constexpr int kLevels = 4;
constexpr int kClosed = 2, kDiffers = 3;
constexpr int kHalo = 48;  // corners of the car's halo
constexpr double kCarDp = 21, kHaloDp = 1.75 * kCarDp;  // half its length, and the halo's radius
constexpr double kRouteUnits = 16777216.0;  // route coordinates: Mercator x 2^24, from the route's origin

// ---------------------------------------------------------------- shaders
const char* kFillVs = R"(#version 300 es
layout(location = 0) in vec2 a_pos;
uniform mat4 u_matrix;
void main() { gl_Position = u_matrix * vec4(a_pos, 0.0, 1.0); }
)";

const char* kLineVs = R"(#version 300 es
layout(location = 0) in vec2 a_pos;
layout(location = 1) in vec2 a_normal;
uniform mat4 u_matrix;
uniform float u_half;
void main() { gl_Position = u_matrix * vec4(a_pos + a_normal * u_half, 0.0, 1.0); }
)";

const char* kColorFs = R"(#version 300 es
precision mediump float;
uniform vec4 u_color;
out vec4 o_color;
void main() { o_color = u_color; }
)";

// Screen-space haze: full opacity at the top, none at u_half (fraction of height).
const char* kHazeVs = R"(#version 300 es
layout(location = 0) in vec2 a_pos;
out float v_y;
void main() {
  v_y = 1.0 - a_pos.y;  // 0 at the top of the screen
  gl_Position = vec4(a_pos.x * 2.0 - 1.0, a_pos.y * 2.0 - 1.0, 0.0, 1.0);
}
)";

const char* kHazeFs = R"(#version 300 es
precision mediump float;
uniform vec4 u_color;
uniform vec4 u_passed;  // the sky higher up
uniform float u_half;
in float v_y;
out vec4 o_color;
void main() {
  float a = 1.0 - smoothstep(0.0, u_half, v_y);
  o_color = vec4(mix(u_passed.rgb, u_color.rgb, smoothstep(0.0, 0.7 * u_half, v_y)), u_color.a * a * 0.92);
}
)";

const char* kRouteVs = R"(#version 300 es
layout(location = 0) in vec2 a_pos;
layout(location = 1) in vec2 a_normal;
layout(location = 2) in float a_dist;
uniform mat4 u_matrix;
uniform float u_half;
uniform float u_farW;  // beyond this depth the line stops getting thinner
out highp float v_dist;
void main() {
  v_dist = a_dist;
  float w = (u_matrix * vec4(a_pos, 0.0, 1.0)).w;
  gl_Position = u_matrix * vec4(a_pos + a_normal * u_half * max(1.0, w / u_farW), 0.0, 1.0);
}
)";

const char* kRouteFs = R"(#version 300 es
precision highp float;
uniform vec4 u_color;
uniform vec4 u_passed;
uniform float u_progress;
uniform highp float u_dash;  // metres from one white stripe to the next, 0: none
in highp float v_dist;
out vec4 o_color;
void main() {
  o_color = v_dist < u_progress ? u_passed : u_color;
  if (u_dash > 0.0 && v_dist >= u_progress && fract(v_dist / u_dash) > 0.55) o_color = vec4(1.0, 1.0, 1.0, u_color.a);
}
)";

// Buildings with their height: fainter the further off, and gone before they are far.
const char* kHighVs = R"(#version 300 es
layout(location = 0) in vec2 a_pos;
layout(location = 1) in vec2 a_up;  // metres above the ground, light
layout(location = 2) in vec2 a_part;  // wall, roof or tree, and metres along the wall
uniform mat4 u_matrix;
uniform highp float u_farW;
out mediump float v_light;
out mediump float v_near;
out highp vec3 v_part;  // which part, along the wall, up it
void main() {
  gl_Position = u_matrix * vec4(a_pos, a_up.x, 1.0);
  v_light = a_up.y;
  v_part = vec3(a_part, a_up.x);
  v_near = 1.0 - smoothstep(0.55 * u_farW, u_farW, gl_Position.w);
}
)";

const char* kHighFs = R"(#version 300 es
precision mediump float;
uniform vec4 u_color;
uniform vec4 u_passed;  // roofs
uniform vec4 u_tree;
uniform vec4 u_glass;  // alpha: how strong the windows are, 0 for none
in float v_light;
in float v_near;
in highp vec3 v_part;
out vec4 o_color;
void main() {
  vec3 c = v_part.x > 1.5 ? u_tree.rgb : v_part.x > 0.5 ? u_passed.rgb : u_color.rgb;
  // Where a pixel is the size of a window there are none: they would only flicker.
  highp vec2 at = v_part.yz * vec2(1.0 / 2.7, 1.0 / 2.8);
  highp float blur = max(fwidth(at.x), fwidth(at.y));
  if (u_glass.a > 0.0 && v_part.x < 0.5 && v_part.y >= 0.0) {
    highp vec2 f = fract(at);
    float e = clamp(blur, 0.02, 0.5);
    float pane = smoothstep(0.26 - e, 0.26 + e, f.x) * (1.0 - smoothstep(0.74 - e, 0.74 + e, f.x)) *
                 smoothstep(0.34 - e, 0.34 + e, f.y) * (1.0 - smoothstep(0.78 - e, 0.78 + e, f.y));
    c = mix(c, u_glass.rgb, pane * u_glass.a * (1.0 - smoothstep(0.18, 0.45, blur)));
  }
  o_color = vec4(min(c * v_light, 1.0), u_color.a * v_near);
}
)";

// Hills: how light (up to 1) or dark (down to -1) the slope is, at each corner of the net over the ground.
const char* kHillVs = R"(#version 300 es
layout(location = 0) in vec3 a_at;
uniform mat4 u_matrix;
out float v_shade;
void main() { v_shade = a_at.z; gl_Position = u_matrix * vec4(a_at.xy, 0.0, 1.0); }
)";

// u_color: how strong the light side is, then the dark one.
const char* kHillFs = R"(#version 300 es
precision mediump float;
in float v_shade;
uniform vec4 u_color;
out vec4 o_color;
void main() { o_color = v_shade > 0.0 ? vec4(1.0, 1.0, 1.0, v_shade * u_color.x) : vec4(0.0, 0.0, 0.0, -v_shade * u_color.y); }
)";

// What stands on the road: coloured shapes in metres. u_color: how light and how plain.
const char* kSceneVs = R"(#version 300 es
layout(location = 0) in vec3 a_at;
layout(location = 1) in vec4 a_color;
uniform mat4 u_matrix;
uniform highp float u_farW;
out mediump vec4 v_color;
void main() {
  gl_Position = u_matrix * vec4(a_at, 1.0);
  v_color = vec4(a_color.rgb, a_color.a * (1.0 - smoothstep(0.6 * u_farW, u_farW, gl_Position.w)));
}
)";

const char* kSceneFs = R"(#version 300 es
precision mediump float;
uniform vec4 u_color;
in vec4 v_color;
out vec4 o_color;
void main() { o_color = v_color * u_color; }
)";

// A picture of the ground on its square. u_color: how bright it is.
const char* kPictureVs = R"(#version 300 es
layout(location = 0) in vec2 a_pos;
uniform mat4 u_matrix;
out vec2 v_at;
void main() { v_at = a_pos; gl_Position = u_matrix * vec4(a_pos, 0.0, 1.0); }
)";

const char* kPictureFs = R"(#version 300 es
precision mediump float;
uniform sampler2D u_picture;
uniform vec4 u_color;
in vec2 v_at;
out vec4 o_color;
void main() { o_color = vec4(texture(u_picture, v_at).rgb * u_color.rgb, 1.0); }
)";

GLuint compile(GLenum type, const char* src) {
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

struct Program {
  GLuint id = 0;
  GLint matrix = -1, color = -1, half = -1, passed = -1, progress = -1, farW = -1, dash = -1, tree = -1, glass = -1;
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
    dash = glGetUniformLocation(id, "u_dash");
    tree = glGetUniformLocation(id, "u_tree");
    glass = glGetUniformLocation(id, "u_glass");
  }
};

void setMatrix(GLint loc, const Mat4& m) {
  float f[16];
  for (int i = 0; i < 16; ++i) f[i] = static_cast<float>(m[i]);
  glUniformMatrix4fv(loc, 1, GL_FALSE, f);
}

void setColor(GLint loc, const Rgba& c, float alpha = 1.0f) { glUniform4f(loc, c.r, c.g, c.b, c.a * alpha); }

Rgba rgb(uint32_t c) { return {((c >> 16) & 0xFF) / 255.0f, ((c >> 8) & 0xFF) / 255.0f, (c & 0xFF) / 255.0f, 1}; }

double haversine(double lat1, double lon1, double lat2, double lon2) {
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
  std::vector<BridgeLine> bridges;  // roads and railways on bridges, places in the tile (0..1)
  std::vector<std::vector<BridgeLine::Point>> middles;  // two-way roads with a line down their middle, the same
  int z = 0, x = 0, y = 0;  // the data tile drawn
};

struct GlTile {
  GLuint vao[3] = {0, 0, 0}, vbo[3] = {0, 0, 0}, ibo[3] = {0, 0, 0};
  size_t bytes = 0;
  std::shared_ptr<BuiltTile> keep;
};

struct Entry {
  std::shared_ptr<BuiltTile> tile;  // null: no map data here (draw the background)
  uint64_t lastUsed = 0;
};

struct RouteVertex {
  float x, y, nx, ny, dist;
};

// How wide the route is drawn. In dp: 5 for the whole route at once, up to 17 (wider than any road) in the driving view.
double routePx(double zoom, double density) { return std::clamp(5.0 + (zoom - 12.5) * 2.4, 5.0, 17.0) * density; }

// The roads and railways on bridges, with about how wide they are.
std::vector<BridgeLine> bridgesIn(const Tile& tile) {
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
std::vector<std::vector<BridgeLine::Point>> middlesIn(const Tile& tile) {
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

TileKey parentAt(const TileKey& k, int z) {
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

}  // namespace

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
  bool routeDirty = false;
  GLuint altVao = 0, altVbo = 0, altIbo = 0;
  GLsizei altCount = 0;
  bool altDirty = false;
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
  Names names() const {
    Names n;
    for (const auto& [p, g] : gl) {
      n.vaos.insert(n.vaos.end(), g.vao, g.vao + 3);
      n.buffers.insert(n.buffers.end(), g.vbo, g.vbo + 3);
      n.buffers.insert(n.buffers.end(), g.ibo, g.ibo + 3);
    }
    n.programs = {fill.id, line.id, route.id, haze.id, high.id, hill.id, picture.id, scene.id};
    n.vaos.insert(n.vaos.end(), sceneVao, sceneVao + 2);
    n.buffers.insert(n.buffers.end(), sceneVbo, sceneVbo + 2);
    n.buffers.insert(n.buffers.end(), sceneIbo, sceneIbo + 2);
    for (const auto& [k, p] : loaded) n.textures.push_back(p.texture);
    n.vaos.insert(n.vaos.end(), {quadVao, carVao, haloVao, chevVao, routeVao, altVao, arrowVao, deckVao, hillVao});
    n.buffers.insert(n.buffers.end(), {quadVbo, carVbo, haloVbo, chevVbo, chevIbo, routeVbo, routeIbo, altVbo, altIbo, arrowVbo, arrowIbo, deckVbo, deckIbo, hillVbo, hillIbo});
    for (int k = 0; k < kLevels; ++k) {
      n.vaos.insert(n.vaos.end(), {trafficVao[k], roadsVao[k]});
      n.buffers.insert(n.buffers.end(), {trafficVbo[k], trafficIbo[k], roadsVbo[k], roadsIbo[k]});
    }
    return n;
  }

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
  void loop() {
    for (;;) {
      TileKey key;
      std::vector<std::shared_ptr<Source>> srcs;
      uint64_t version;
      {
        std::unique_lock<std::mutex> l(mutex);
        wake.wait(l, [&] { return stop || !queue.empty(); });
        if (stop) return;
        key = queue.front();
        queue.pop_front();
        ++busy;
        srcs = sources;
        version = sourcesVersion;
      }
      std::shared_ptr<BuiltTile> built;
      try {
        built = resolve(key, srcs);
      } catch (const std::exception&) {
        built = nullptr;  // damaged tile: show the background there
      }
      {
        std::lock_guard<std::mutex> l(mutex);
        if (version == sourcesVersion) results.emplace_back(key, std::move(built));
        --busy;
      }
      idle.notify_all();
    }
  }

  std::shared_ptr<BuiltTile> resolve(const TileKey& key, const std::vector<std::shared_ptr<Source>>& srcs) {
    struct Cand {
      const Source* s;
      int z;
      bool native;  // the world outline at its own zooms
    };
    std::vector<Cand> cands;
    for (auto s = srcs.rbegin(); s != srcs.rend(); ++s) {  // highest priority first
      if (key.z < (*s)->file->minZoom() || !(*s)->covers(key.z, key.x, key.y)) continue;
      const bool native = (*s)->overview && key.z <= (*s)->file->maxZoom();
      cands.push_back({s->get(), std::min(key.z, (*s)->file->maxZoom()), native});
    }
    // Deepest data first; on a tie the higher priority source stays first.
    std::stable_sort(cands.begin(), cands.end(), [](const Cand& a, const Cand& b) {
      return a.native != b.native ? a.native : a.z > b.z;
    });
    for (const Cand& c : cands) {
      const TileKey dk = parentAt(key, c.z);
      const SourceKey sk{c.s->id, dk};
      {
        std::lock_guard<std::mutex> l(cacheMutex);
        auto it = dataCache.find(sk);
        if (it != dataCache.end()) {
          if (auto t = it->second.lock()) return t;
        }
      }
      std::string bytes;
      if (!c.s->file->tile(dk, &bytes)) continue;
      auto t = std::make_shared<BuiltTile>();
      const Tile decoded = decodeTile(std::move(bytes));
      t->geo = buildTile(decoded, dk.z);
      if (dk.z == 14) {
        std::shared_ptr<const Heights> h;
        bool guess;
        {
          std::lock_guard<std::mutex> l(mutex);
          h = heights;
          guess = guessHeights;
        }
        const double across = guess ? 40075016.7 * std::cos(Camera::latOf((dk.y + 0.5) / (1 << 14)) * kPi / 180) / (1 << 14) : 0.0;
        if (h || guess) t->high = raise(decoded, h ? h->tile(dk.x, dk.y) : std::vector<Heights::Known>{}, across);
        if (guess) t->bridges = bridgesIn(decoded), t->middles = middlesIn(decoded), addTrees(t->high, decoded, across);
      }
      t->z = dk.z;
      t->x = dk.x;
      t->y = dk.y;
      std::lock_guard<std::mutex> l(cacheMutex);
      // Another worker may have made the same one meanwhile, for a neighbour: one of them is enough.
      auto& known = dataCache[sk];
      if (auto first = known.lock(); first && first->z == t->z) return first;
      known = t;
      return t;
    }
    return nullptr;
  }

  int maxZoomAt(const std::vector<std::shared_ptr<Source>>& srcs, int z, int x, int y) const {
    int m = 0;
    for (const auto& s : srcs)
      if (s->covers(z, x, y)) m = std::max(m, s->file->maxZoom());
    return m;
  }

  // ------------------------------------------------------------ GL
  void initGl() {
    fill.build(kFillVs, kColorFs);
    line.build(kLineVs, kColorFs);
    route.build(kRouteVs, kRouteFs);
    haze.build(kHazeVs, kHazeFs);
    high.build(kHighVs, kHighFs);
    hill.build(kHillVs, kHillFs);
    picture.build(kPictureVs, kPictureFs);
    scene.build(kSceneVs, kSceneFs);
    glGenVertexArrays(2, sceneVao);
    glGenBuffers(2, sceneVbo);
    glGenBuffers(2, sceneIbo);
    sceneKerb = sceneSurface = scenePaint = sceneSolid = sceneBridges = sceneMiddles = 0;
    bridgesAtM = -1e9;
    initHills();
    const float quad[] = {0, 0, 1, 0, 0, 1, 1, 1};
    glGenVertexArrays(1, &quadVao);
    glGenBuffers(1, &quadVbo);
    glBindVertexArray(quadVao);
    glBindBuffer(GL_ARRAY_BUFFER, quadVbo);
    glBufferData(GL_ARRAY_BUFFER, sizeof quad, quad, GL_STATIC_DRAW);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 0, nullptr);
    // The car: an arrow pointing north (y = -1 is the tip), two triangles.
    // After it in the same buffer the car, the van and the motorbike.
    const std::vector<float>& car = carShapes().verts;
    glGenVertexArrays(1, &carVao);
    glGenBuffers(1, &carVbo);
    glBindVertexArray(carVao);
    glBindBuffer(GL_ARRAY_BUFFER, carVbo);
    glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(car.size() * sizeof(float)), car.data(), GL_STATIC_DRAW);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 0, nullptr);
    // The halo round it: a disc, then a ring from 0.92 to 1.
    std::vector<float> halo = {0, 0};
    for (int k = 0; k <= kHalo; ++k) halo.insert(halo.end(), {static_cast<float>(std::cos(2 * kPi * k / kHalo)), static_cast<float>(std::sin(2 * kPi * k / kHalo))});
    for (int k = 0; k <= kHalo; ++k)
      for (const double r : {1.0, 0.92}) halo.insert(halo.end(), {static_cast<float>(r * std::cos(2 * kPi * k / kHalo)), static_cast<float>(r * std::sin(2 * kPi * k / kHalo))});
    glGenVertexArrays(1, &haloVao);
    glGenBuffers(1, &haloVbo);
    glBindVertexArray(haloVao);
    glBindBuffer(GL_ARRAY_BUFFER, haloVbo);
    glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(halo.size() * sizeof(float)), halo.data(), GL_STATIC_DRAW);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 0, nullptr);
    glGenVertexArrays(1, &chevVao);
    glGenBuffers(1, &chevVbo);
    glGenBuffers(1, &chevIbo);
    glGenVertexArrays(1, &routeVao);
    glGenBuffers(1, &routeVbo);
    glGenBuffers(1, &routeIbo);
    glGenVertexArrays(1, &altVao);
    glGenBuffers(1, &altVbo);
    glGenBuffers(1, &altIbo);
    glGenVertexArrays(kLevels, trafficVao);
    glGenBuffers(kLevels, trafficVbo);
    glGenBuffers(kLevels, trafficIbo);
    glGenVertexArrays(kLevels, roadsVao);
    glGenBuffers(kLevels, roadsVbo);
    glGenBuffers(kLevels, roadsIbo);
    glGenVertexArrays(1, &arrowVao);
    glGenBuffers(1, &arrowVbo);
    glGenBuffers(1, &arrowIbo);
    glGenVertexArrays(1, &deckVao);
    glGenBuffers(1, &deckVbo);
    glGenBuffers(1, &deckIbo);
    glBindVertexArray(0);
    glReady = true;
  }

  static constexpr int kNet = 96;  // squares each way

  void initHills() {
    hillOf = nullptr;
    std::vector<uint16_t> index;
    index.reserve(static_cast<size_t>(kNet * kNet * 6));
    for (int y = 0; y < kNet; ++y)
      for (int x = 0; x < kNet; ++x) {
        const auto a = static_cast<uint16_t>(y * (kNet + 1) + x), b = static_cast<uint16_t>(a + 1), c = static_cast<uint16_t>(a + kNet + 1), d = static_cast<uint16_t>(c + 1);
        index.insert(index.end(), {a, b, c, b, d, c});
      }
    glGenVertexArrays(1, &hillVao);
    glGenBuffers(1, &hillVbo);
    glGenBuffers(1, &hillIbo);
    glBindVertexArray(hillVao);
    glBindBuffer(GL_ARRAY_BUFFER, hillVbo);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 0, nullptr);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, hillIbo);
    glBufferData(GL_ELEMENT_ARRAY_BUFFER, static_cast<GLsizeiptr>(index.size() * 2), index.data(), GL_STATIC_DRAW);
    glBindVertexArray(0);
  }

  // The net is laid anew only when the camera has gone some way or has zoomed. Its corners stay on the same places, so that the hills
  // do not swim.
  void netFor(const Terrain& t, const Camera& cam) {
    const double x = cam.cx / cam.worldSize, y = cam.cy / cam.worldSize, metres = 40'075'017.0 * std::cos(cam.lat * kPi / 180);
    const double r = std::clamp(6.0 * cam.cameraDistance / cam.worldSize, 0.5 * kNet * 200.0 / metres, 0.02);
    if (hillOf == &t && r < hillR * 1.01 && r > hillR * 0.55 && std::hypot(x - hillX, y - hillY) < hillR * 0.15) return;
    // A little more than is needed, in steps that are the same for a while.
    const double step = std::pow(2.0, std::ceil(std::log2(2.0 * r * 1.15 / kNet) * 2) / 2);
    hillOf = &t;
    hillR = step * kNet / 2 / 1.15;
    hillX = x, hillY = y;
    const double west = (std::floor(x / step) - kNet / 2) * step, north = (std::floor(y / step) - kNet / 2) * step;
    const int z = std::clamp(static_cast<int>(cam.zoom), 0, 14);
    const double tiles = std::pow(2.0, z);
    hillTile = {z, static_cast<int>(x * tiles), static_cast<int>(y * tiles)};
    constexpr int kRow = kNet + 3;  // one more on every side, for the slopes
    hillHigh.resize(static_cast<size_t>(kRow * kRow));
    for (int j = 0; j < kRow; ++j) {
      const double lat = Camera::latOf(north + (j - 1) * step);
      for (int i = 0; i < kRow; ++i) hillHigh[static_cast<size_t>(j * kRow + i)] = static_cast<float>(t.heightM({lat, Camera::lonOf(west + (i - 1) * step)}));
    }
    hillNet.clear();
    const double across = 2 * step * metres, more = std::clamp(across / 400.0, 1.0, 4.0);  // from far off slopes are averaged out: made up for
    for (int j = 1; j < kRow - 1; ++j)
      for (int i = 1; i < kRow - 1; ++i) {
        const auto h = [&](int dx, int dy) { return static_cast<double>(hillHigh[static_cast<size_t>((j + dy) * kRow + i + dx)]); };
        const double east = (h(1, 0) - h(-1, 0)) / across, south = (h(0, 1) - h(0, -1)) / across;
        const double lit = (east + south) * 0.707 * more * 5.0;
        const double edge = std::min({i - 1, j - 1, kRow - 2 - i, kRow - 2 - j}) / 6.0;  // it ends softly
        hillNet.push_back(static_cast<float>((west + (i - 1) * step) * tiles - hillTile.x));
        hillNet.push_back(static_cast<float>((north + (j - 1) * step) * tiles - hillTile.y));
        hillNet.push_back(std::isnan(lit) ? 0.0f : static_cast<float>(lit / std::sqrt(1 + lit * lit) * std::min(1.0, edge)));
      }
    glBindBuffer(GL_ARRAY_BUFFER, hillVbo);
    glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(hillNet.size() * sizeof(float)), hillNet.data(), GL_DYNAMIC_DRAW);
  }

  // Those that are there, the coarser under the finer; what is missing is asked for. Where there is none the map shows as ever.
  void drawPictures(const Camera& cam, Theme th) {
    std::vector<NewPicture> fresh;
    bool on;
    {
      std::lock_guard<std::mutex> l(pictureMutex);
      on = picturesOn;
      // A few for each frame, so that none of them is late.
      const size_t n = std::min<size_t>(picturesNew.size(), 3);
      fresh.assign(std::make_move_iterator(picturesNew.begin()), std::make_move_iterator(picturesNew.begin() + static_cast<std::ptrdiff_t>(n)));
      picturesNew.erase(picturesNew.begin(), picturesNew.begin() + static_cast<std::ptrdiff_t>(n));
    }
    if (!on) {
      for (const auto& [k, p] : loaded) glDeleteTextures(1, &p.texture);
      loaded.clear();
      return;
    }
    glActiveTexture(GL_TEXTURE0);
    for (const NewPicture& p : fresh) {
      Picture& to = loaded[p.key];
      if (!to.texture) glGenTextures(1, &to.texture);
      to.lastUsed = frame;
      glBindTexture(GL_TEXTURE_2D, to.texture);
      glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
      glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, p.width, p.height, 0, GL_RGBA, GL_UNSIGNED_BYTE, p.rgba.data());
      glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
      glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
      glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
      glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    }
    CoverOptions opt;
    opt.maxZoom = 18;
    opt.maxTiles = 48;
    opt.farLimit = 6;
    coverTiles(cam, opt, [](int, int, int) { return 18; }, pictureCover);
    // A picture is half as wide as a square of the map: four of them for each, when that is not too many.
    std::vector<TileKey> want;
    const bool finer = pictureCover.tiles.size() <= 16;
    for (const TileKey& k : pictureCover.tiles)
      if (!finer || k.z >= 18) want.push_back(k);
      else
        for (int i = 0; i < 4; ++i) want.push_back({k.z + 1, 2 * k.x + (i & 1), 2 * k.y + (i >> 1)});
    std::vector<TileKey> draw;
    std::vector<int> ask;
    for (const TileKey& k : want) {
      if (loaded.count(k)) {
        draw.push_back(k);
        continue;
      }
      ask.insert(ask.end(), {k.z, k.x, k.y});
      for (int z = k.z - 1; z >= std::max(0, k.z - 6); --z)
        if (const TileKey p = parentAt(k, z); loaded.count(p)) {
          if (std::find(draw.begin(), draw.end(), p) == draw.end()) draw.push_back(p);
          break;
        }
    }
    {
      std::lock_guard<std::mutex> l(pictureMutex);
      picturesWanted = std::move(ask);
    }
    std::sort(draw.begin(), draw.end(), [](const TileKey& a, const TileKey& b) { return a.z < b.z; });
    glDisable(GL_STENCIL_TEST);
    glUseProgram(picture.id);
    const float light = th == Theme::Day || th == Theme::Sun ? 1.0f : 0.5f;
    glUniform4f(picture.color, light, light, light, 1);
    glBindVertexArray(quadVao);
    for (const TileKey& k : draw) {
      Picture& p = loaded[k];
      p.lastUsed = frame;
      glBindTexture(GL_TEXTURE_2D, p.texture);
      setMatrix(picture.matrix, cam.tileMatrix(k.z, k.x, k.y));
      glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
    }
    glBindTexture(GL_TEXTURE_2D, 0);
    glEnable(GL_STENCIL_TEST);
    while (loaded.size() > kMostPictures) {
      auto oldest = loaded.end();
      for (auto it = loaded.begin(); it != loaded.end(); ++it)
        if (oldest == loaded.end() || it->second.lastUsed < oldest->second.lastUsed) oldest = it;
      if (oldest->second.lastUsed == frame) break;
      glDeleteTextures(1, &oldest->second.texture);
      loaded.erase(oldest);
    }
  }

  void drawHills(const Terrain& t, const Camera& cam, Theme th) {
    netFor(t, cam);
    glDisable(GL_STENCIL_TEST);
    glUseProgram(hill.id);
    setMatrix(hill.matrix, cam.tileMatrix(hillTile.z, hillTile.x, hillTile.y));
    const bool day = th == Theme::Day || th == Theme::Sun;
    // Among the streets it is only a hint: the roads come first.
    const auto much = static_cast<float>(std::clamp(1.0 - (cam.zoom - 14.0) * 0.2, 0.35, 1.0));
    glUniform4f(hill.color, (day ? 0.35f : 0.10f) * much, (day ? 0.22f : 0.38f) * much, 0, 0);
    glBindVertexArray(hillVao);
    glDrawElements(GL_TRIANGLES, kNet * kNet * 6, GL_UNSIGNED_SHORT, nullptr);
    glEnable(GL_STENCIL_TEST);
  }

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

  void upload(const std::shared_ptr<BuiltTile>& t) {
    GlTile g;
    g.keep = t;
    const TileGeometry& geo = t->geo;
    glGenVertexArrays(2, g.vao);
    glGenBuffers(2, g.vbo);
    glGenBuffers(2, g.ibo);
    glBindVertexArray(g.vao[0]);
    glBindBuffer(GL_ARRAY_BUFFER, g.vbo[0]);
    glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(geo.fill.size() * sizeof(Vec2)), geo.fill.data(), GL_STATIC_DRAW);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, sizeof(Vec2), nullptr);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, g.ibo[0]);
    glBufferData(GL_ELEMENT_ARRAY_BUFFER, static_cast<GLsizeiptr>(geo.fillIdx.size() * 4), geo.fillIdx.data(), GL_STATIC_DRAW);
    glBindVertexArray(g.vao[1]);
    glBindBuffer(GL_ARRAY_BUFFER, g.vbo[1]);
    glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(geo.line.size() * sizeof(LineVertex)), geo.line.data(), GL_STATIC_DRAW);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, sizeof(LineVertex), nullptr);
    glEnableVertexAttribArray(1);
    glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, sizeof(LineVertex), reinterpret_cast<void*>(2 * sizeof(float)));
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, g.ibo[1]);
    glBufferData(GL_ELEMENT_ARRAY_BUFFER, static_cast<GLsizeiptr>(geo.lineIdx.size() * 4), geo.lineIdx.data(), GL_STATIC_DRAW);
    t->highCount = static_cast<uint32_t>(t->high.idx.size());
    if (t->highCount) {
      glGenVertexArrays(1, &g.vao[2]);
      glGenBuffers(1, &g.vbo[2]);
      glGenBuffers(1, &g.ibo[2]);
      glBindVertexArray(g.vao[2]);
      glBindBuffer(GL_ARRAY_BUFFER, g.vbo[2]);
      glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(t->high.verts.size() * sizeof(HighVertex)), t->high.verts.data(), GL_STATIC_DRAW);
      glEnableVertexAttribArray(0);
      glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, sizeof(HighVertex), nullptr);
      glEnableVertexAttribArray(1);
      glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, sizeof(HighVertex), reinterpret_cast<void*>(2 * sizeof(float)));
      glEnableVertexAttribArray(2);
      glVertexAttribPointer(2, 2, GL_FLOAT, GL_FALSE, sizeof(HighVertex), reinterpret_cast<void*>(4 * sizeof(float)));
      glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, g.ibo[2]);
      glBufferData(GL_ELEMENT_ARRAY_BUFFER, static_cast<GLsizeiptr>(t->high.idx.size() * 4), t->high.idx.data(), GL_STATIC_DRAW);
    }
    glBindVertexArray(0);
    // The GPU has the triangles now; keep only the labels in memory. (A data
    // tile in use always has its GL buffers: they are freed together.)
    g.bytes = geo.bytes() + t->high.verts.size() * sizeof(HighVertex) + t->high.idx.size() * 4;
    t->high = HighMesh{};
    TileGeometry& mut = t->geo;
    std::vector<Vec2>().swap(mut.fill);
    std::vector<uint32_t>().swap(mut.fillIdx);
    std::vector<LineVertex>().swap(mut.line);
    std::vector<uint32_t>().swap(mut.lineIdx);
    glBytes += g.bytes;
    gl[t.get()] = std::move(g);
  }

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

  void uploadRoutes() {
    std::lock_guard<std::mutex> l(stateMutex);
    if (routeDirty) routeCount = uploadLine(routeVao, routeVbo, routeIbo, routeVerts, routeIdx);
    if (altDirty) altCount = uploadLine(altVao, altVbo, altIbo, altVerts, altIdx);
    if (arrowDirty) arrowCount = uploadLine(arrowVao, arrowVbo, arrowIbo, arrowVerts, arrowIdx);
    if (trafficDirty)
      for (int k = 0; k < kLevels; ++k) trafficCount[k] = uploadLine(trafficVao[k], trafficVbo[k], trafficIbo[k], trafficVerts[k], trafficIdx[k]);
    if (roadsDirty)
      for (int k = 0; k < kLevels; ++k) roadsCount[k] = uploadLine(roadsVao[k], roadsVbo[k], roadsIbo[k], roadsVerts[k], roadsIdx[k]);
    if (deckDirty) {
      std::vector<uint32_t> all;
      for (const auto& part : deck.idx) all.insert(all.end(), part.begin(), part.end());
      glBindVertexArray(deckVao);
      glBindBuffer(GL_ARRAY_BUFFER, deckVbo);
      glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(deck.verts.size() * sizeof(DeckVertex)), deck.verts.data(), GL_STATIC_DRAW);
      glEnableVertexAttribArray(0);
      glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, sizeof(DeckVertex), nullptr);
      glEnableVertexAttribArray(1);
      glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, sizeof(DeckVertex), reinterpret_cast<void*>(2 * sizeof(float)));
      glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, deckIbo);
      glBufferData(GL_ELEMENT_ARRAY_BUFFER, static_cast<GLsizeiptr>(all.size() * 4), all.data(), GL_STATIC_DRAW);
      glBindVertexArray(0);
    }
    routeDirty = altDirty = arrowDirty = deckDirty = trafficDirty = roadsDirty = false;
  }

  // The building driven to: looked for once, when it is near enough to see.
  void lookForTarget(const Camera& cam, const std::vector<std::shared_ptr<Source>>& srcs) {
    double lat, lon;
    {
      std::lock_guard<std::mutex> l(stateMutex);
      if (targetNew) {
        targetNew = targetLooked = false;
        target.reset();  // (its buffers go with the next eviction)
      }
      lat = targetLat;
      lon = targetLon;
    }
    if (targetLooked || std::isnan(lat) || cam.zoom < 15.5 || distanceM({cam.lat, cam.lon}, {lat, lon}) > 700.0) return;
    targetLooked = true;
    const double mx = Camera::mercX(lon) * (1 << 14), my = Camera::mercY(lat) * (1 << 14);
    const TileKey key{14, static_cast<int>(mx), static_cast<int>(my)};
    for (auto s = srcs.rbegin(); s != srcs.rend(); ++s) {
      std::string bytes;
      try {
        if ((*s)->file->maxZoom() < 14 || !(*s)->file->tile(key, &bytes)) continue;
        auto t = std::make_shared<BuiltTile>();
        t->geo = buildingAt(decodeTile(std::move(bytes)), static_cast<float>(mx - key.x), static_cast<float>(my - key.y));
        t->z = key.z;
        t->x = key.x;
        t->y = key.y;
        if (!t->geo.fillIdx.empty()) {
          target = t;
          upload(t);
        }
      } catch (const std::exception&) {
      }
      return;
    }
  }

  void drawTarget(const Camera& cam, Theme th, double roadScale) {
    if (!target || cam.zoom < 15.5) return;
    const auto it = gl.find(target.get());
    if (it == gl.end()) return;
    const Mat4 m = cam.tileMatrix(target->z, target->x, target->y);
    const Rgba c = isDay(th) ? Rgba{0.84f, 0.15f, 0.12f, 0.45f} : Rgba{1.0f, 0.42f, 0.36f, 0.45f};
    glUseProgram(fill.id);
    setMatrix(fill.matrix, m);
    setColor(fill.color, c);
    glBindVertexArray(it->second.vao[0]);
    glDrawElements(GL_TRIANGLES, static_cast<GLsizei>(target->geo.ranges[kBuilding].count), GL_UNSIGNED_INT, nullptr);
    glUseProgram(line.id);
    setMatrix(line.matrix, m);
    setColor(line.color, {c.r, c.g, c.b, 1.0f});
    glUniform1f(line.half, static_cast<float>(1.5 * roadScale / cam.tilePixels(target->z)));
    glBindVertexArray(it->second.vao[1]);
    glDrawElements(GL_TRIANGLES, static_cast<GLsizei>(target->geo.ranges[kBuildingEdge].count), GL_UNSIGNED_INT, nullptr);
  }

  // Buildings with a known height, close to and see-through, before the route, so that they never cover it.
  void drawBuildings(const Camera& cam, Theme th, const std::vector<const BuiltTile*>& tiles) {
    float strength;
    {
      std::lock_guard<std::mutex> l(stateMutex);
      strength = buildings;
    }
    if (strength <= 0.01f || cam.zoom < kBuildingZoom || cam.pitchDeg < 25) return;
    GLint depthBits = 0;
    glGetIntegerv(GL_DEPTH_BITS, &depthBits);
    if (depthBits < 16) return;
    const double cx = Camera::mercX(cam.lon) * cam.worldSize, cy = Camera::mercY(cam.lat) * cam.worldSize;
    const double carW = cam.matrix[3] * cx + cam.matrix[7] * cy + cam.matrix[15];
    const double perM = cam.worldSize / (40075016.7 * std::cos(cam.lat * kPi / 180));
    const double size = cam.tilePixels(14);
    glUseProgram(high.id);
    const bool day = isDay(th);
    const Rgba c = rgb(day ? 0xCFC6B8 : 0x2B4166);
    glUniform1f(high.farW, static_cast<float>(carW + kBuildingReachM * perM));
    const float in3d = sceneStrength();
    setColor(high.passed, rgb(day ? 0xB98672 : 0x3A3A58));
    setColor(high.tree, rgb(day ? 0x86AD78 : 0x21503F));
    setColor(high.glass, rgb(day ? 0x7F93AC : 0x8E8A6C), in3d * (day ? 0.55f : 0.38f));
    std::vector<std::pair<const GlTile*, uint32_t>> near;
    std::vector<Mat4> at;
    for (const BuiltTile* t : tiles) {
      if (t->highCount == 0) continue;
      const double dx = std::max({t->x * size - cx, 0.0, cx - (t->x + 1) * size}), dy = std::max({t->y * size - cy, 0.0, cy - (t->y + 1) * size});
      const auto g = gl.find(t);
      if (std::hypot(dx, dy) > kBuildingReachM * perM || g == gl.end()) continue;
      near.push_back({&g->second, t->highCount});
      at.push_back(multiply(cam.tileMatrix(t->z, t->x, t->y), scaleMatrix(1, 1, perM)));
    }
    if (near.empty()) return;
    // First only how near each point is, then the nearest in colour: one see-through layer, not walls upon walls.
    glDepthMask(GL_TRUE);
    glClearDepthf(1.0f);
    glClear(GL_DEPTH_BUFFER_BIT);
    glEnable(GL_DEPTH_TEST);
    glDepthFunc(GL_LEQUAL);
    for (const bool colour : {false, true}) {
      const GLboolean on = colour ? GL_TRUE : GL_FALSE;
      glColorMask(on, on, on, on);
      // Firmer in the immersive view on a plain stretch: a street, not a sketch of one. The route is drawn over them all the same.
      setColor(high.color, c, strength * ((day ? 0.55f : 0.60f) + (strength > 0.6f ? (strength - 0.6f) / 0.4f : 0.0f) * 0.25f * in3d));
      for (size_t i = 0; i < near.size(); ++i) {
        setMatrix(high.matrix, at[i]);
        glBindVertexArray(near[i].first->vao[2]);
        glDrawElements(GL_TRIANGLES, static_cast<GLsizei>(near[i].second), GL_UNSIGNED_INT, nullptr);
      }
    }
    glDisable(GL_DEPTH_TEST);
  }

  void uploadScene(int k, const SceneMesh& m) {
    std::vector<uint32_t> all;
    for (const auto* part : {&m.kerb, &m.surface, &m.paint, &m.solid, &m.bridges}) all.insert(all.end(), part->begin(), part->end());
    glBindVertexArray(sceneVao[k]);
    glBindBuffer(GL_ARRAY_BUFFER, sceneVbo[k]);
    glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(m.verts.size() * sizeof(SceneVertex)), m.verts.data(), GL_DYNAMIC_DRAW);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, sizeof(SceneVertex), nullptr);
    glEnableVertexAttribArray(1);
    glVertexAttribPointer(1, 4, GL_UNSIGNED_BYTE, GL_TRUE, sizeof(SceneVertex), reinterpret_cast<void*>(3 * sizeof(float)));
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, sceneIbo[k]);
    glBufferData(GL_ELEMENT_ARRAY_BUFFER, static_cast<GLsizeiptr>(all.size() * 4), all.data(), GL_DYNAMIC_DRAW);
    glBindVertexArray(0);
    sceneOrigin[k] = m.origin;
    if (k == 0) {
      sceneKerb = static_cast<GLsizei>(m.kerb.size());
      sceneSurface = static_cast<GLsizei>(m.surface.size());
      scenePaint = static_cast<GLsizei>(m.paint.size());
      sceneSolid = static_cast<GLsizei>(m.solid.size());
    } else {
      sceneMiddles = static_cast<GLsizei>(m.paint.size());
      sceneBridges = static_cast<GLsizei>(m.bridges.size());
    }
  }

  // The bridges on and over the next stretch of the route: looked for again every sixty metres, or when more of the map has come.
  void lookForBridges(const std::vector<const BuiltTile*>& tiles) {
    std::vector<LatLon> way;
    std::vector<double> wayAt;
    double at;
    {
      std::lock_guard<std::mutex> l(stateMutex);
      at = progress;
      if (std::fabs(at - bridgesAtM) < 60 && tiles.size() == bridgeTiles && routeDone == routePts.size()) return;
      routeDone = routePts.size();
      for (size_t i = 0; i < routePts.size() && i < routeCum.size(); ++i)
        if (routeCum[i] > at - 150 && routeCum[i] < at + 700) way.push_back(routePts[i]), wayAt.push_back(routeCum[i]);
    }
    bridgesAtM = at;
    bridgeTiles = tiles.size();
    SceneMesh m;
    if (way.size() >= 2) {
      m.origin = way.front();
      const double ox = Camera::mercX(m.origin.lon), oy = Camera::mercY(m.origin.lat), perMerc = 40075016.7 * std::cos(m.origin.lat * kPi / 180);
      std::vector<BridgeLine::Point> route;
      double x0 = 1e9, y0 = 1e9, x1 = -1e9, y1 = -1e9;
      for (const LatLon& p : way) {
        route.push_back({(Camera::mercX(p.lon) - ox) * perMerc, (Camera::mercY(p.lat) - oy) * perMerc});
        x0 = std::min(x0, route.back().x), x1 = std::max(x1, route.back().x), y0 = std::min(y0, route.back().y), y1 = std::max(y1, route.back().y);
      }
      std::vector<BridgeLine> near;
      for (const BuiltTile* t : tiles)
        for (const BridgeLine& b : t->bridges) {
          BridgeLine to;
          to.halfM = b.halfM;
          double a0 = 1e9, b0 = 1e9, a1 = -1e9, b1 = -1e9;
          for (const auto& p : b.points) {
            to.points.push_back({((t->x + p.x) / (1 << 14) - ox) * perMerc, ((t->y + p.y) / (1 << 14) - oy) * perMerc});
            a0 = std::min(a0, to.points.back().x), a1 = std::max(a1, to.points.back().x), b0 = std::min(b0, to.points.back().y), b1 = std::max(b1, to.points.back().y);
          }
          if (a1 > x0 - 10 && a0 < x1 + 10 && b1 > y0 - 10 && b0 < y1 + 10) near.push_back(std::move(to));
        }
      addBridges(m, near, route);
      // The paint of the other roads near the car.
      BridgeLine::Point here = route.front();
      for (size_t i = 0; i < way.size(); ++i)
        if (wayAt[i] <= at + 60) here = route[i];
      std::vector<std::vector<BridgeLine::Point>> roads;
      for (const BuiltTile* t : tiles)
        for (const auto& r : t->middles) {
          std::vector<BridgeLine::Point> to;
          double least = 1e9;
          for (const auto& p : r) {
            to.push_back({((t->x + p.x) / (1 << 14) - ox) * perMerc, ((t->y + p.y) / (1 << 14) - oy) * perMerc});
            least = std::min(least, std::hypot(to.back().x - here.x, to.back().y - here.y));
          }
          if (least < 280) roads.push_back(std::move(to));
        }
      addMiddles(m, roads, route, 0xFFFFFF);
    }
    uploadScene(1, m);
  }

  void takeScene() {
    SceneMesh fresh;
    {
      std::lock_guard<std::mutex> l(stateMutex);
      if (!sceneDirty) return;
      fresh = sceneMesh;
      sceneDirty = false;
    }
    uploadScene(0, fresh);
  }

  // The route's own road, among the others: its kerb under all of them, its surface over those on the ground and the edges of bridges. Then the paint on the rest.
  void drawRoad(const Camera& cam, Theme th, bool kerb, float near) {
    if (near <= 0.01f) return;
    glDisable(GL_STENCIL_TEST);
    if (const GLsizei n = kerb ? sceneKerb : sceneSurface; n > 0) {
      useScene(cam, 0);
      glUniform4f(scene.color, 1, 1, 1, near);
      glDrawElements(GL_TRIANGLES, n, GL_UNSIGNED_INT, reinterpret_cast<void*>(static_cast<uintptr_t>(kerb ? 0 : sceneKerb) * 4));
    }
    if (!kerb && sceneMiddles) {
      useScene(cam, 1);
      const Rgba p = nearLook(th).paint;
      glUniform4f(scene.color, p.r, p.g, p.b, near);
      glDrawElements(GL_TRIANGLES, sceneMiddles, GL_UNSIGNED_INT, nullptr);
    }
    glEnable(GL_STENCIL_TEST);
  }

  float sceneStrength() {
    std::lock_guard<std::mutex> l(stateMutex);
    return immersive;
  }

  void useScene(const Camera& cam, int k) {
    const double perM = cam.worldSize / (40075016.7 * std::cos(cam.lat * kPi / 180));
    Mat4 m = multiply(cam.matrix, translateMatrix(Camera::mercX(sceneOrigin[k].lon) * cam.worldSize, Camera::mercY(sceneOrigin[k].lat) * cam.worldSize, 0));
    const double cx = Camera::mercX(cam.lon) * cam.worldSize, cy = Camera::mercY(cam.lat) * cam.worldSize;
    glUseProgram(scene.id);
    setMatrix(scene.matrix, multiply(m, scaleMatrix(perM, perM, perM)));
    glUniform1f(scene.farW, static_cast<float>(cam.matrix[3] * cx + cam.matrix[7] * cy + cam.matrix[15] + 600.0 * perM));
    glBindVertexArray(sceneVao[k]);
  }

  // Zebra stripes, studs and stop lines: over the route's line, which covers the whole road, and under the turn's arrow.
  void drawPaint(const Camera& cam, Theme th) {
    const float s = sceneStrength();
    if (s <= 0.01f || !scenePaint) return;
    useScene(cam, 0);
    const float light = isDay(th) ? 1.0f : 0.72f;
    glUniform4f(scene.color, light, light, light, s * 0.95f);
    glDrawElements(GL_TRIANGLES, scenePaint, GL_UNSIGNED_INT, reinterpret_cast<void*>(static_cast<uintptr_t>(sceneKerb + sceneSurface) * 4));
  }

  // Lights and beacons, then the bridges over them, see-through so that the route under them is not lost.
  void drawStanding(const Camera& cam, Theme th) {
    const float s = sceneStrength();
    if (s <= 0.01f || (!sceneSolid && !sceneBridges)) return;
    glDepthMask(GL_TRUE);
    glClearDepthf(1.0f);
    glClear(GL_DEPTH_BUFFER_BIT);
    glEnable(GL_DEPTH_TEST);
    glDepthFunc(GL_LEQUAL);
    const float light = isDay(th) ? 1.0f : 0.62f;
    if (sceneSolid) {
      useScene(cam, 0);
      glUniform4f(scene.color, std::min(1.0f, light + 0.2f), std::min(1.0f, light + 0.2f), std::min(1.0f, light + 0.2f), s);
      glDrawElements(GL_TRIANGLES, sceneSolid, GL_UNSIGNED_INT, reinterpret_cast<void*>(static_cast<uintptr_t>(sceneKerb + sceneSurface + scenePaint) * 4));
    }
    if (sceneBridges) {
      useScene(cam, 1);
      glUniform4f(scene.color, light, light, light, s * 0.72f);
      // As the buildings: first how near each point is, then only the nearest in colour.
      for (const bool colour : {false, true}) {
        const GLboolean on = colour ? GL_TRUE : GL_FALSE;
        glColorMask(on, on, on, on);
        glDrawElements(GL_TRIANGLES, sceneBridges, GL_UNSIGNED_INT, reinterpret_cast<void*>(static_cast<uintptr_t>(sceneMiddles) * 4));
      }
    }
    glDisable(GL_DEPTH_TEST);
  }

  bool render(const Camera& cam) {
    if (!glReady) initGl();
    ++frame;
    bool drop = false;
    {
      std::lock_guard<std::mutex> l(mutex);
      srcs = sources;
      if (seenVersion != sourcesVersion) {
        // Map files changed: start again.
        entries.clear();
        drop = true;
        queue.clear();
        results.clear();
        targetLooked = target != nullptr;  // a new map may have it
        seenVersion = sourcesVersion;
      }
      for (auto& [k, t] : results) entries[k] = Entry{std::move(t), frame};
      results.clear();
    }
    if (drop) freeUnused();
    Theme th;
    {
      std::lock_guard<std::mutex> l(stateMutex);
      th = theme;
    }
    bool dirty;
    {
      std::lock_guard<std::mutex> l(stateMutex);
      dirty = routeDirty || altDirty || arrowDirty || deckDirty || trafficDirty || roadsDirty;
    }
    if (dirty) uploadRoutes();
    lookForTarget(cam, srcs);

    // Which tiles, and what to draw for each.
    CoverOptions opt;
    coverTiles(cam, opt, [&](int z, int x, int y) { return maxZoomAt(srcs, z, x, y); }, cover);
    const std::vector<TileKey>& wanted = cover.tiles;
    srcs.clear();
    items.clear();
    missing.clear();
    bool complete = true;
    int uploads = 0, fallbacks = 0;
    for (const TileKey& k : wanted) {
      auto it = entries.find(k);
      if (it == entries.end()) {
        missing.push_back(k);
        complete = false;
      } else {
        it->second.lastUsed = frame;
        if (!it->second.tile) continue;  // nothing here
        const auto& t = it->second.tile;
        if (!gl.count(t.get())) {
          if (uploads >= 32) {
            complete = false;
          } else {
            upload(t);
            ++uploads;
          }
        }
        if (gl.count(t.get())) {
          items.push_back({k, t.get()});
          continue;
        }
      }
      // Stand-in: the nearest loaded ancestor, clipped to this tile.
      for (int z = k.z - 1; z >= 0; --z) {
        auto a = entries.find(parentAt(k, z));
        if (a != entries.end() && a->second.tile && gl.count(a->second.tile.get())) {
          a->second.lastUsed = frame;
          items.push_back({k, a->second.tile.get()});
          ++fallbacks;
          break;
        }
      }
    }
    // Each missing tile's parent is asked for too, after the tiles themselves:
    // a parent that is already loaded stands in at once, so the area is not blank.
    std::vector<TileKey> requests = missing;
    if (!missing.empty()) {
      std::unordered_set<TileKey, TileKeyHash> asked(missing.begin(), missing.end());
      for (const TileKey& k : missing) {
        if (k.z <= 0) continue;
        const TileKey p = parentAt(k, k.z - 1);
        if (entries.count(p) || asked.count(p)) continue;
        asked.insert(p);
        requests.push_back(p);
      }
    }
    {
      std::lock_guard<std::mutex> l(mutex);
      queue.clear();
      for (const TileKey& k : requests) queue.push_back(k);
    }
    if (!missing.empty()) wake.notify_one();
    if (items.size() > 254) items.resize(254);

    // --- draw
    glViewport(0, 0, cam.width, cam.height);
    const Rgba bg = background(th);
    glClearColor(bg.r, bg.g, bg.b, 1);
    glClearStencil(0);
    glClear(GL_COLOR_BUFFER_BIT | GL_STENCIL_BUFFER_BIT);
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_CULL_FACE);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);

    // Each tile's square into the stencil buffer, so a tile (or an ancestor
    // standing in for it) only draws inside its own square.
    glEnable(GL_STENCIL_TEST);
    glUseProgram(fill.id);
    glColorMask(GL_FALSE, GL_FALSE, GL_FALSE, GL_FALSE);
    glStencilOp(GL_KEEP, GL_KEEP, GL_REPLACE);
    glBindVertexArray(quadVao);
    for (size_t i = 0; i < items.size(); ++i) {
      glStencilFunc(GL_ALWAYS, static_cast<GLint>(i + 1), 0xFF);
      setMatrix(fill.matrix, cam.tileMatrix(items[i].clip.z, items[i].clip.x, items[i].clip.y));
      glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
    }
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    glStencilOp(GL_KEEP, GL_KEEP, GL_KEEP);

    // Roads and other lines grow with the screen's sharpness, up to twice.
    const double roadScale = std::clamp(density * 0.6, 1.0, 2.0);
    matrices.clear();
    for (const Item& it : items) matrices.push_back(cam.tileMatrix(it.tile->z, it.tile->x, it.tile->y));

    std::shared_ptr<const Terrain> ground;
    {
      std::lock_guard<std::mutex> l(mutex);
      ground = terrain;
    }
    const auto near = static_cast<float>(sceneStrength() * MapView::nearness(cam.zoom));
    if (near > 0) takeScene();
    const double paintPerM = cam.worldSize / (40075016.7 * std::cos(cam.lat * kPi / 180)) / roadScale;
    bool pictures = true;
    for (int b = 0; b < kBucketCount; ++b) {
      if (pictures && isLineBucket(b)) {
        drawPictures(cam, th);  // over the fields and the water, under the hills' shade and the first road
        pictures = false;
      }
      if (ground && isLineBucket(b)) {
        drawHills(*ground, cam, th);  // over the fields and the water, under the first road
        ground.reset();
      }
      if (b == kFirstCasing) drawRoad(cam, th, true, near);
      if (b == kFirstBridge) drawRoad(cam, th, false, near);
      const Paint p = nearPaint(static_cast<Bucket>(b), th, paint(static_cast<Bucket>(b), th, cam.zoom), near, paintPerM);
      if (!p.visible) continue;
      const bool isLine = isLineBucket(b);
      const Program& prog = isLine ? line : fill;
      glUseProgram(prog.id);
      setColor(prog.color, p.color);
      for (size_t i = 0; i < items.size(); ++i) {
        const BuiltTile* t = items[i].tile;
        const TileGeometry::Range r = t->geo.ranges[b];
        if (!r.count) continue;
        const GlTile& g = gl[t];
        glStencilFunc(GL_EQUAL, static_cast<GLint>(i + 1), 0xFF);
        setMatrix(prog.matrix, matrices[i]);
        if (isLine) glUniform1f(prog.half, static_cast<float>(0.5 * p.widthPx * roadScale / cam.tilePixels(t->z)));
        glBindVertexArray(g.vao[isLine ? 1 : 0]);
        glDrawElements(GL_TRIANGLES, static_cast<GLsizei>(r.count), GL_UNSIGNED_INT,
                       reinterpret_cast<void*>(static_cast<uintptr_t>(r.first) * 4));
      }
    }
    glDisable(GL_STENCIL_TEST);

    {
      std::vector<const BuiltTile*> tiles;
      for (const Item& it : items)
        if (it.tile->z == 14 && std::find(tiles.begin(), tiles.end(), it.tile) == tiles.end()) tiles.push_back(it.tile);
      drawBuildings(cam, th, tiles);
      if (sceneStrength() > 0.01f) lookForBridges(tiles);
    }
    drawTarget(cam, th, roadScale);
    drawRoadTraffic(cam, th);
    drawRoute(cam, th);
    drawStanding(cam, th);
    drawHaze(cam, th);
    drawCar(cam, th);
    glBindVertexArray(0);

    // Labels from the tiles drawn (each data tile once).
    labelTiles.clear();
    for (const Item& it : items)
      if (std::none_of(labelTiles.begin(), labelTiles.end(), [&](const LabelInput& l) { return l.tile == &it.tile->geo; }))
        labelTiles.push_back({&it.tile->geo, it.tile->z, it.tile->x, it.tile->y});
    labels = &placer.place(cam, labelTiles, labelOptions);

    evict(wanted);
    stats.tilesWanted = static_cast<int>(wanted.size());
    stats.tilesDrawn = static_cast<int>(items.size());
    stats.tilesFallback = fallbacks;
    stats.cached = static_cast<int>(entries.size());
    return complete;
  }

  void drawLine(const Camera& cam, GLuint vao, GLsizei count, double ox, double oy, double prog, double fillPx,
                Rgba casing, Rgba fillC, Rgba passedCasing, Rgba passedFill, bool dashed = false, bool bare = false) {
    Mat4 m = multiply(cam.matrix, translateMatrix(ox * cam.worldSize, oy * cam.worldSize, 0));
    m = multiply(m, scaleMatrix(cam.worldSize / kRouteUnits, cam.worldSize / kRouteUnits, 1));
    const double unitsPerPx = kRouteUnits / cam.worldSize;
    glUseProgram(route.id);
    setMatrix(route.matrix, m);
    glUniform1f(route.progress, static_cast<float>(prog));
    // The depth at the car; the line keeps at least 45% of its width beyond it.
    const double cx = Camera::mercX(cam.lon) * cam.worldSize, cy = Camera::mercY(cam.lat) * cam.worldSize;
    const double carW = cam.matrix[3] * cx + cam.matrix[7] * cy + cam.matrix[15];
    glUniform1f(route.farW, static_cast<float>(std::max(carW, 1e-6) / 0.45));
    glBindVertexArray(vao);
    // Casing (not when bare), then the line.
    glUniform1f(route.dash, 0.0f);
    setColor(route.color, casing);
    setColor(route.passed, passedCasing);
    glUniform1f(route.half, static_cast<float>(0.5 * (fillPx + (vao == arrowVao ? 5.0 : std::find(std::begin(roadsVao), std::end(roadsVao), vao) != std::end(roadsVao) ? 2.0 : routeEdgePx) * density) * unitsPerPx));
    if (!bare) glDrawElements(GL_TRIANGLES, count, GL_UNSIGNED_INT, nullptr);
    setColor(route.color, fillC);
    setColor(route.passed, passedFill);
    glUniform1f(route.half, static_cast<float>(0.5 * fillPx * unitsPerPx));
    // Stripes about twice as long as the line is wide, whatever the zoom.
    if (dashed) glUniform1f(route.dash, static_cast<float>(std::max(2.0, 2.6 * fillPx * 40075016.7 * std::cos(cam.lat * kPi / 180) / cam.worldSize)));
    glDrawElements(GL_TRIANGLES, count, GL_UNSIGNED_INT, nullptr);
  }

  // The colours of trouble on the roads round about: narrower than the route, which stays on top.
  void drawRoadTraffic(const Camera& cam, Theme th) {
    if (cam.zoom < 11.0) return;
    double ox, oy;
    {
      std::lock_guard<std::mutex> l(stateMutex);
      ox = roadsOx;
      oy = roadsOy;
    }
    const double px = std::clamp(3.0 + (cam.zoom - 13.0) * 1.6, 2.5, 9.0) * density;
    // An edge, so a slow motorway stands out from an ordinary one.
    const RouteLook look = routeLook(th);
    const Rgba edge = look.roadEdge;
    for (int k = 0; k < kLevels; ++k) {
      if (!roadsCount[k]) continue;
      const Rgba c = k == 0 ? look.slow : look.stopped;
      drawLine(cam, roadsVao[k], roadsCount[k], ox, oy, -1, px, edge, c, edge, c, k == kClosed);
    }
  }

  // The road before the junction lane by lane, over the route's line: a lane is as wide as it is, but never too narrow to see its arrow.
  void drawDeck(const Camera& cam, Theme th) {
    const bool day = isDay(th);
    const RouteLook look = routeLook(th);
    std::lock_guard<std::mutex> l(stateMutex);
    const float alpha = static_cast<float>(std::clamp((cam.zoom - kDeckZoom) / 0.5, 0.0, 1.0)) * (1.0f - immersive);
    if (deck.verts.empty() || alpha <= 0) return;
    const double perM = cam.worldSize / (40075016.7 * std::cos(deck.origin.lat * kPi / 180));
    Mat4 m = multiply(cam.matrix, translateMatrix(Camera::mercX(deck.origin.lon) * cam.worldSize, Camera::mercY(deck.origin.lat) * cam.worldSize, 0));
    m = multiply(m, scaleMatrix(perM, perM, 1));
    glUseProgram(line.id);
    setMatrix(line.matrix, m);
    glUniform1f(line.half, static_cast<float>(std::max(3.4, 13.0 * density / perM)));
    glBindVertexArray(deckVao);
    const Rgba colours[DeckMesh::kParts] = {look.laneRoad, look.lane, rgb(day ? 0xFFFFFF : 0xB9C6DA), rgb(day ? 0xE4EAF2 : 0x8595B5), look.laneInk};
    size_t first = 0;
    for (int k = 0; k < DeckMesh::kParts; ++k) {
      setColor(line.color, colours[k], alpha);
      glDrawElements(GL_TRIANGLES, static_cast<GLsizei>(deck.idx[k].size()), GL_UNSIGNED_INT, reinterpret_cast<void*>(first * 4));
      first += deck.idx[k].size();
    }
  }

  void drawRoute(const Camera& cam, Theme th) {
    double ox, oy, ax, ay, tx, ty, prog;
    {
      std::lock_guard<std::mutex> l(stateMutex);
      ox = routeOx;
      oy = routeOy;
      ax = altOx;
      ay = altOy;
      tx = arrowOx;
      ty = arrowOy;
      prog = progress;
    }
    // Close up in the immersive view it is as wide as the lane it runs in, or a little less.
    const double near = sceneStrength() * MapView::nearness(cam.zoom), perM = cam.worldSize / (40075016.7 * std::cos(cam.lat * kPi / 180));
    const double fillPx = routePx(cam.zoom, density) * (1 - near) + std::max(9.0 * density, 2.7 * perM) * near;
    routeEdgePx = 4.0 - 2.6 * near;
    const RouteLook look = routeLook(th);
    if (altCount) drawLine(cam, altVao, altCount, ax, ay, 0, fillPx * 0.85, look.otherEdge, look.other, look.otherEdge, look.other);
    if (routeCount) {
      drawGlow(cam, look, ox, oy, prog, fillPx);
      drawLine(cam, routeVao, routeCount, ox, oy, prog, fillPx, look.edge, look.line, look.passedEdge, look.passed);
      drawChevrons(cam, look, ox, oy, prog, fillPx);
    }
    // Traffic: the route's own line, recoloured where slow; the part driven stays grey.
    for (int n = 0; n < kLevels; ++n) {
      const int k = (n + kDiffers) % kLevels;
      if (!trafficCount[k] || !routeCount) continue;
      drawLine(cam, trafficVao[k], trafficCount[k], ox, oy, prog, fillPx, look.troubleEdge, k == kDiffers ? rgb(isDay(th) ? 0x7C3AED : 0xA78BFA) : k == 0 ? look.slow : look.stopped,
               look.passedEdge, look.passed, k == kClosed);
    }
    drawPaint(cam, th);
    drawDeck(cam, th);
    if (arrowCount) {
      // White with a near-black navy edge, on top of the route: clear on white roads too.
      const Rgba edge = rgb(0x0B1B33), white = rgb(0xFFFFFF);
      drawLine(cam, arrowVao, arrowCount, tx, ty, -1, fillPx * 0.9, edge, white, edge, white);
    }
  }

  // The light the route throws on the road: two soft bands. Each spot once, or every bend would shine twice.
  void drawGlow(const Camera& cam, const RouteLook& look, double ox, double oy, double prog, double fillPx) {
    if (look.glow.a <= 0) return;
    const Rgba none{0, 0, 0, 0};
    glEnable(GL_STENCIL_TEST);
    glStencilFunc(GL_NOTEQUAL, 255, 0xFF);  // (tiles use up to 254)
    glStencilOp(GL_KEEP, GL_KEEP, GL_REPLACE);
    // From the edge of the car's halo on: it would show there as a square.
    prog += kHaloDp * density * 40075016.7 * std::cos(cam.lat * kPi / 180) / cam.worldSize;
    Rgba c = look.glow;
    for (const double w : {1.9, 2.7}) {
      drawLine(cam, routeVao, routeCount, ox, oy, prog, fillPx * w, none, c, none, none, false, true);
      c.a *= 0.45f;
    }
    glStencilOp(GL_KEEP, GL_KEEP, GL_KEEP);
    glDisable(GL_STENCIL_TEST);
  }

  // Arrow heads along the route ahead, the way to go: painted on the road, so they stay where they are as the car passes over them.
  void drawChevrons(const Camera& cam, const RouteLook& look, double ox, double oy, double prog, double fillPx) {
    if (look.chevron.a <= 0 || cam.zoom < 14.5) return;
    // A power of two times 6 metres apart, so that zooming out takes every other one away and moves none. Those fade before they go.
    const double mPerPx = 40075016.7 * std::cos(cam.lat * kPi / 180) / cam.worldSize;
    const double want = std::max(3.4 * fillPx * mPerPx, 3.01), step = 6.0 * std::exp2(std::ceil(std::log2(want / 6.0)));
    const float fade = static_cast<float>(std::clamp((step - want) / (0.25 * step), 0.0, 1.0));
    {
      std::lock_guard<std::mutex> l(stateMutex);
      chevronsAhead(routePts, routeCum, prog + 30.0 * density * mPerPx, 48, step, chevrons);
    }
    for (const bool odd : {false, true}) {
      std::vector<RouteVertex>& verts = chevVerts;
      std::vector<uint32_t>& idx = chevIdx;
      verts.clear();
      idx.clear();
      for (const Chevron& c : chevrons) {
        if ((std::llround(c.alongM / step) % 2 != 0) != odd) continue;
        const float x = static_cast<float>((Camera::mercX(c.at.lon) - ox) * kRouteUnits), y = static_cast<float>((Camera::mercY(c.at.lat) - oy) * kRouteUnits);
        const float dx = static_cast<float>(std::sin(c.bearingDeg * kPi / 180)), dy = static_cast<float>(-std::cos(c.bearingDeg * kPi / 180));
        const uint32_t v = static_cast<uint32_t>(verts.size());
        // Across and ahead, in half widths of the line: a pointed band.
        for (const auto& [a, f] : {std::pair{-0.7f, -0.2f}, {-0.7f, -0.68f}, {0.0f, 0.52f}, {0.0f, 0.04f}, {0.7f, -0.2f}, {0.7f, -0.68f}})
          verts.push_back({x, y, -dy * a + dx * f, dx * a + dy * f, static_cast<float>(c.alongM)});
        idx.insert(idx.end(), {v, v + 1, v + 2, v + 1, v + 3, v + 2, v + 2, v + 3, v + 4, v + 3, v + 5, v + 4});
      }
      Rgba c = look.chevron;
      if (odd) c.a *= fade;
      if (idx.empty() || c.a <= 0) continue;
      const Rgba none{0, 0, 0, 0};
      drawLine(cam, chevVao, uploadLine(chevVao, chevVbo, chevIbo, verts, idx, GL_STREAM_DRAW), ox, oy, prog, fillPx, none, c, none, none, false, true);
    }
  }

  // A haze towards the horizon: the far map fades into the sky colour, which
  // hides the low-detail far tiles and reads as distance.
  void drawHaze(const Camera& cam, Theme th) {
    if (cam.pitchDeg < 20) return;
    double sx, horizonY = 0;
    // Where a point far ahead lands on screen: the haze ends just below it.
    const double far = cam.cameraDistance * 6;
    const double fx = cam.cx - cam.eyeX, fy = cam.cy - cam.eyeY, fl = std::max(std::hypot(fx, fy), 1e-9);
    if (!cam.project(cam.cx + fx / fl * far, cam.cy + fy / fl * far, &sx, &horizonY)) return;
    const float bottom = static_cast<float>(std::clamp(horizonY / cam.height + 0.18, 0.12, 0.45));
    const Rgba sky = routeLook(th).haze;
    glUseProgram(haze.id);
    glUniform4f(haze.color, sky.r, sky.g, sky.b, 1);
    // Over it a sky, in the immersive view: a horizon says at once which way is on.
    const float in3d = th == Theme::Black ? 0.0f : sceneStrength();
    const Rgba up = rgb(isDay(th) ? 0x9CC3EA : 0x0A1330);
    glUniform4f(haze.passed, sky.r + (up.r - sky.r) * in3d, sky.g + (up.g - sky.g) * in3d, sky.b + (up.b - sky.b) * in3d, 1);
    glUniform1f(haze.half, bottom);
    glBindVertexArray(quadVao);
    glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
  }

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

  void drawCar(const Camera& cam, Theme th) {
    double lat, lon, heading;
    {
      std::lock_guard<std::mutex> l(stateMutex);
      if (!carVisible) return;
      lat = carLat;
      lon = carLon;
      heading = carHeading;
    }
    const double wx = Camera::mercX(lon) * cam.worldSize, wy = Camera::mercY(lat) * cam.worldSize;
    Mat4 m = multiply(cam.matrix, translateMatrix(wx, wy, 0));
    m = multiply(m, rotateZMatrix(heading * kPi / 180));
    const double size = kCarDp * density;  // half the arrow's length
    glUseProgram(fill.id);
    // A cyan halo on the ground round it, to find the car at a glance.
    glBindVertexArray(haloVao);
    setMatrix(fill.matrix, multiply(m, scaleMatrix(kHaloDp * density, kHaloDp * density, 1)));
    setColor(fill.color, isDay(th) ? rgb(0x06B6D4) : rgb(0x22D3EE), isDay(th) ? 0.20f : 0.24f);
    glDrawArrays(GL_TRIANGLE_FAN, 0, kHalo + 2);
    setColor(fill.color, isDay(th) ? rgb(0x0891B2) : rgb(0x22D3EE), 0.75f);
    glDrawArrays(GL_TRIANGLE_STRIP, kHalo + 2, 2 * (kHalo + 1));
    glBindVertexArray(carVao);
    // Outline, then the arrow, or the vehicle with its glass.
    const auto& parts = carShapes().parts[static_cast<size_t>(std::clamp(carIcon.load(), 0, 3))];
    const double grow = carIcon.load() == 0 ? 1.0 : 1.2;
    setMatrix(fill.matrix, multiply(m, scaleMatrix(size * grow * 1.28, size * grow * (carIcon.load() == 0 ? 1.28 : 1.14), 1)));
    setColor(fill.color, rgb(0xFFFFFF));
    for (const CarPart& p : parts)
      if (!p.glass) glDrawArrays(GL_TRIANGLES, p.first, p.count);
    setMatrix(fill.matrix, multiply(m, scaleMatrix(size * grow, size * grow, 1)));
    for (const CarPart& p : parts) {
      setColor(fill.color, p.glass ? rgb(0x93C5FD) : rgb(0x0B1B45));  // near-black sapphire: stands out on the route, cobalt or cyan
      glDrawArrays(GL_TRIANGLES, p.first, p.count);
    }
  }

  // The triangles of pieces that no place on the map uses any more.
  void freeUnused() {
    std::lock_guard<std::mutex> l(cacheMutex);
    for (auto it = gl.begin(); it != gl.end();) {
      if (it->second.keep.use_count() == 1) {
        glBytes -= std::min(glBytes, it->second.bytes);
        freeGl(it->second);
        it = gl.erase(it);
      } else {
        ++it;
      }
    }
    for (auto it = dataCache.begin(); it != dataCache.end();) {
      if (it->second.expired()) it = dataCache.erase(it);
      else ++it;
    }
  }

  void evict(const std::vector<TileKey>& wanted) {
    // By number, and by what they take: a piece of a city centre is 4 MB, one of the moors next to nothing.
    const size_t limit = 400;
    constexpr size_t kMostBytes = 96'000'000;
    if (entries.size() <= limit && glBytes <= kMostBytes) return;
    if (glBytes > kMostBytes) freeUnused();
    if (entries.size() <= limit && glBytes <= kMostBytes) return;
    std::unordered_set<TileKey, TileKeyHash> keep(wanted.begin(), wanted.end());
    std::vector<std::pair<uint64_t, TileKey>> old;
    for (const auto& [k, e] : entries)
      if (!keep.count(k)) old.emplace_back(e.lastUsed, k);
    std::sort(old.begin(), old.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
    size_t bytes = glBytes;
    for (const auto& [used, key] : old) {
      if (entries.size() <= limit * 3 / 4 && bytes <= kMostBytes * 3 / 4) break;
      const auto it = entries.find(key);
      // Held by nobody but this place and its own triangles: they go with it.
      if (it->second.tile && it->second.tile.use_count() == 2)
        if (const auto g = gl.find(it->second.tile.get()); g != gl.end()) bytes -= std::min(bytes, g->second.bytes);
      entries.erase(it);
    }
    freeUnused();
  }
};

MapView::MapView() : d_(std::make_unique<Impl>()) {}
MapView::~MapView() = default;

namespace {
std::shared_ptr<Source> makeSource(std::shared_ptr<PmTiles> f, int id) {
  auto s = std::make_shared<Source>();
  s->file = std::move(f);
  s->id = id;
  s->overview = s->file->metadata().find("\"id\":\"earth\"") != std::string::npos;
  s->mx0 = Camera::mercX(s->file->bounds(0));
  s->mx1 = Camera::mercX(s->file->bounds(2));
  s->my0 = Camera::mercY(s->file->bounds(3));
  s->my1 = Camera::mercY(s->file->bounds(1));
  return s;
}
}  // namespace

void MapView::addSource(const std::string& path) {
  std::shared_ptr<PmTiles> f = PmTiles::open(path);
  std::lock_guard<std::mutex> l(d_->mutex);
  d_->sources.push_back(makeSource(std::move(f), d_->nextSourceId++));
  ++d_->sourcesVersion;
}

void MapView::addSourceFd(int fd, int64_t offset, int64_t length) {
  std::shared_ptr<PmTiles> f = PmTiles::openFd(fd, offset, length);
  std::lock_guard<std::mutex> l(d_->mutex);
  d_->sources.push_back(makeSource(std::move(f), d_->nextSourceId++));
  ++d_->sourcesVersion;
}

void MapView::clearSources() {
  std::lock_guard<std::mutex> l(d_->mutex);
  d_->sources.clear();
  ++d_->sourcesVersion;
}

int MapView::dataZoomAt(double lat, double lon) const {
  const double mx = Camera::mercX(lon), my = Camera::mercY(lat);
  std::lock_guard<std::mutex> l(d_->mutex);
  int z = 0;
  for (const auto& s : d_->sources)
    if (mx >= s->mx0 && mx <= s->mx1 && my >= s->my0 && my <= s->my1) z = std::max(z, s->file->maxZoom());
  return z;
}

void MapView::setDensity(float density) {
  std::lock_guard<std::mutex> l(d_->stateMutex);
  d_->density = std::clamp(static_cast<double>(density), 0.75, 5.0);
}

void MapView::setHeights(const std::string& path) {
  const auto h = Heights::open(path);
  std::scoped_lock l(d_->mutex, d_->cacheMutex);
  if (!h && !d_->heights) return;
  d_->heights = h;
  d_->dataCache.clear();
  ++d_->sourcesVersion;  // the tiles are built again
}

double MapView::nearness(double zoom) {
  const double f = std::clamp((zoom - 16.3) / 1.0, 0.0, 1.0);
  return f * f * (3 - 2 * f);
}

double MapView::routePx(double zoom, double density) { return dm::map::routePx(zoom, density); }

void MapView::setGuessHeights(bool on) {
  std::scoped_lock l(d_->mutex, d_->cacheMutex);
  if (d_->guessHeights == on) return;
  d_->guessHeights = on;
  d_->dataCache.clear();
  ++d_->sourcesVersion;
}

void MapView::setImmersive(float strength) {
  std::lock_guard<std::mutex> l(d_->stateMutex);
  d_->immersive = std::clamp(strength, 0.0f, 1.0f);
}

void MapView::setScene(SceneMesh mesh) {
  std::lock_guard<std::mutex> l(d_->stateMutex);
  d_->sceneMesh = std::move(mesh);
  d_->sceneDirty = true;
}

void MapView::setTerrain(const std::string& path) {
  const auto t = Terrain::open(path);
  std::lock_guard<std::mutex> l(d_->mutex);
  if (t || d_->terrain) d_->terrain = t;
}

void MapView::setCarIcon(int icon) { d_->carIcon = icon; }

void MapView::setBuildings(float strength) {
  std::lock_guard<std::mutex> l(d_->stateMutex);
  d_->buildings = strength;
}

void MapView::setTarget(double lat, double lon) {
  std::lock_guard<std::mutex> l(d_->stateMutex);
  if (lat == d_->targetLat && lon == d_->targetLon) return;
  d_->targetLat = lat;
  d_->targetLon = lon;
  d_->targetNew = true;
}

void MapView::setTheme(Theme t) {
  std::lock_guard<std::mutex> l(d_->stateMutex);
  d_->theme = t;
}

namespace {
// A route as quads in route units from (ox, oy), appended to verts/idx.
// Pieces end exactly at the points; every bend and both ends get a round fan
// (normals round a unit circle), so the line is smooth at any angle instead
// of the jagged square corners that overlapping square ends leave at tight bends.
void buildRouteLine(const std::vector<LatLon>& pts, double ox, double oy, std::vector<RouteVertex>& verts,
                    std::vector<uint32_t>& idx, double startDist = 0, float left = 0, const std::vector<double>* cum = nullptr) {
  constexpr int kFan = 12;
  // `left`: how many half widths to move the line to its left (y runs down the map).
  auto fan = [&](float x, float y, float d, float tx, float ty) {
    const float sx = ty * left, sy = -tx * left;
    const uint32_t c = static_cast<uint32_t>(verts.size());
    verts.push_back({x, y, sx, sy, d});
    for (int k = 0; k < kFan; ++k) {
      const float a = static_cast<float>(2 * kPi * k / kFan);
      verts.push_back({x, y, std::cos(a) + sx, std::sin(a) + sy, d});
    }
    for (int k = 0; k < kFan; ++k)
      idx.insert(idx.end(), {c, c + 1 + static_cast<uint32_t>(k), c + 1 + static_cast<uint32_t>((k + 1) % kFan)});
  };
  double dist = startDist;
  float lastTx = 0, lastTy = 0;
  bool any = false;
  for (size_t i = 0; i + 1 < pts.size(); ++i) {
    const float ax = static_cast<float>((Camera::mercX(pts[i].lon) - ox) * kRouteUnits);
    const float ay = static_cast<float>((Camera::mercY(pts[i].lat) - oy) * kRouteUnits);
    const float bx = static_cast<float>((Camera::mercX(pts[i + 1].lon) - ox) * kRouteUnits);
    const float by = static_cast<float>((Camera::mercY(pts[i + 1].lat) - oy) * kRouteUnits);
    const double seg = haversine(pts[i].lat, pts[i].lon, pts[i + 1].lat, pts[i + 1].lon);
    const float dx = bx - ax, dy = by - ay, l = std::hypot(dx, dy);
    if (l <= 0) continue;
    const float tx = dx / l, ty = dy / l, nx = -ty, ny = tx;
    const float d0 = static_cast<float>(cum ? (*cum)[i] : dist), d1 = static_cast<float>(cum ? (*cum)[i + 1] : dist + seg);
    // A round join where the line bends more than a few degrees (and a round start).
    if (!any || lastTx * tx + lastTy * ty < 0.9986f) fan(ax, ay, d0, tx, ty);
    const uint32_t v = static_cast<uint32_t>(verts.size());
    const float sx = ty * left, sy = -tx * left;
    verts.push_back({ax, ay, nx + sx, ny + sy, d0});
    verts.push_back({ax, ay, -nx + sx, -ny + sy, d0});
    verts.push_back({bx, by, nx + sx, ny + sy, d1});
    verts.push_back({bx, by, -nx + sx, -ny + sy, d1});
    idx.insert(idx.end(), {v, v + 1, v + 2, v + 1, v + 3, v + 2});
    dist += seg;
    lastTx = tx;
    lastTy = ty;
    any = true;
  }
  if (any) {
    const auto& b = pts.back();
    fan(static_cast<float>((Camera::mercX(b.lon) - ox) * kRouteUnits),
        static_cast<float>((Camera::mercY(b.lat) - oy) * kRouteUnits), static_cast<float>(cum ? cum->back() : dist), lastTx, lastTy);
  }
}
}  // namespace

void MapView::setRoute(const std::vector<LatLon>& pts, std::vector<double> cum) {
  std::vector<RouteVertex> verts;
  std::vector<uint32_t> idx;
  double ox = 0, oy = 0;
  if (pts.size() >= 2) {
    ox = Camera::mercX(pts[0].lon);
    oy = Camera::mercY(pts[0].lat);
    if (cum.size() != pts.size()) {
      cum.assign(pts.size(), 0.0);
      for (size_t i = 1; i < pts.size(); ++i) cum[i] = cum[i - 1] + distanceM(pts[i - 1], pts[i]);
    }
    buildRouteLine(pts, ox, oy, verts, idx, 0, 0, &cum);
  }
  cum.resize(pts.size());
  std::lock_guard<std::mutex> l(d_->stateMutex);
  d_->routeVerts = std::move(verts);
  d_->routeIdx = std::move(idx);
  d_->routeOx = ox;
  d_->routeOy = oy;
  d_->routePts = pts;
  d_->routeDone = static_cast<size_t>(-1);  // its bridges are not known yet
  d_->routeCum = std::move(cum);
  d_->progress = 0;
  d_->routeDirty = true;
  // Traffic belonged to the old route.
  for (auto& v : d_->trafficVerts) v.clear();
  for (auto& v : d_->trafficIdx) v.clear();
  d_->trafficDirty = true;
}

void MapView::setAlternatives(const std::vector<std::vector<LatLon>>& routes) {
  std::vector<RouteVertex> verts;
  std::vector<uint32_t> idx;
  double ox = 0, oy = 0;
  for (const auto& r : routes) {
    if (r.size() < 2) continue;
    if (verts.empty()) {
      ox = Camera::mercX(r[0].lon);
      oy = Camera::mercY(r[0].lat);
    }
    buildRouteLine(r, ox, oy, verts, idx);
  }
  std::lock_guard<std::mutex> l(d_->stateMutex);
  d_->altVerts = std::move(verts);
  d_->altIdx = std::move(idx);
  d_->altOx = ox;
  d_->altOy = oy;
  d_->altDirty = true;
}

void MapView::setTurnArrow(const std::vector<LatLon>& pts) {
  std::vector<RouteVertex> verts;
  std::vector<uint32_t> idx;
  double ox = 0, oy = 0;
  if (pts.size() >= 2) {
    ox = Camera::mercX(pts[0].lon);
    oy = Camera::mercY(pts[0].lat);
    buildRouteLine(pts, ox, oy, verts, idx);
    // The head: a triangle at the end. Its corners are the end point moved by
    // "normals" bigger than 1, so it scales with the line width like the line.
    const auto& a = pts[pts.size() - 2];
    const auto& b = pts.back();
    const float bx = static_cast<float>((Camera::mercX(b.lon) - ox) * kRouteUnits);
    const float by = static_cast<float>((Camera::mercY(b.lat) - oy) * kRouteUnits);
    float dx = static_cast<float>((Camera::mercX(b.lon) - Camera::mercX(a.lon)) * kRouteUnits);
    float dy = static_cast<float>((Camera::mercY(b.lat) - Camera::mercY(a.lat)) * kRouteUnits);
    const float l = std::hypot(dx, dy);
    if (l > 0) {
      dx /= l;
      dy /= l;
      const float nx = -dy, ny = dx;
      const uint32_t v = static_cast<uint32_t>(verts.size());
      // Its base sits a little back, so the edge goes all the way round it.
      verts.push_back({bx, by, nx * 2.3f - dx * 0.8f, ny * 2.3f - dy * 0.8f, 0});
      verts.push_back({bx, by, -nx * 2.3f - dx * 0.8f, -ny * 2.3f - dy * 0.8f, 0});
      verts.push_back({bx, by, dx * 2.6f, dy * 2.6f, 0});
      idx.insert(idx.end(), {v, v + 1, v + 2});
    }
  }
  std::lock_guard<std::mutex> l(d_->stateMutex);
  d_->arrowVerts = std::move(verts);
  d_->arrowIdx = std::move(idx);
  d_->arrowOx = ox;
  d_->arrowOy = oy;
  d_->arrowDirty = true;
}

void MapView::setLaneDeck(const DeckMesh& deck) {
  std::lock_guard<std::mutex> l(d_->stateMutex);
  d_->deck = deck;
  d_->deckDirty = true;
}

void MapView::setTraffic(const std::vector<TrafficLine>& lines) {
  std::vector<RouteVertex> verts[kLevels];
  std::vector<uint32_t> idx[kLevels];
  double ox, oy;
  {
    std::lock_guard<std::mutex> l(d_->stateMutex);
    ox = d_->routeOx;
    oy = d_->routeOy;
  }
  for (const auto& t : lines) {
    const int k = std::clamp(t.level, 1, kLevels) - 1;
    // Same origin as the route, so it lines up exactly and greys out as it is driven.
    buildRouteLine(t.points, ox, oy, verts[k], idx[k], t.startM);
  }
  std::lock_guard<std::mutex> l(d_->stateMutex);
  for (int k = 0; k < kLevels; ++k) {
    d_->trafficVerts[k] = std::move(verts[k]);
    d_->trafficIdx[k] = std::move(idx[k]);
  }
  d_->trafficDirty = true;
}

void MapView::setRoadTraffic(const std::vector<FlowLine>& lines) {
  std::vector<RouteVertex> verts[kLevels];
  std::vector<uint32_t> idx[kLevels];
  double ox = 0, oy = 0;
  bool first = true;
  for (const auto& t : lines) {
    if (t.points.size() < 2) continue;
    if (first) {
      ox = Camera::mercX(t.points[0].lon);
      oy = Camera::mercY(t.points[0].lat);
      first = false;
    }
    const int k = std::clamp(t.level, 1, kLevels) - 1;
    // One direction of a two-way road is drawn on its own (left) side of it.
    buildRouteLine(t.points, ox, oy, verts[k], idx[k], 0, t.oneSide ? 1.0f : 0.0f);
  }
  std::lock_guard<std::mutex> l(d_->stateMutex);
  for (int k = 0; k < kLevels; ++k) {
    d_->roadsVerts[k] = std::move(verts[k]);
    d_->roadsIdx[k] = std::move(idx[k]);
  }
  d_->roadsOx = ox;
  d_->roadsOy = oy;
  d_->roadsDirty = true;
}

void MapView::setRouteProgress(double m) {
  std::lock_guard<std::mutex> l(d_->stateMutex);
  d_->progress = m;
}

void MapView::setPictures(bool on) {
  std::lock_guard<std::mutex> l(d_->pictureMutex);
  d_->picturesOn = on;
  if (!on) d_->picturesWanted.clear(), d_->picturesNew.clear();
}

std::vector<int> MapView::wantedPictures() const {
  std::lock_guard<std::mutex> l(d_->pictureMutex);
  std::vector<int> out = d_->picturesWanted;
  // Not those that are here already and wait to be drawn.
  for (const auto& p : d_->picturesNew)
    for (size_t i = 0; i + 2 < out.size(); i += 3)
      if (out[i] == p.key.z && out[i + 1] == p.key.x && out[i + 2] == p.key.y) {
        out.erase(out.begin() + static_cast<std::ptrdiff_t>(i), out.begin() + static_cast<std::ptrdiff_t>(i) + 3);
        break;
      }
  return out;
}

void MapView::addPicture(int z, int x, int y, int width, int height, std::vector<uint8_t> rgba) {
  if (width <= 0 || height <= 0 || rgba.size() != static_cast<size_t>(width) * static_cast<size_t>(height) * 4) return;
  std::lock_guard<std::mutex> l(d_->pictureMutex);
  if (d_->picturesOn && d_->picturesNew.size() < Impl::kMostPictures) d_->picturesNew.push_back({{z, x, y}, width, height, std::move(rgba)});
}

void MapView::setCar(bool visible, double lat, double lon, double heading) {
  std::lock_guard<std::mutex> l(d_->stateMutex);
  d_->carVisible = visible;
  d_->carLat = lat;
  d_->carLon = lon;
  d_->carHeading = heading;
}

bool MapView::render(const Camera& cam) { return d_->render(cam); }

void MapView::leave(int64_t who) {
  Impl& d = *d_;
  if (d.glReady && d.owner == who) {
    d.names().remove();
    d.glReady = false;
    contextLost();
  } else if (const auto it = d.behind.find(who); it != d.behind.end()) {
    it->second.remove();
    d.behind.erase(it);
  }
}

void MapView::contextLost(int64_t who) {
  Impl& d = *d_;
  // The one before still has everything in its own context, and lets it go when it leaves.
  if (d.glReady && d.owner != 0 && who != 0 && d.owner != who) d.behind[d.owner] = d.names();
  d.behind.erase(who);  // a new context of its own: the old one is gone, and all in it
  d.owner = who;
  d.glReady = false;
  d.gl.clear();
  d.loaded.clear();
  d.glBytes = 0;
  d.target.reset();
  d.targetLooked = false;
  d.entries.clear();  // their triangles were only on the GPU
  {
    std::lock_guard<std::mutex> l(d.cacheMutex);
    d.dataCache.clear();
  }
  {
    // A tile that is on its way may be one whose triangles went to the old GPU and are kept nowhere else: drawing it would
    // crash. So whatever was asked for before this moment is dropped, and asked for again.
    std::lock_guard<std::mutex> l(d.mutex);
    ++d.sourcesVersion;
    d.queue.clear();
    d.results.clear();
  }
  std::lock_guard<std::mutex> l(d.stateMutex);
  d.routeDirty = true;
  d.altDirty = true;
  d.arrowDirty = true;
  d.deckDirty = true;
  d.sceneDirty = true;
  d.trafficDirty = true;
  d.roadsDirty = true;
}
const std::vector<ScreenLabel>& MapView::labels() const {
  static const std::vector<ScreenLabel> none;
  return d_->labels ? *d_->labels : none;
}
void MapView::setLabelOptions(const LabelOptions& o) { d_->labelOptions = o; }

void MapView::waitIdle() {
  std::unique_lock<std::mutex> l(d_->mutex);
  d_->idle.wait(l, [&] { return d_->queue.empty() && d_->busy == 0; });
}

MapView::Stats MapView::stats() const {
  Stats s = d_->stats;
  double bytes = 0;
  for (const auto& [p, g] : d_->gl) bytes += static_cast<double>(g.bytes);
  s.geometryMb = bytes / 1e6;
  return s;
}

}  // namespace dm::map
