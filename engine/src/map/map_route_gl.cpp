// The route, traffic, lanes, the haze and the car.
#include "map_view_impl.hpp"

namespace dm::map {

void MapView::Impl::drawLine(const Camera& cam, GLuint vao, GLsizei count, double ox, double oy, double prog, double fillPx,
                Rgba casing, Rgba fillC, Rgba passedCasing, Rgba passedFill, int stripes, bool bare) {
  Mat4 m = multiply(cam.matrix, translateMatrix(ox * cam.worldSize, oy * cam.worldSize, 0));
  m = multiply(m, scaleMatrix(cam.worldSize / kRouteUnits, cam.worldSize / kRouteUnits, 1));
  const double unitsPerPx = kRouteUnits / cam.worldSize;
  glUseProgram(route.id);
  setMatrix(route.matrix, m);
  glUniform1f(route.progress, static_cast<float>(prog));
  // Out and back on one road: the way back is fainter, until it is the way to go.
  GLfloat back[2 * kBacks];
  std::fill(std::begin(back), std::end(back), 1e9f);
  if (vao == routeVao) {
    size_t k = 0;
    for (const auto& b : routeBack)
      if (b.first > prog + 150.0 && k < kBacks) back[2 * k] = static_cast<float>(b.first), back[2 * k + 1] = static_cast<float>(b.second), ++k;
  }
  glUniform2fv(route.back, kBacks, back);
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
  if (stripes) {
    glUniform1f(route.dash, static_cast<float>(std::max(2.0, (stripes == 1 ? 2.6 : 1.5) * fillPx * 40075016.7 * std::cos(cam.lat * kPi / 180) / cam.worldSize)));
    glUniform1f(route.gap, stripes == 1 ? 0.55f : 0.80f);
  }
  glDrawElements(GL_TRIANGLES, count, GL_UNSIGNED_INT, nullptr);
}

void MapView::Impl::drawRoadTraffic(const Camera& cam, Theme th) {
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
    drawLine(cam, roadsVao[k], roadsCount[k], ox, oy, -1, px, edge, c, edge, c, k == 0 ? 0 : k == kClosed ? 1 : 2);
  }
}

void MapView::Impl::drawDeck(const Camera& cam, Theme th) {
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

// How much the lanes before the junction are what is looked at: 0 to 1.
double MapView::Impl::laneStrength(const Camera& cam) {
  std::lock_guard<std::mutex> l(stateMutex);
  return deck.verts.empty() ? 0.0 : std::clamp((cam.zoom - 18.0) / 0.4, 0.0, 1.0);
}

void MapView::Impl::drawRoute(const Camera& cam, Theme th) {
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
  // Close up in the immersive view it is as bold as on the map, with a white edge. Where lanes are to be told apart it is as wide as the one to be in.
  const double near = sceneStrength() * MapView::nearness(cam.zoom), perM = cam.worldSize / (40075016.7 * std::cos(cam.lat * kPi / 180));
  const double bold = std::max(kNearRouteDp * density, 2.7 * perM), slim = std::max(10.0 * density, 2.9 * perM), lanes = laneStrength(cam);
  const double fillPx = routePx(cam.zoom, density) * (1 - near) + (bold + (std::min(slim, bold) - bold) * lanes) * near;
  routeEdgePx = 4.0;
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
             look.passedEdge, look.passed, k == kClosed ? 1 : k == kStopped ? 2 : 0);
  }
  if (leadCount) {
    double lx, ly;
    {
      std::lock_guard<std::mutex> l(stateMutex);
      lx = leadOx, ly = leadOy;
    }
    drawLine(cam, leadVao, leadCount, lx, ly, -1, 8.0 * density, look.troubleEdge, isDay(th) ? look.line : rgb(0xF0FDFF), look.troubleEdge, look.line);
  }
  drawPaint(cam, th);
  drawDeck(cam, th);
  if (arrowCount) {
    // White with a near-black navy edge, on top of the route: clear on white roads too.
    const Rgba edge = rgb(0x0B1B33), white = rgb(0xFFFFFF);
    drawLine(cam, arrowVao, arrowCount, tx, ty, -1, fillPx * 0.9, edge, white, edge, white);
  }
}

void MapView::Impl::drawGlow(const Camera& cam, const RouteLook& look, double ox, double oy, double prog, double fillPx) {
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

void MapView::Impl::drawChevrons(const Camera& cam, const RouteLook& look, double ox, double oy, double prog, double fillPx) {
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

void MapView::Impl::drawHaze(const Camera& cam, Theme th) {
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

void MapView::Impl::drawCar(const Camera& cam, Theme th) {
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

}  // namespace dm::map
