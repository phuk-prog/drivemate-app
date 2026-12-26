// Small updates for the routing files (dm/data_delta.hpp).
//   dm_data_delta make OLD NEW OUT.delta
//   dm_data_delta apply OLD IN.delta NEW
//   dm_data_delta pack IN.pmtiles OUT.pmtiles
#include <algorithm>
#include <cstdint>
#include <vector>
#include "dm/map/camera.hpp"
#include "dm/map/mvt.hpp"
#include "dm/map/pmtiles.hpp"
#include "dm/map/style.hpp"
#include "dm/map/tile_geometry.hpp"
#include <cstdio>
#include <exception>
#include <string>

#include "dm/data_delta.hpp"

namespace {

using dm::map::TileGeometry;

// Every triangle and label the map makes of a tile, in an order of their own.
std::vector<std::string> drawn(const dm::map::Tile& t, int z) {
  const TileGeometry g = dm::map::buildTile(t, z);
  std::vector<std::string> out;
  for (int b = 0; b < dm::map::kBucketCount; ++b) {
    const bool line = dm::map::isLineBucket(b);
    for (uint32_t i = 0; i + 2 < g.ranges[b].count; i += 3) {
      std::string s(1, static_cast<char>(b));
      for (uint32_t k = 0; k < 3; ++k) {
        const uint32_t v = (line ? g.lineIdx : g.fillIdx)[g.ranges[b].first + i + k];
        if (line) s.append(reinterpret_cast<const char*>(&g.line[v]), sizeof g.line[v]);
        else s.append(reinterpret_cast<const char*>(&g.fill[v]), sizeof g.fill[v]);
      }
      out.push_back(std::move(s));
    }
  }
  std::sort(out.begin(), out.end());
  for (const auto& l : g.labels)  // in their own order: it settles which is shown
    out.push_back("label " + l.text + " " + std::to_string(l.x) + " " + std::to_string(l.y) + " " + std::to_string(l.angle) + " " + std::to_string(l.rank) + " " +
                  std::to_string(l.minZoom) + " " + std::to_string(l.tier) + " " + std::to_string(static_cast<int>(l.kind)));
  if (const auto* j = t.layer("street_labels_points"))
    for (const auto& f : j->features)
      if (f.is("kind", "motorway_junction") && !f.lines.empty() && !f.lines[0].empty())
        out.push_back("junction " + std::string(f.str("ref")) + " " + std::to_string(f.lines[0][0].x) + " " + std::to_string(f.lines[0][0].y));
  return out;
}

// Whether a slim pack draws just what the full one does: every tile, triangle by triangle and label by label.
int looks(const char* full, const char* slim) {
  const auto a = dm::map::PmTiles::open(full), b = dm::map::PmTiles::open(slim);
  size_t tiles = 0, triangles = 0, wrong = 0;
  for (int z = a->minZoom(); z <= a->maxZoom(); ++z) {
    const int n = 1 << z;
    const auto cell = [&](double v) { return std::clamp(static_cast<int>(v * n), 0, n - 1); };
    using dm::map::Camera;
    for (int x = cell(Camera::mercX(a->bounds(0))); x <= cell(Camera::mercX(a->bounds(2))); ++x)
      for (int y = cell(Camera::mercY(a->bounds(3))); y <= cell(Camera::mercY(a->bounds(1))); ++y) {
        std::string p, q;
        const bool hasP = a->tile({z, x, y}, &p), hasQ = b->tile({z, x, y}, &q);
        if (!hasP && !hasQ) continue;
        ++tiles;
        if (hasP != hasQ) { ++wrong; continue; }
        const auto da = drawn(dm::map::decodeTile(std::move(p)), z);
        triangles += da.size();
        if (da != drawn(dm::map::decodeTile(std::move(q)), z)) {
          if (++wrong <= 5) std::printf("differs: %d/%d/%d\n", z, x, y);
        }
      }
  }
  std::printf("%zu tiles, %zu shapes and labels, %zu tiles differ\n", tiles, triangles, wrong);
  return wrong == 0 && tiles > 0 ? 0 : 1;
}

}  // namespace

int main(int argc, char** argv) {
  const std::string what = argc > 1 ? argv[1] : "";
  if (!((argc == 5 && (what == "make" || what == "apply")) || (argc == 4 && (what == "pack" || what == "slim" || what == "looks")))) {
    std::fprintf(stderr, "usage: dm_data_delta make OLD NEW OUT.delta | apply OLD IN.delta NEW | pack IN OUT | slim IN OUT | looks FULL SLIM\n");
    return 2;
  }
  try {
    if (what == "make") dm::makeDelta(argv[2], argv[3], argv[4]);
    else if (what == "pack") dm::rewritePack(argv[2], argv[3]);
    else if (what == "slim") dm::rewritePack(argv[2], argv[3], true);
    else if (what == "looks") return looks(argv[2], argv[3]);
    else dm::applyDelta(argv[2], argv[3], argv[4]);
  } catch (const std::exception& e) {
    std::fprintf(stderr, "%s\n", e.what());
    return 1;
  }
  return 0;
}
