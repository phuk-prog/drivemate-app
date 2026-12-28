#pragma once
// Turns map shapes into triangles for the GPU.
//  - Polygons (with holes): ear clipping with hole bridging and a z-order
//    index for large rings (the "earcut" method; our own implementation).
//  - Lines: a quad per segment, extruded in the vertex shader along each
//    vertex's normal, plus a triangle on the outside of each join (bevel).

#include <cstdint>
#include <vector>

namespace dm::map {

struct Vec2 {
  float x = 0, y = 0;
};

// Triangle indices into the concatenated rings (outer first, then holes).
// Appends to `out`, offset by `base`.
void triangulate(const std::vector<std::vector<Vec2>>& rings, uint32_t base, std::vector<uint32_t>& out);

// Line vertex: position and the extrusion direction (unit normal, longer at
// sharp joins; the shader multiplies it by half the line width).
struct LineVertex {
  float x, y, nx, ny;
};
void extrudeLine(const std::vector<Vec2>& line, std::vector<LineVertex>& verts, std::vector<uint32_t>& idx,
                 bool caps = true);

}  // namespace dm::map
