#include "dm/map/pmtiles.hpp"

#include <fcntl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>
#include <zlib.h>

#include <algorithm>
#include <cstring>
#include <stdexcept>

namespace dm::map {
namespace {

template <class T>
T load(const uint8_t* p) {
  T v;
  std::memcpy(&v, p, sizeof v);
  return v;
}

uint64_t varint(const uint8_t*& p, const uint8_t* end) {
  uint64_t v = 0;
  for (int shift = 0; shift < 64; shift += 7) {
    if (p >= end) throw std::runtime_error("Map file directory is damaged");
    const uint8_t b = *p++;
    v |= static_cast<uint64_t>(b & 0x7F) << shift;
    if (!(b & 0x80)) return v;
  }
  throw std::runtime_error("Map file directory is damaged");
}

// Rotates a quadrant for the Hilbert curve.
void rotate(int64_t n, int64_t& x, int64_t& y, int64_t rx, int64_t ry) {
  if (ry == 0) {
    if (rx == 1) {
      x = n - 1 - x;
      y = n - 1 - y;
    }
    std::swap(x, y);
  }
}

}  // namespace

uint64_t tileId(int z, int x, int y) {
  uint64_t acc = 0;
  for (int t = 0; t < z; ++t) acc += (1ULL << t) * (1ULL << t);
  const int64_t n = 1LL << z;
  int64_t tx = x, ty = y, d = 0;
  for (int64_t s = n / 2; s > 0; s /= 2) {
    const int64_t rx = (tx & s) > 0 ? 1 : 0;
    const int64_t ry = (ty & s) > 0 ? 1 : 0;
    d += s * s * ((3 * rx) ^ ry);
    rotate(n, tx, ty, rx, ry);
  }
  return acc + static_cast<uint64_t>(d);
}

std::string inflateBytes(const uint8_t* data, size_t size) {
  z_stream zs{};
  if (inflateInit2(&zs, 15 + 32) != Z_OK) throw std::runtime_error("Cannot start decompression");
  zs.next_in = const_cast<Bytef*>(data);
  zs.avail_in = static_cast<uInt>(size);
  std::string out;
  char buf[1 << 15];
  int rc;
  do {
    zs.next_out = reinterpret_cast<Bytef*>(buf);
    zs.avail_out = sizeof buf;
    rc = inflate(&zs, Z_NO_FLUSH);
    if (rc != Z_OK && rc != Z_STREAM_END) {
      inflateEnd(&zs);
      throw std::runtime_error("Map data is damaged");
    }
    out.append(buf, sizeof buf - zs.avail_out);
  } while (rc != Z_STREAM_END);
  inflateEnd(&zs);
  return out;
}

std::unique_ptr<PmTiles> PmTiles::open(const std::string& path) {
  const int fd = ::open(path.c_str(), O_RDONLY | O_CLOEXEC);
  if (fd < 0) throw std::runtime_error("Cannot open map file: " + path);
  struct stat st {};
  if (fstat(fd, &st) != 0) {
    ::close(fd);
    throw std::runtime_error("Cannot read map file: " + path);
  }
  auto p = openFd(fd, 0, st.st_size);
  p->ownFd_ = fd;
  return p;
}

std::unique_ptr<PmTiles> PmTiles::openFd(int fd, int64_t offset, int64_t length) {
  std::unique_ptr<PmTiles> p(new PmTiles());
  if (length < 127) throw std::runtime_error("Map file is incomplete");
  // mmap needs a page-aligned offset.
  const int64_t page = sysconf(_SC_PAGESIZE);
  const int64_t aligned = offset - offset % page;
  p->mapSize_ = static_cast<size_t>(length + (offset - aligned));
  p->map_ = mmap(nullptr, p->mapSize_, PROT_READ, MAP_SHARED, fd, aligned);
  if (p->map_ == MAP_FAILED) {
    p->map_ = nullptr;
    throw std::runtime_error("Cannot map map file");
  }
  p->base_ = static_cast<const uint8_t*>(p->map_) + (offset - aligned);
  p->size_ = static_cast<uint64_t>(length);
  madvise(p->map_, p->mapSize_, MADV_RANDOM);
  p->readHeader();
  return p;
}

PmTiles::~PmTiles() {
  if (map_) munmap(map_, mapSize_);
  if (ownFd_ >= 0) ::close(ownFd_);
}

const uint8_t* PmTiles::at(uint64_t offset, uint64_t length) const {
  if (offset > size_ || length > size_ - offset) throw std::runtime_error("Map file is incomplete");
  return base_ + offset;
}

void PmTiles::readHeader() {
  const uint8_t* h = base_;
  if (std::memcmp(h, "PMTiles", 7) != 0 || h[7] != 3) throw std::runtime_error("Not a PMTiles v3 map file");
  rootOff_ = load<uint64_t>(h + 8);
  rootLen_ = load<uint64_t>(h + 16);
  const uint64_t metaOff = load<uint64_t>(h + 24), metaLen = load<uint64_t>(h + 32);
  leafOff_ = load<uint64_t>(h + 40);
  tileOff_ = load<uint64_t>(h + 56);
  internalComp_ = h[97];
  tileComp_ = h[98];
  tileType_ = h[99];
  minZoom_ = h[100];
  maxZoom_ = h[101];
  bounds_[0] = load<int32_t>(h + 102) / 1e7;
  bounds_[1] = load<int32_t>(h + 106) / 1e7;
  bounds_[2] = load<int32_t>(h + 110) / 1e7;
  bounds_[3] = load<int32_t>(h + 114) / 1e7;
  if (tileType_ != 1) throw std::runtime_error("Map file does not hold vector tiles");
  if (internalComp_ != 1 && internalComp_ != 2) throw std::runtime_error("Unsupported map file compression");
  if (tileComp_ != 1 && tileComp_ != 2) throw std::runtime_error("Unsupported map tile compression");
  const uint8_t* m = at(metaOff, metaLen);
  metadata_ = internalComp_ == 2 ? inflateBytes(m, metaLen) : std::string(reinterpret_cast<const char*>(m), metaLen);
  root_ = directory(rootOff_, rootLen_);
}

std::vector<PmTiles::Entry> PmTiles::directory(uint64_t offset, uint64_t length) const {
  const uint8_t* raw = at(offset, length);
  std::string bytes = internalComp_ == 2 ? inflateBytes(raw, length)
                                         : std::string(reinterpret_cast<const char*>(raw), length);
  const uint8_t* p = reinterpret_cast<const uint8_t*>(bytes.data());
  const uint8_t* end = p + bytes.size();
  const uint64_t n = varint(p, end);
  if (n > 10'000'000) throw std::runtime_error("Map file directory is damaged");
  std::vector<Entry> e(n);
  uint64_t id = 0;
  for (auto& x : e) x.tileId = id += varint(p, end);
  for (auto& x : e) x.runLength = static_cast<uint32_t>(varint(p, end));
  for (auto& x : e) x.length = static_cast<uint32_t>(varint(p, end));
  for (size_t i = 0; i < n; ++i) {
    const uint64_t v = varint(p, end);
    e[i].offset = (v == 0 && i > 0) ? e[i - 1].offset + e[i - 1].length : v - 1;
  }
  return e;
}

bool PmTiles::tile(const TileKey& k, std::string* out) const {
  if (k.z < minZoom_ || k.z > maxZoom_) return false;
  const uint64_t id = tileId(k.z, k.x, k.y);
  const std::vector<Entry>* dir = &root_;
  std::vector<Entry> local;
  for (int depth = 0; depth < 4; ++depth) {
    // The last entry whose tile id is at or before ours.
    auto it = std::upper_bound(dir->begin(), dir->end(), id, [](uint64_t v, const Entry& e) { return v < e.tileId; });
    if (it == dir->begin()) return false;
    const Entry& e = *(it - 1);
    if (e.runLength > 0) {
      if (id >= e.tileId + e.runLength) return false;
      const uint8_t* d = at(tileOff_ + e.offset, e.length);
      *out = tileComp_ == 2 ? inflateBytes(d, e.length) : std::string(reinterpret_cast<const char*>(d), e.length);
      return true;
    }
    // A leaf directory.
    const uint64_t key = e.offset;
    {
      std::lock_guard<std::mutex> lock(leafMutex_);
      auto hit = std::find_if(leaves_.begin(), leaves_.end(), [&](const auto& p) { return p.first == key; });
      if (hit != leaves_.end()) {
        leaves_.splice(leaves_.begin(), leaves_, hit);
        local = leaves_.front().second;
      } else {
        local = directory(leafOff_ + e.offset, e.length);
        leaves_.emplace_front(key, local);
        if (leaves_.size() > 64) leaves_.pop_back();
      }
    }
    dir = &local;
  }
  return false;
}

}  // namespace dm::map
