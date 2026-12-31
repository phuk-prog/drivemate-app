// Loads and builds the squares of the map in the background, and keeps them on the graphics chip.
#include "map_view_impl.hpp"

namespace dm::map {

namespace {

// The car parks of a tile, as a layer of it. One that lies across two tiles is in both: each draws only inside its own square.
void addCarParks(Tile& tile, const CarParks& parks, const TileKey& k) {
  constexpr double kExtent = 4096;
  const double n = 1 << k.z;
  Layer layer;
  layer.name = "car_parks";
  layer.extent = 4096;
  for (const CarPark& c : parks.in(Camera::latOf((k.y + 1) / n), k.x / n * 360 - 180, Camera::latOf(k.y / n), (k.x + 1) / n * 360 - 180)) {
    if (c.entrance || c.corners.size() < 3 || c.kind == CarPark::Under) continue;
    Ring r;
    for (const LatLon& p : c.corners)
      r.push_back({static_cast<int32_t>(std::lround((Camera::mercX(p.lon) * n - k.x) * kExtent)), static_cast<int32_t>(std::lround((Camera::mercY(p.lat) * n - k.y) * kExtent))});
    int64_t twice = 0;
    for (size_t i = 0, j = r.size() - 1; i < r.size(); j = i++) twice += static_cast<int64_t>(r[j].x) * r[i].y - static_cast<int64_t>(r[i].x) * r[j].y;
    if (twice == 0) continue;
    if (twice < 0) std::reverse(r.begin(), r.end());
    Feature f;
    f.type = Feature::Geom::Polygon;
    f.polygons.push_back({std::move(r)});
    layer.features.push_back(std::move(f));
  }
  if (layer.features.empty()) return;
  tile.layers.push_back(std::move(layer));
  // They ask their layer for their properties; and those before may have moved.
  for (Layer& l : tile.layers)
    for (Feature& f : l.features) f.layer = &l;
}

}  // namespace

MapView::Impl::Names MapView::Impl::names() const {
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
  n.vaos.insert(n.vaos.end(), {quadVao, carVao, haloVao, chevVao, routeVao, altVao, leadVao, arrowVao, deckVao, hillVao});
  n.buffers.insert(n.buffers.end(), {quadVbo, carVbo, haloVbo, chevVbo, chevIbo, routeVbo, routeIbo, altVbo, altIbo, leadVbo, leadIbo, arrowVbo, arrowIbo, deckVbo, deckIbo, hillVbo, hillIbo});
  for (int k = 0; k < kLevels; ++k) {
    n.vaos.insert(n.vaos.end(), {trafficVao[k], roadsVao[k]});
    n.buffers.insert(n.buffers.end(), {trafficVbo[k], trafficIbo[k], roadsVbo[k], roadsIbo[k]});
  }
  return n;
}

void MapView::Impl::loop() {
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

std::shared_ptr<BuiltTile> MapView::Impl::resolve(const TileKey& key, const std::vector<std::shared_ptr<Source>>& srcs) {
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
    Tile decoded = decodeTile(std::move(bytes));
    if (dk.z == 14) {
      std::shared_ptr<const CarParks> p;
      {
        std::lock_guard<std::mutex> l(mutex);
        p = parks;
      }
      if (p) addCarParks(decoded, *p, dk);
    }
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

int MapView::Impl::maxZoomAt(const std::vector<std::shared_ptr<Source>>& srcs, int z, int x, int y) const {
  int m = 0;
  for (const auto& s : srcs)
    if (s->covers(z, x, y)) m = std::max(m, s->file->maxZoom());
  return m;
}

void MapView::Impl::initGl() {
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
  glGenVertexArrays(1, &leadVao);
  glGenBuffers(1, &leadVbo);
  glGenBuffers(1, &leadIbo);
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

void MapView::Impl::upload(const std::shared_ptr<BuiltTile>& t) {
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
    glBufferData(GL_ELEMENT_ARRAY_BUFFER, static_cast<GLsizeiptr>(t->high.idx.size() * 4), nullptr, GL_DYNAMIC_DRAW);  // filled by chooseBuildings
    t->highIdx = std::move(t->high.idx);
    t->highParts = std::move(t->high.parts);
  }
  glBindVertexArray(0);
  // The GPU has the triangles now; keep only the labels in memory. (A data
  // tile in use always has its GL buffers: they are freed together.)
  g.bytes = geo.bytes() + t->high.verts.size() * sizeof(HighVertex) + static_cast<size_t>(t->highCount) * 4;
  t->high = HighMesh{};
  TileGeometry& mut = t->geo;
  std::vector<Vec2>().swap(mut.fill);
  std::vector<uint32_t>().swap(mut.fillIdx);
  std::vector<LineVertex>().swap(mut.line);
  std::vector<uint32_t>().swap(mut.lineIdx);
  glBytes += g.bytes;
  gl[t.get()] = std::move(g);
}

void MapView::Impl::uploadRoutes() {
  std::lock_guard<std::mutex> l(stateMutex);
  if (routeDirty) routeCount = uploadLine(routeVao, routeVbo, routeIbo, routeVerts, routeIdx);
  if (altDirty) altCount = uploadLine(altVao, altVbo, altIbo, altVerts, altIdx);
  if (leadDirty) leadCount = uploadLine(leadVao, leadVbo, leadIbo, leadVerts, leadIdx);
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
  routeDirty = altDirty = leadDirty = arrowDirty = deckDirty = trafficDirty = roadsDirty = false;
}

void MapView::Impl::freeUnused() {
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

void MapView::Impl::evict(const std::vector<TileKey>& wanted) {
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

}  // namespace dm::map
