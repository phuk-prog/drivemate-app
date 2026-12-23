#include "dm/map/labels.hpp"

#include <algorithm>
#include <cmath>
#include <unordered_map>

namespace dm::map {
namespace {

constexpr float kPi = 3.14159265f;

struct Candidate {
  const TileLabel* label;
  float x, y, angle, size, alpha;
  double wx, wy;  // world anchor: a fixed place on the map, for a stable order
};

struct Box {
  float x0, y0, x1, y1;
  bool hits(const Box& o) const { return x0 < o.x1 && o.x0 < x1 && y0 < o.y1 && o.y0 < y1; }
};

}  // namespace

// Which labels show depends on the zoom and the map, not on where the screen
// is. Labels are chosen over a margin around the screen, in an order that does
// not depend on the camera, and only those with their centre on screen are
// returned. Panning therefore changes nothing except at the margin's edge, and
// the names are the same when the map is moved back.
std::vector<ScreenLabel> placeLabels(const Camera& cam, const std::vector<LabelInput>& tiles, const LabelOptions& opt) {
  std::vector<Candidate> cands;
  const float w = static_cast<float>(cam.width), h = static_cast<float>(cam.height);
  const float mx = w * 0.5f, my = h * 0.5f;  // the margin around the screen
  for (const LabelInput& in : tiles) {
    const double size = cam.tilePixels(in.z);
    for (const TileLabel& l : in.tile->labels) {
      if (cam.zoom < l.minZoom) continue;
      const double wx = (in.x + l.x) * size, wy = (in.y + l.y) * size;
      double sx, sy;
      if (!cam.project(wx, wy, &sx, &sy)) continue;
      if (sx < -mx || sx > w + mx || sy < -my || sy > h + my) continue;
      // Ground distance compared with the camera's: far labels are smaller,
      // fade, and only the important ones stay. Only sizes and fades use it,
      // never the order, so panning cannot change which names are chosen.
      const double dx = wx - cam.eyeX, dy = wy - cam.eyeY;
      const double dist = std::sqrt(dx * dx + dy * dy + cam.eyeZ * cam.eyeZ) / cam.cameraDistance;
      if (dist > 4.5) continue;
      if (l.kind == TileLabel::Kind::Place && l.rank < 30 && dist > 2.4) continue;
      // Road names and numbers: by road tier and zoom.
      if (l.kind != TileLabel::Kind::Place) {
        if (l.tier < 1 || l.tier > 4 || cam.zoom < opt.roadTierMinZoom[l.tier]) continue;
      }
      float angle = 0;
      if (l.kind == TileLabel::Kind::Road) {
        // Screen direction of the road at the anchor.
        const double step = 0.002 * size;
        double sx2, sy2;
        if (!cam.project(wx + std::cos(l.angle) * step, wy + std::sin(l.angle) * step, &sx2, &sy2)) continue;
        angle = static_cast<float>(std::atan2(sy2 - sy, sx2 - sx));
        if (angle > kPi / 2) angle -= kPi;
        if (angle < -kPi / 2) angle += kPi;
      }
      const float dp = l.kind == TileLabel::Kind::Place  ? opt.placeSize
                       : l.kind == TileLabel::Kind::Road ? opt.roadSize
                                                         : opt.refSize;
      const float shrink = static_cast<float>(std::clamp(1.25 - 0.25 * dist, 0.75, 1.0));
      const float alpha = static_cast<float>(std::clamp((4.5 - dist) / 1.5, 0.0, 1.0));
      cands.push_back({&l, static_cast<float>(sx), static_cast<float>(sy), angle, dp * opt.density * shrink, alpha, wx, wy});
    }
  }
  // Camera-independent order: rank, then the name, then the place on the map.
  std::sort(cands.begin(), cands.end(), [](const Candidate& a, const Candidate& b) {
    if (a.label->rank != b.label->rank) return a.label->rank > b.label->rank;
    if (a.label->text != b.label->text) return a.label->text < b.label->text;
    if (a.wx != b.wx) return a.wx < b.wx;
    return a.wy < b.wy;
  });

  std::vector<Box> taken;
  for (const auto& k : opt.keepClear) taken.push_back({k[0], k[1], k[2], k[3]});
  std::unordered_map<std::string, std::vector<std::pair<float, float>>> shown;  // text -> places
  std::vector<ScreenLabel> out;
  int places = 0;
  for (const Candidate& c : cands) {
    // A few place names are enough to know where you are; more is clutter.
    if (c.label->kind == TileLabel::Kind::Place && places >= 8) continue;
    // The same name again (a road split into pieces): only if far apart.
    const float repeat = c.label->kind == TileLabel::Kind::Place ? 1e9f : 0.35f * h;
    auto& seen = shown[c.label->text];
    bool near = false;
    for (const auto& p : seen)
      if (std::hypot(p.first - c.x, p.second - c.y) < repeat) near = true;
    if (near) continue;
    const float tw = static_cast<float>(c.label->text.size()) * c.size * opt.charWidth + c.size * 0.8f;
    const float th = c.size * 1.5f;
    // The box of the (possibly rotated) text.
    const float cs = std::fabs(std::cos(c.angle)), sn = std::fabs(std::sin(c.angle));
    const float bw = tw * cs + th * sn, bh = tw * sn + th * cs;
    const Box b{c.x - bw / 2, c.y - bh / 2, c.x + bw / 2, c.y + bh / 2};
    bool clash = false;
    for (const Box& t : taken)
      if (b.hits(t)) {
        clash = true;
        break;
      }
    if (clash) continue;
    taken.push_back(b);
    seen.push_back({c.x, c.y});
    if (c.label->kind == TileLabel::Kind::Place) ++places;
    if (c.x < 0 || c.x > w || c.y < 0 || c.y > h) continue;  // placed, but drawn only on screen
    out.push_back({c.label->kind, c.label->text, c.x, c.y, c.angle, c.size, c.alpha});
    // A safety limit only: a full cap would make the names depend on the margin.
    if (out.size() >= 400) break;
  }
  return out;
}

}  // namespace dm::map
