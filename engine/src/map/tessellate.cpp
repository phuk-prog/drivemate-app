#include "dm/map/tessellate.hpp"

#include <algorithm>
#include <cmath>
#include <limits>

namespace dm::map {
namespace {

// ---------------------------------------------------------------- polygons
// Vertices in a circular doubly linked list; ears are clipped until the
// polygon is gone. Holes are joined to the outer ring by a bridge first.
struct Node {
  uint32_t i;           // index into the output vertex order
  float x, y;
  Node* prev = nullptr;
  Node* next = nullptr;
  uint32_t z = 0;       // z-order key (large polygons)
  Node* prevZ = nullptr;
  Node* nextZ = nullptr;
  bool steiner = false;
};

struct Earcut {
  std::vector<Node> pool;
  std::vector<uint32_t>* out = nullptr;
  float minX = 0, minY = 0, invSize = 0;
  bool hashing = false;

  Node* add(uint32_t i, float x, float y, Node* last) {
    pool.push_back(Node{i, x, y});
    Node* p = &pool.back();
    if (!last) {
      p->prev = p->next = p;
    } else {
      p->next = last->next;
      p->prev = last;
      last->next->prev = p;
      last->next = p;
    }
    return p;
  }
  static void remove(Node* p) {
    p->next->prev = p->prev;
    p->prev->next = p->next;
    if (p->prevZ) p->prevZ->nextZ = p->nextZ;
    if (p->nextZ) p->nextZ->prevZ = p->prevZ;
  }
  static float area(const Node* p, const Node* q, const Node* r) {
    return (q->y - p->y) * (r->x - q->x) - (q->x - p->x) * (r->y - q->y);
  }
  static bool equals(const Node* a, const Node* b) { return a->x == b->x && a->y == b->y; }
  static int sign(float v) { return (v > 0) - (v < 0); }
  static bool onSegment(const Node* p, const Node* q, const Node* r) {
    return q->x <= std::max(p->x, r->x) && q->x >= std::min(p->x, r->x) && q->y <= std::max(p->y, r->y) &&
           q->y >= std::min(p->y, r->y);
  }
  static bool intersects(const Node* p1, const Node* q1, const Node* p2, const Node* q2) {
    const int o1 = sign(area(p1, q1, p2)), o2 = sign(area(p1, q1, q2)), o3 = sign(area(p2, q2, p1)),
              o4 = sign(area(p2, q2, q1));
    if (o1 != o2 && o3 != o4) return true;
    if (o1 == 0 && onSegment(p1, p2, q1)) return true;
    if (o2 == 0 && onSegment(p1, q2, q1)) return true;
    if (o3 == 0 && onSegment(p2, p1, q2)) return true;
    if (o4 == 0 && onSegment(p2, q1, q2)) return true;
    return false;
  }
  static bool pointInTriangle(float ax, float ay, float bx, float by, float cx, float cy, float px, float py) {
    return (cx - px) * (ay - py) >= (ax - px) * (cy - py) && (ax - px) * (by - py) >= (bx - px) * (ay - py) &&
           (bx - px) * (cy - py) >= (cx - px) * (by - py);
  }
  static bool locallyInside(const Node* a, const Node* b) {
    return area(a->prev, a, a->next) < 0 ? area(a, b, a->next) >= 0 && area(a, a->prev, b) >= 0
                                         : area(a, b, a->prev) < 0 || area(a, a->next, b) < 0;
  }
  static bool middleInside(const Node* a, const Node* b) {
    const Node* p = a;
    bool inside = false;
    const float px = (a->x + b->x) / 2, py = (a->y + b->y) / 2;
    do {
      if (((p->y > py) != (p->next->y > py)) && p->next->y != p->y &&
          (px < (p->next->x - p->x) * (py - p->y) / (p->next->y - p->y) + p->x))
        inside = !inside;
      p = p->next;
    } while (p != a);
    return inside;
  }
  static bool intersectsPolygon(const Node* a, const Node* b) {
    const Node* p = a;
    do {
      if (p->i != a->i && p->next->i != a->i && p->i != b->i && p->next->i != b->i && intersects(p, p->next, a, b))
        return true;
      p = p->next;
    } while (p != a);
    return false;
  }
  static bool isValidDiagonal(const Node* a, const Node* b) {
    return a->next->i != b->i && a->prev->i != b->i && !intersectsPolygon(a, b) &&
           ((locallyInside(a, b) && locallyInside(b, a) && middleInside(a, b) &&
             (area(a->prev, a, b->prev) != 0 || area(a, b->prev, b) != 0)) ||
            (equals(a, b) && area(a->prev, a, a->next) > 0 && area(b->prev, b, b->next) > 0));
  }

