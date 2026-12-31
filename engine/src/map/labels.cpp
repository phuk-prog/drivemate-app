#include "dm/units.hpp"
#include "dm/map/labels.hpp"

#include <algorithm>
#include <cmath>
#include <functional>

namespace dm::map {
namespace {

constexpr float kHalfTurn = static_cast<float>(dm::kPi);

}  // namespace

// Which labels show depends on the zoom and the map, not on where the screen
// is. Labels are chosen over a margin around the screen, in an order that does
// not depend on the camera, and only those with their centre on screen are
// returned. Panning therefore changes nothing except at the margin's edge, and
// the names are the same when the map is moved back.
std::vector<ScreenLabel> placeLabels(const Camera& cam, const std::vector<LabelInput>& tiles, const LabelOptions& opt) {
  return LabelPlacer().place(cam, tiles, opt);
}

const std::vector<ScreenLabel>& LabelPlacer::place(const Camera& cam, const std::vector<LabelInput>& tiles, const LabelOptions& opt) {
  std::vector<Candidate>& cands = cands_;
  cands.clear();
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
        if (l.tier >= 3 && dist > 2.2) continue;  // the streets round about, not those of the next village
      }
      float angle = 0, curve = l.kind == TileLabel::Kind::RoadRef ? l.curve : 0;
      if (l.kind == TileLabel::Kind::Road) {
        // Screen direction of the road at the anchor.
        const double step = 0.002 * size;
        double sx2, sy2;
        if (!cam.project(wx + std::cos(l.angle) * step, wy + std::sin(l.angle) * step, &sx2, &sy2)) continue;
        angle = static_cast<float>(std::atan2(sy2 - sy, sx2 - sx));
        if (angle > kHalfTurn / 2) angle -= kHalfTurn;
        if (angle < -kHalfTurn / 2) angle += kHalfTurn;
      }
      const float dp = l.kind == TileLabel::Kind::Place  ? opt.placeSize
                       : l.kind == TileLabel::Kind::Road ? opt.roadSize
                                                         : opt.refSize;
      const float shrink = static_cast<float>(std::clamp(1.25 - 0.25 * dist, 0.75, 1.0));
      const float alpha = static_cast<float>(std::clamp((4.5 - dist) / 1.5, 0.0, 1.0));
      if (l.kind == TileLabel::Kind::Road && std::fabs(l.curve) > 0.5f) {
        // Where the ends of the name come to lie: along the bend on the ground, then as the camera sees it.
        const double step = 0.002 * size, cs = std::cos(l.angle), sn = std::sin(l.angle);
        double ax, ay, bx, by;
        if (cam.project(wx - cs * step, wy - sn * step, &ax, &ay) && cam.project(wx + cs * step, wy + sn * step, &bx, &by)) {
          const double long2 = std::hypot(bx - ax, by - ay);
          const double half = long2 > 0 ? static_cast<double>(l.text.size()) * dp * opt.density * shrink * opt.charWidth * step / long2 : 0.0;  // on the ground
          const double off = l.curve * half * half / (2 * size);
          if (half > 0 && cam.project(wx - cs * half - sn * off, wy - sn * half + cs * off, &ax, &ay) && cam.project(wx + cs * half - sn * off, wy + sn * half + cs * off, &bx, &by)) {
            const double wide = std::hypot(bx - ax, by - ay) / 2;
            const double below = -std::sin(angle) * ((ax + bx) / 2 - sx) + std::cos(angle) * ((ay + by) / 2 - sy);
            // Gentle bends only: letters on a tight one would lie on top of each other.
            if (wide > 0) curve = static_cast<float>(std::clamp(below / wide, -0.45, 0.45));
            if (std::fabs(curve) < 0.03f) curve = 0;
          }
        }
      }
      cands.push_back({&l, static_cast<float>(sx), static_cast<float>(sy), angle, dp * opt.density * shrink, alpha, curve, wx, wy});
    }
  }
  // Camera-independent order: rank, then the name, then the place on the map.
  std::sort(cands.begin(), cands.end(), [](const Candidate& a, const Candidate& b) {
    if (a.label->rank != b.label->rank) return a.label->rank > b.label->rank;
    if (a.label->text != b.label->text) return a.label->text < b.label->text;
    if (a.wx != b.wx) return a.wx < b.wx;
    return a.wy < b.wy;
  });

  std::vector<Box>& taken = taken_;
  taken.clear();
  for (const auto& k : opt.keepClear) taken.push_back({k[0], k[1], k[2], k[3]});
  shown_.clear();
  // Written over the last frame's, whose texts have their room already.
  std::vector<ScreenLabel>& out = out_;
  size_t n = 0;
  int places = 0;
  for (const Candidate& c : cands) {
    // A few place names are enough to know where you are; more is clutter.
    if (c.label->kind == TileLabel::Kind::Place && places >= 8) continue;
    // The same name again (a road split into pieces): only if far apart.
    const float repeat = c.label->kind == TileLabel::Kind::Place ? 1e9f : 0.35f * h;
    const size_t hash = std::hash<std::string>()(c.label->text);
    bool near = false;
    for (const Shown& p : shown_)
      if (p.hash == hash && *p.text == c.label->text && std::hypot(p.x - c.x, p.y - c.y) < repeat) near = true;
    if (near) continue;
    const float tw = static_cast<float>(c.label->text.size()) * c.size * opt.charWidth + c.size * 0.8f;
    const float th = c.size * 1.5f + (c.label->kind == TileLabel::Kind::Road ? std::fabs(c.curve) : 0.0f) * tw / 2;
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
    shown_.push_back({hash, &c.label->text, c.x, c.y});
    if (c.label->kind == TileLabel::Kind::Place) ++places;
    if (c.x < 0 || c.x > w || c.y < 0 || c.y > h) continue;  // placed, but drawn only on screen
    if (n == out.size()) out.emplace_back();
    ScreenLabel& l = out[n++];
    l.kind = c.label->kind;
    l.text = c.label->text;
    l.x = c.x;
    l.y = c.y;
    l.angle = c.angle;
    l.size = c.size;
    l.alpha = c.alpha;
    l.curve = c.curve;
    // A safety limit only: a full cap would make the names depend on the margin.
    if (n >= 400) break;
  }
  out.resize(n);
  return out;
}

}  // namespace dm::map
