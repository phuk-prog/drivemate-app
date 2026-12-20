#pragma once
// PMTiles v3 reader: one file of map tiles (Drivemate-map's display packs and
// the built-in UK overview). Memory-mapped; directories are read on demand and
// the most recent leaf directories are kept.
//
// Layout (https://github.com/protomaps/PMTiles/blob/main/spec/v3/spec.md):
// a 127-byte header, a root directory, JSON metadata, leaf directories, tile
// data. A directory is varint-coded: count, tile id deltas, run lengths,
// lengths, offsets (0 = right after the previous entry). Tile ids run along a
// Hilbert curve within each zoom level.

#include <cstdint>
#include <list>
#include <memory>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

namespace dm::map {

struct TileKey {
  int z = 0, x = 0, y = 0;
  bool operator==(const TileKey& o) const { return z == o.z && x == o.x && y == o.y; }
};
struct TileKeyHash {
  size_t operator()(const TileKey& k) const {
    return (static_cast<size_t>(k.z) << 58) ^ (static_cast<size_t>(k.x) << 29) ^ static_cast<size_t>(k.y);
  }
};

uint64_t tileId(int z, int x, int y);  // PMTiles Hilbert tile id

// Gzip or zlib data to bytes. Throws std::runtime_error when damaged.
std::string inflateBytes(const uint8_t* data, size_t size);

class PmTiles {
 public:
  // From a file, or from part of one (an uncompressed asset inside an APK).
  static std::unique_ptr<PmTiles> open(const std::string& path);
  static std::unique_ptr<PmTiles> openFd(int fd, int64_t offset, int64_t length);  // takes no ownership of fd
  ~PmTiles();

  int minZoom() const { return minZoom_; }
  int maxZoom() const { return maxZoom_; }
  // Bounds in degrees: west, south, east, north.
  double bounds(int i) const { return bounds_[i]; }
  const std::string& metadata() const { return metadata_; }

  // The tile's decompressed bytes (a Mapbox Vector Tile), or false if the file has none.
  bool tile(const TileKey& k, std::string* out) const;

 private:
  PmTiles() = default;
  void readHeader();
  struct Entry {
    uint64_t tileId, offset;
    uint32_t length, runLength;
  };
  std::vector<Entry> directory(uint64_t offset, uint64_t length) const;
  const uint8_t* at(uint64_t offset, uint64_t length) const;

  void* map_ = nullptr;
  size_t mapSize_ = 0;
  const uint8_t* base_ = nullptr;
  uint64_t size_ = 0;
  int ownFd_ = -1;
  uint64_t rootOff_ = 0, rootLen_ = 0, leafOff_ = 0, tileOff_ = 0;
  int internalComp_ = 0, tileComp_ = 0, tileType_ = 0, minZoom_ = 0, maxZoom_ = 0;
  double bounds_[4] = {-180, -85, 180, 85};
  std::string metadata_;
  std::vector<Entry> root_;
  mutable std::mutex leafMutex_;
  mutable std::list<std::pair<uint64_t, std::vector<Entry>>> leaves_;  // most recent first
};

}  // namespace dm::map