  Node* linkedList(const std::vector<Vec2>& ring, uint32_t start, bool clockwise) {
    double sum = 0;
    for (size_t i = 0, j = ring.size() - 1; i < ring.size(); j = i++)
      sum += (double(ring[j].x) - ring[i].x) * (double(ring[i].y) + ring[j].y);
    Node* last = nullptr;
    if (clockwise == (sum > 0)) {
      for (size_t i = 0; i < ring.size(); ++i) last = add(start + static_cast<uint32_t>(i), ring[i].x, ring[i].y, last);
    } else {
      for (size_t i = ring.size(); i-- > 0;) last = add(start + static_cast<uint32_t>(i), ring[i].x, ring[i].y, last);
    }
    if (last && equals(last, last->next)) {
      Node* n = last->next;
      remove(last);
      last = n;
    }
    return last;
  }

  Node* filterPoints(Node* start, Node* end = nullptr) {
    if (!start) return start;
    if (!end) end = start;
    Node* p = start;
    bool again;
    do {
      again = false;
      if (!p->steiner && (equals(p, p->next) || area(p->prev, p, p->next) == 0)) {
        remove(p);
        p = end = p->prev;
        if (p == p->next) break;
        again = true;
      } else {
        p = p->next;
      }
    } while (again || p != end);
    return end;
  }

  uint32_t zOrder(float x, float y) const {
    uint32_t ix = static_cast<uint32_t>((x - minX) * invSize), iy = static_cast<uint32_t>((y - minY) * invSize);
    ix = (ix | (ix << 8)) & 0x00FF00FF;
    ix = (ix | (ix << 4)) & 0x0F0F0F0F;
    ix = (ix | (ix << 2)) & 0x33333333;
    ix = (ix | (ix << 1)) & 0x55555555;
    iy = (iy | (iy << 8)) & 0x00FF00FF;
    iy = (iy | (iy << 4)) & 0x0F0F0F0F;
    iy = (iy | (iy << 2)) & 0x33333333;
    iy = (iy | (iy << 1)) & 0x55555555;
    return ix | (iy << 1);
  }

  void indexCurve(Node* start) {
    Node* p = start;
    do {
      p->z = p->z ? p->z : zOrder(p->x, p->y);
      p->prevZ = p->prev;
      p->nextZ = p->next;
      p = p->next;
    } while (p != start);
    p->prevZ->nextZ = nullptr;
    p->prevZ = nullptr;
    sortLinked(p);
  }

  // Merge sort of the z-order list.
  static Node* sortLinked(Node* list) {
    int inSize = 1;
    int numMerges;
    do {
      Node* p = list;
      list = nullptr;
      Node* tail = nullptr;
      numMerges = 0;
      while (p) {
        ++numMerges;
        Node* q = p;
        int pSize = 0;
        for (int i = 0; i < inSize && q; ++i) {
          ++pSize;
          q = q->nextZ;
        }
        int qSize = inSize;
        while (pSize > 0 || (qSize > 0 && q)) {
          Node* e;
          if (pSize != 0 && (qSize == 0 || !q || p->z <= q->z)) {
            e = p;
            p = p->nextZ;
            --pSize;
          } else {
            e = q;
            q = q->nextZ;
            --qSize;
          }
          if (tail) tail->nextZ = e;
          else list = e;
          e->prevZ = tail;
          tail = e;
        }
        p = q;
      }
      tail->nextZ = nullptr;
      inSize *= 2;
    } while (numMerges > 1);
    return list;
  }

