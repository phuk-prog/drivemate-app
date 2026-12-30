// One whole frame, in its order.
#include "map_view_impl.hpp"

namespace dm::map {

bool MapView::Impl::render(const Camera& cam) {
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
      markLooked = mark != nullptr;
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
    dirty = routeDirty || altDirty || leadDirty || arrowDirty || deckDirty || trafficDirty || roadsDirty;
  }
  if (dirty) uploadRoutes();
  lookForTarget(cam, srcs);
  lookForMark(cam);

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
    drawMark(cam, th);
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

}  // namespace dm::map
