#include "map_view_impl.hpp"

namespace dm::map {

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

void MapView::setCarParks(std::shared_ptr<const CarParks> parks) {
  std::scoped_lock l(d_->mutex, d_->cacheMutex);
  if (parks == d_->parks) return;
  d_->parks = std::move(parks);
  d_->dataCache.clear();
  ++d_->sourcesVersion;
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
  const double f = std::clamp((zoom - 15.9) / 0.9, 0.0, 1.0);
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

void MapView::setLandmark(double lat, double lon) {
  std::lock_guard<std::mutex> l(d_->stateMutex);
  if ((lat == d_->markLat && lon == d_->markLon) || (std::isnan(lat) && std::isnan(d_->markLat))) return;
  d_->markLat = lat;
  d_->markLon = lon;
  d_->markNew = true;
}

void MapView::setPlainBuildings(bool on) {
  std::lock_guard<std::mutex> l(d_->stateMutex);
  d_->plainHigh = on;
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

// Where the route comes back beside a part of itself, within 45 m and the other way: from and to along it, 200 m or more of it.
std::vector<std::pair<double, double>> wayBack(const std::vector<LatLon>& pts, const std::vector<double>& cum) {
  std::vector<std::pair<double, double>> out;
  if (pts.size() < 3 || pts.size() > 60000) return out;
  struct Mark { LatLon at; double along, way; };
  std::unordered_map<int64_t, std::vector<Mark>> squares;
  const double cos = std::cos(pts[0].lat * kPi / 180);
  const auto key = [&](LatLon p, int dy, int dx) {
    return (static_cast<int64_t>(std::floor(p.lat * kMetresPerDegree / 60.0)) + dy) * 4000037 + static_cast<int64_t>(std::floor(p.lon * kMetresPerDegree * cos / 60.0)) + dx;
  };
  double next = 0;
  for (size_t i = 1; i < pts.size(); ++i) {
    const double len = cum[i] - cum[i - 1];
    if (len <= 0) continue;
    const double way = bearingDeg(pts[i - 1], pts[i]);
    for (; next <= cum[i]; next += 40.0) {
      const double f = std::clamp((next - cum[i - 1]) / len, 0.0, 1.0);
      const LatLon p{pts[i - 1].lat + (pts[i].lat - pts[i - 1].lat) * f, pts[i - 1].lon + (pts[i].lon - pts[i - 1].lon) * f};
      bool beside = false;
      for (int dy = -1; dy <= 1 && !beside; ++dy)
        for (int dx = -1; dx <= 1 && !beside; ++dx)
          if (const auto q = squares.find(key(p, dy, dx)); q != squares.end())
            for (const Mark& m : q->second) beside |= next - m.along > 100.0 && distanceM(m.at, p) < 45.0 && bearingDiffDeg(m.way, way) > 130.0;
      if (beside) {
        if (!out.empty() && next - out.back().second <= 900.0) out.back().second = next + 40.0;  // (where the two part for a junction and meet again too)
        else out.push_back({next, next + 40.0});
      }
      squares[key(p, 0, 0)].push_back({p, next, way});
    }
  }
  std::erase_if(out, [](const auto& b) { return b.second - b.first < 200.0; });
  return out;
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
  auto back = wayBack(pts, cum);
  std::lock_guard<std::mutex> l(d_->stateMutex);
  d_->routeBack = std::move(back);
  d_->routeVerts = std::move(verts);
  d_->routeIdx = std::move(idx);
  d_->routeOx = ox;
  d_->routeOy = oy;
  d_->routePts = pts;
  d_->routeDone = static_cast<size_t>(-1);  // its bridges are not known yet
  ++d_->routeGen;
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

void MapView::setLeads(const std::vector<std::vector<LatLon>>& lines) {
  std::vector<RouteVertex> verts;
  std::vector<uint32_t> idx;
  double ox = 0, oy = 0;
  for (const auto& line : lines) {
    if (line.size() < 2) continue;
    if (verts.empty()) ox = Camera::mercX(line[0].lon), oy = Camera::mercY(line[0].lat);
    double all = 0;
    for (size_t i = 0; i + 1 < line.size(); ++i) all += distanceM(line[i], line[i + 1]);
    // Some sixteen dots at the most, and never so near one another that they run together close up.
    const double step = std::max(8.0, all / 16);
    double at = 0, done = 0;
    for (size_t i = 0; i + 1 < line.size(); ++i) {
      const double l = distanceM(line[i], line[i + 1]);
      for (; l > 0 && at <= done + l; at += step) {
        const double f = (at - done) / l, g = std::min(1.0, f + 0.02 / l);
        const auto on = [&](double k) { return LatLon{line[i].lat + (line[i + 1].lat - line[i].lat) * k, line[i].lon + (line[i + 1].lon - line[i].lon) * k}; };
        buildRouteLine({on(f), on(g)}, ox, oy, verts, idx);
      }
      done += l;
    }
  }
  std::lock_guard<std::mutex> l(d_->stateMutex);
  d_->leadVerts = std::move(verts);
  d_->leadIdx = std::move(idx);
  d_->leadOx = ox;
  d_->leadOy = oy;
  d_->leadDirty = true;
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
  d.mark.reset();
  d.markLooked = false;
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
  d.leadDirty = true;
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