  bool isEar(Node* ear) const {
    const Node *a = ear->prev, *b = ear, *c = ear->next;
    if (area(a, b, c) >= 0) return false;
    Node* p = ear->next->next;
    while (p != ear->prev) {
      if (pointInTriangle(a->x, a->y, b->x, b->y, c->x, c->y, p->x, p->y) && area(p->prev, p, p->next) >= 0)
        return false;
      p = p->next;
    }
    return true;
  }

  bool isEarHashed(Node* ear) const {
    const Node *a = ear->prev, *b = ear, *c = ear->next;
    if (area(a, b, c) >= 0) return false;
    const float minTX = std::min({a->x, b->x, c->x}), minTY = std::min({a->y, b->y, c->y});
    const float maxTX = std::max({a->x, b->x, c->x}), maxTY = std::max({a->y, b->y, c->y});
    const uint32_t minZ = zOrder(minTX, minTY), maxZ = zOrder(maxTX, maxTY);
    Node* p = ear->prevZ;
    Node* n = ear->nextZ;
    while (p && p->z >= minZ && n && n->z <= maxZ) {
      if (p != ear->prev && p != ear->next && pointInTriangle(a->x, a->y, b->x, b->y, c->x, c->y, p->x, p->y) &&
          area(p->prev, p, p->next) >= 0)
        return false;
      p = p->prevZ;
      if (n != ear->prev && n != ear->next && pointInTriangle(a->x, a->y, b->x, b->y, c->x, c->y, n->x, n->y) &&
          area(n->prev, n, n->next) >= 0)
        return false;
      n = n->nextZ;
    }
    while (p && p->z >= minZ) {
      if (p != ear->prev && p != ear->next && pointInTriangle(a->x, a->y, b->x, b->y, c->x, c->y, p->x, p->y) &&
          area(p->prev, p, p->next) >= 0)
        return false;
      p = p->prevZ;
    }
    while (n && n->z <= maxZ) {
      if (n != ear->prev && n != ear->next && pointInTriangle(a->x, a->y, b->x, b->y, c->x, c->y, n->x, n->y) &&
          area(n->prev, n, n->next) >= 0)
        return false;
      n = n->nextZ;
    }
    return true;
  }

  void emit(const Node* a, const Node* b, const Node* c) {
    out->push_back(a->i);
    out->push_back(b->i);
    out->push_back(c->i);
  }

  Node* cureLocalIntersections(Node* start) {
    Node* p = start;
    do {
      Node* a = p->prev;
      Node* b = p->next->next;
      if (!equals(a, b) && intersects(a, p, p->next, b) && locallyInside(a, b) && locallyInside(b, a)) {
        emit(a, p, b);
        remove(p);
        remove(p->next);
        p = start = b;
      }
      p = p->next;
    } while (p != start);
    return filterPoints(p);
  }

  Node* splitPolygon(Node* a, Node* b) {
    pool.push_back(Node{a->i, a->x, a->y});
    Node* a2 = &pool.back();
    pool.push_back(Node{b->i, b->x, b->y});
    Node* b2 = &pool.back();
    Node* an = a->next;
    Node* bp = b->prev;
    a->next = b;
    b->prev = a;
    a2->next = an;
    an->prev = a2;
    b2->next = a2;
    a2->prev = b2;
    bp->next = b2;
    b2->prev = bp;
    return b2;
  }

  void splitEarcut(Node* start) {
    Node* a = start;
    do {
      Node* b = a->next->next;
      while (b != a->prev) {
        if (a->i != b->i && isValidDiagonal(a, b)) {
          Node* c = splitPolygon(a, b);
          a = filterPoints(a, a->next);
          c = filterPoints(c, c->next);
          earcutLinked(a, 0);
          earcutLinked(c, 0);
          return;
        }
        b = b->next;
      }
      a = a->next;
    } while (a != start);
  }

