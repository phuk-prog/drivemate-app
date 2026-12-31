// Hills, pictures from above, buildings and what stands on the road.
#include "map_view_impl.hpp"

namespace dm::map {

void MapView::Impl::initHills() {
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

void MapView::Impl::netFor(const Terrain& t, const Camera& cam) {
  const double x = cam.cx / cam.worldSize, y = cam.cy / cam.worldSize, metres = (kEquatorM + 0.3) * std::cos(cam.lat * kPi / 180);  // (as it has been: the net of a wide view would fall a hair differently)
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

void MapView::Impl::drawPictures(const Camera& cam, Theme th) {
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

void MapView::Impl::drawHills(const Terrain& t, const Camera& cam, Theme th) {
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

void MapView::Impl::lookForTarget(const Camera& cam, const std::vector<std::shared_ptr<Source>>& srcs) {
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

void MapView::Impl::drawTarget(const Camera& cam, Theme th, double roadScale) {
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

void MapView::Impl::drawBuildings(const Camera& cam, Theme th, const std::vector<const BuiltTile*>& tiles) {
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
  const double perM = cam.worldSize / (kEquatorM * std::cos(cam.lat * kPi / 180));
  const double size = cam.tilePixels(14);
  glUseProgram(high.id);
  const bool day = isDay(th);
  const Rgba c = rgb(day ? 0xCFC6B8 : 0x2B4166);
  glUniform1f(high.farW, static_cast<float>(carW + kBuildingReachM * perM));
  const float in3d = sceneStrength();
  // The next stretch of the route, as places on the map: it is looked at again every forty metres.
  std::vector<BridgeLine::Point> way;
  int64_t stretch;
  bool bare;
  {
    std::lock_guard<std::mutex> l(stateMutex);
    bare = plainHigh;
    const double step = std::floor(progress / 40);
    stretch = (routeGen * 1'000'000 + static_cast<int64_t>(step)) * 2 + (bare ? 1 : 0);
    if (in3d > 0.01f)
      for (size_t i = 0; i < routePts.size() && i < routeCum.size(); ++i) {
        if (i + 1 < routeCum.size() && routeCum[i + 1] < step * 40 - 80) continue;
        way.push_back({Camera::mercX(routePts[i].lon), Camera::mercY(routePts[i].lat)});
        if (routeCum[i] > step * 40 + 40 + kBuildingReachM) break;
      }
    if (way.empty()) stretch = bare ? 1 : 0;
  }
  glUniform1f(high.carW, static_cast<float>(way.empty() ? 1e-6 : carW));
  setColor(high.passed, rgb(day ? 0xB98672 : 0x3A3A58));
  setColor(high.tree, rgb(day ? 0x86AD78 : 0x21503F));
  setColor(high.glass, rgb(day ? 0x7F93AC : 0x8E8A6C), bare ? 0.0f : in3d * (day ? 0.55f : 0.38f));
  std::vector<std::pair<const GlTile*, uint32_t>> near;
  std::vector<Mat4> at;
  for (const BuiltTile* t : tiles) {
    if (t->highCount == 0) continue;
    const double dx = std::max({t->x * size - cx, 0.0, cx - (t->x + 1) * size}), dy = std::max({t->y * size - cy, 0.0, cy - (t->y + 1) * size});
    const auto g = gl.find(t);
    if (std::hypot(dx, dy) > kBuildingReachM * perM || g == gl.end()) continue;
    if (g->second.highFor != stretch) chooseBuildings(*t, g->second, stretch, way);
    if (!g->second.highShown) continue;
    near.push_back({&g->second, g->second.highShown});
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

void MapView::Impl::chooseBuildings(const BuiltTile& t, GlTile& g, int64_t stretch, const std::vector<BridgeLine::Point>& way) {
  g.highFor = stretch;
  const bool bare = stretch % 2 != 0;
  const double side = 1.0 / (1 << t.z), tileM = kEquatorM * std::cos(Camera::latOf((t.y + 0.5) * side) * kPi / 180) * side;
  std::vector<uint32_t> some;
  std::vector<BridgeLine::Point> line;  // metres from the tile's corner
  for (const auto& p : way) line.push_back({(p.x / side - t.x) * tileM, (p.y / side - t.y) * tileM});
  for (const HighMesh::Part& p : t.highParts) {
    if (bare && p.tree) continue;
    const double x = p.x * tileM, y = p.y * tileM, far = kBesideM + p.reach * tileM;
    bool by = line.empty() || (line.size() == 1 && std::hypot(x - line[0].x, y - line[0].y) < far);
    for (size_t i = 0; i + 1 < line.size() && !by; ++i) {
      const auto &a = line[i], &b = line[i + 1];
      if (x < std::min(a.x, b.x) - far || x > std::max(a.x, b.x) + far || y < std::min(a.y, b.y) - far || y > std::max(a.y, b.y) + far) continue;
      const double dx = b.x - a.x, dy = b.y - a.y, l2 = dx * dx + dy * dy, f = l2 > 0 ? std::clamp(((x - a.x) * dx + (y - a.y) * dy) / l2, 0.0, 1.0) : 0.0;
      by = std::hypot(a.x + dx * f - x, a.y + dy * f - y) < far;
    }
    if (by) some.insert(some.end(), t.highIdx.begin() + p.first, t.highIdx.begin() + p.first + p.count);
  }
  g.highShown = static_cast<uint32_t>(some.size());
  if (some.empty()) return;
  glBindVertexArray(g.vao[2]);
  glBufferData(GL_ELEMENT_ARRAY_BUFFER, static_cast<GLsizeiptr>(some.size() * 4), some.data(), GL_DYNAMIC_DRAW);
  glBindVertexArray(0);
}

void MapView::Impl::lookForMark(const Camera& cam) {
  double lat, lon;
  {
    std::lock_guard<std::mutex> l(stateMutex);
    if (markNew) {
      markNew = markLooked = false;
      mark.reset();
    }
    lat = markLat;
    lon = markLon;
  }
  if (markLooked || std::isnan(lat) || cam.zoom < kBuildingZoom) return;
  markLooked = true;
  std::shared_ptr<const Heights> h;
  {
    std::lock_guard<std::mutex> l(mutex);
    h = heights;
  }
  const double mx = Camera::mercX(lon) * (1 << 14), my = Camera::mercY(lat) * (1 << 14), tileM = kEquatorM * std::cos(lat * kPi / 180) / (1 << 14);
  const TileKey key{14, static_cast<int>(mx), static_cast<int>(my)};
  for (auto s = srcs.rbegin(); s != srcs.rend(); ++s) {
    std::string bytes;
    try {
      if ((*s)->file->maxZoom() < 14 || !(*s)->file->tile(key, &bytes)) continue;
      auto t = std::make_shared<BuiltTile>();
      t->high = raiseOne(decodeTile(std::move(bytes)), h ? h->tile(key.x, key.y) : std::vector<Heights::Known>{}, static_cast<float>(mx - key.x), static_cast<float>(my - key.y),
                         static_cast<float>(25.0 / tileM), tileM);
      t->z = key.z;
      t->x = key.x;
      t->y = key.y;
      if (!t->high.idx.empty()) {
        mark = t;
        upload(t);
      }
    } catch (const std::exception&) {
    }
    return;
  }
}

void MapView::Impl::drawMark(const Camera& cam, Theme th) {
  if (!mark || sceneStrength() <= 0.01f || cam.pitchDeg < 25 || cam.zoom < kBuildingZoom) return;
  const auto it = gl.find(mark.get());
  if (it == gl.end()) return;
  if (it->second.highFor != 0) chooseBuildings(*mark, it->second, 0, {});
  const double perM = cam.worldSize / (kEquatorM * std::cos(cam.lat * kPi / 180));
  // Dark by day and light by night, on the pale rest: neither the route's colour nor that of any warning.
  const bool day = isDay(th);
  glUseProgram(high.id);
  setMatrix(high.matrix, multiply(cam.tileMatrix(mark->z, mark->x, mark->y), scaleMatrix(1, 1, perM)));
  glUniform1f(high.farW, 1e9f);
  glUniform1f(high.carW, 1e-6f);
  setColor(high.color, rgb(day ? 0x33415C : 0xDCE3EE), 0.96f);
  setColor(high.passed, rgb(day ? 0x4A5B7C : 0xF4F7FB));
  setColor(high.glass, rgb(0), 0.0f);
  glDepthMask(GL_TRUE);
  glClearDepthf(1.0f);
  glClear(GL_DEPTH_BUFFER_BIT);
  glEnable(GL_DEPTH_TEST);
  glDepthFunc(GL_LEQUAL);
  glBindVertexArray(it->second.vao[2]);
  glDrawElements(GL_TRIANGLES, static_cast<GLsizei>(it->second.highShown), GL_UNSIGNED_INT, nullptr);
  glDisable(GL_DEPTH_TEST);
}

void MapView::Impl::uploadScene(int k, const SceneMesh& m) {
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

void MapView::Impl::lookForBridges(const std::vector<const BuiltTile*>& tiles) {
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
    const double ox = Camera::mercX(m.origin.lon), oy = Camera::mercY(m.origin.lat), perMerc = kEquatorM * std::cos(m.origin.lat * kPi / 180);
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

void MapView::Impl::takeScene() {
  SceneMesh fresh;
  {
    std::lock_guard<std::mutex> l(stateMutex);
    if (!sceneDirty) return;
    fresh = sceneMesh;
    sceneDirty = false;
  }
  uploadScene(0, fresh);
}

void MapView::Impl::drawRoad(const Camera& cam, Theme th, bool kerb, float near) {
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

float MapView::Impl::sceneStrength() {
  std::lock_guard<std::mutex> l(stateMutex);
  return immersive;
}

void MapView::Impl::useScene(const Camera& cam, int k) {
  const double perM = cam.worldSize / (kEquatorM * std::cos(cam.lat * kPi / 180));
  Mat4 m = multiply(cam.matrix, translateMatrix(Camera::mercX(sceneOrigin[k].lon) * cam.worldSize, Camera::mercY(sceneOrigin[k].lat) * cam.worldSize, 0));
  const double cx = Camera::mercX(cam.lon) * cam.worldSize, cy = Camera::mercY(cam.lat) * cam.worldSize;
  glUseProgram(scene.id);
  setMatrix(scene.matrix, multiply(m, scaleMatrix(perM, perM, perM)));
  glUniform1f(scene.farW, static_cast<float>(cam.matrix[3] * cx + cam.matrix[7] * cy + cam.matrix[15] + 600.0 * perM));
  glBindVertexArray(sceneVao[k]);
}

void MapView::Impl::drawPaint(const Camera& cam, Theme th) {
  const float s = sceneStrength();
  if (s <= 0.01f || !scenePaint) return;
  useScene(cam, 0);
  const float light = isDay(th) ? 1.0f : 0.72f;
  glUniform4f(scene.color, light, light, light, s * 0.95f);
  glDrawElements(GL_TRIANGLES, scenePaint, GL_UNSIGNED_INT, reinterpret_cast<void*>(static_cast<uintptr_t>(sceneKerb + sceneSurface) * 4));
}

void MapView::Impl::drawStanding(const Camera& cam, Theme th) {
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
    glUniform4f(scene.color, light, light, light, s * 0.55f);  // the car's own road is solid; what passes over it is not
    // As the buildings: first how near each point is, then only the nearest in colour.
    for (const bool colour : {false, true}) {
      const GLboolean on = colour ? GL_TRUE : GL_FALSE;
      glColorMask(on, on, on, on);
      glDrawElements(GL_TRIANGLES, sceneBridges, GL_UNSIGNED_INT, reinterpret_cast<void*>(static_cast<uintptr_t>(sceneMiddles) * 4));
    }
  }
  glDisable(GL_DEPTH_TEST);
}

}  // namespace dm::map