  void earcutLinked(Node* ear, int pass) {
    if (!ear) return;
    if (!pass && hashing) indexCurve(ear);
    Node* stop = ear;
    while (ear->prev != ear->next) {
      Node* prev = ear->prev;
      Node* next = ear->next;
      if (hashing ? isEarHashed(ear) : isEar(ear)) {
        emit(prev, ear, next);
        remove(ear);
        ear = next->next;
        stop = next->next;
        continue;
      }
      ear = next;
      if (ear == stop) {
        if (!pass) earcutLinked(filterPoints(ear), 1);
        else if (pass == 1) earcutLinked(cureLocalIntersections(filterPoints(ear)), 2);
        else if (pass == 2) splitEarcut(ear);
        return;
      }
    }
  }

  // ---- holes
  static Node* leftmost(Node* start) {
    Node* p = start;
    Node* left = start;
    do {
      if (p->x < left->x || (p->x == left->x && p->y < left->y)) left = p;
      p = p->next;
    } while (p != start);
    return left;
  }

  static bool sectorContainsSector(const Node* m, const Node* p) {
    return area(m->prev, m, p->prev) < 0 && area(p->next, m, m->next) < 0;
  }

  Node* findHoleBridge(Node* hole, Node* outer) {
    Node* p = outer;
    const float hx = hole->x, hy = hole->y;
    float qx = -std::numeric_limits<float>::infinity();
    Node* m = nullptr;
    do {
      if (hy <= p->y && hy >= p->next->y && p->next->y != p->y) {
        const float x = p->x + (hy - p->y) * (p->next->x - p->x) / (p->next->y - p->y);
        if (x <= hx && x > qx) {
          qx = x;
          m = p->x < p->next->x ? p : p->next;
          if (x == hx) return m;
        }
      }
      p = p->next;
    } while (p != outer);
    if (!m) return nullptr;
    const Node* stop = m;
    const float mx = m->x, my = m->y;
    float tanMin = std::numeric_limits<float>::infinity();
    p = m;
    do {
      if (hx >= p->x && p->x >= mx && hx != p->x &&
          pointInTriangle(hy < my ? hx : qx, hy, mx, my, hy < my ? qx : hx, hy, p->x, p->y)) {
        const float tanCur = std::fabs(hy - p->y) / (hx - p->x);
        if (locallyInside(p, hole) &&
            (tanCur < tanMin || (tanCur == tanMin && (p->x > m->x || (p->x == m->x && sectorContainsSector(m, p)))))) {
          m = p;
          tanMin = tanCur;
        }
      }
      p = p->next;
    } while (p != stop);
    return m;
  }

  Node* eliminateHoles(const std::vector<std::vector<Vec2>>& rings, uint32_t base, Node* outer) {
    std::vector<Node*> queue;
    uint32_t start = base + static_cast<uint32_t>(rings[0].size());
    for (size_t r = 1; r < rings.size(); ++r) {
      Node* list = linkedList(rings[r], start, false);
      start += static_cast<uint32_t>(rings[r].size());
      if (!list) continue;
      if (list == list->next) list->steiner = true;
      queue.push_back(leftmost(list));
    }
    std::sort(queue.begin(), queue.end(), [](const Node* a, const Node* b) {
      return a->x != b->x ? a->x < b->x : a->y < b->y;
    });
    for (Node* hole : queue) {
      Node* bridge = findHoleBridge(hole, outer);
      if (!bridge) continue;
      Node* bridgeReverse = splitPolygon(bridge, hole);
      filterPoints(bridgeReverse, bridgeReverse->next);
      outer = filterPoints(bridge, bridge->next);
    }
    return outer;
  }
};

// ---------------------------------------------------------------- lines
float lenOf(float x, float y) { return std::sqrt(x * x + y * y); }

}  // namespace

void triangulate(const std::vector<std::vector<Vec2>>& rings, uint32_t base, std::vector<uint32_t>& out) {
  if (rings.empty() || rings[0].size() < 3) return;
  size_t total = 0;
  for (const auto& r : rings) total += r.size();
  Earcut e;
  e.pool.reserve(total * 3 + 16);  // splitPolygon adds two nodes per bridge or split: never reallocate
  e.out = &out;
  Node* outer = e.linkedList(rings[0], base, true);
  if (!outer || outer->next == outer->prev) return;
  if (rings.size() > 1) outer = e.eliminateHoles(rings, base, outer);
  if (total > 80) {
    float minX = rings[0][0].x, minY = rings[0][0].y, maxX = minX, maxY = minY;
    for (const auto& p : rings[0]) {
      minX = std::min(minX, p.x);
      minY = std::min(minY, p.y);
      maxX = std::max(maxX, p.x);
      maxY = std::max(maxY, p.y);
    }
    const float size = std::max(maxX - minX, maxY - minY);
    e.minX = minX;
    e.minY = minY;
    e.invSize = size != 0 ? 32767.0f / size : 0.0f;
    e.hashing = true;
  }
  e.earcutLinked(outer, 0);
}

void extrudeLine(const std::vector<Vec2>& in, std::vector<LineVertex>& verts, std::vector<uint32_t>& idx, bool caps) {
  // Drop repeated points.
  std::vector<Vec2> pts;
  pts.reserve(in.size());
  for (const Vec2& p : in)
    if (pts.empty() || pts.back().x != p.x || pts.back().y != p.y) pts.push_back(p);
  if (pts.size() < 2) return;
  for (size_t i = 0; i + 1 < pts.size(); ++i) {
    const Vec2 a = pts[i], b = pts[i + 1];
    const float dx = b.x - a.x, dy = b.y - a.y, l = lenOf(dx, dy);
    const float nx = -dy / l, ny = dx / l;
    // Square caps at the two ends of the line, so roads made of several
    // pieces meet without notches.
    const float capSx = caps && i == 0 ? -dx / l : 0, capSy = caps && i == 0 ? -dy / l : 0;
    const float capEx = caps && i + 2 == pts.size() ? dx / l : 0, capEy = caps && i + 2 == pts.size() ? dy / l : 0;
    const uint32_t v = static_cast<uint32_t>(verts.size());
    verts.push_back({a.x, a.y, nx + capSx, ny + capSy});
    verts.push_back({a.x, a.y, -nx + capSx, -ny + capSy});
    verts.push_back({b.x, b.y, nx + capEx, ny + capEy});
    verts.push_back({b.x, b.y, -nx + capEx, -ny + capEy});
    idx.insert(idx.end(), {v, v + 1, v + 2, v + 1, v + 3, v + 2});
    // Join with the next segment: fill the wedge on the outside of the bend.
    if (i + 2 < pts.size()) {
      const Vec2 c = pts[i + 2];
      const float ex = c.x - b.x, ey = c.y - b.y, el = lenOf(ex, ey);
      const float mx = -ey / el, my = ex / el;
      const float cross = dx * ey - dy * ex;
      const uint32_t j = static_cast<uint32_t>(verts.size());
      verts.push_back({b.x, b.y, 0, 0});
      if (cross > 0) {  // turning one way: the outside is the -normal side
        verts.push_back({b.x, b.y, -nx, -ny});
        verts.push_back({b.x, b.y, -mx, -my});
        // A round-ish join: add the bisector too.
        float bx = -(nx + mx), by = -(ny + my);
        const float bl = lenOf(bx, by);
        if (bl > 1e-3f) {
          bx /= bl;
          by /= bl;
        }
        verts.push_back({b.x, b.y, bx, by});
      } else {
        verts.push_back({b.x, b.y, nx, ny});
        verts.push_back({b.x, b.y, mx, my});
        float bx = nx + mx, by = ny + my;
        const float bl = lenOf(bx, by);
        if (bl > 1e-3f) {
          bx /= bl;
          by /= bl;
        }
        verts.push_back({b.x, b.y, bx, by});
      }
      idx.insert(idx.end(), {j, j + 1, j + 3, j, j + 3, j + 2});
    }
  }
}

}  // namespace dm::map
