#include "dm/terrain.hpp"

#include <fcntl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

#include <cstring>

namespace dm {
namespace {
template <class T>
T get(const uint8_t* p) {
  T v;
  std::memcpy(&v, p, sizeof v);
  return v;
}
}  // namespace

Terrain::~Terrain() {
  if (map_ && map_ != MAP_FAILED) munmap(map_, size_);
  if (fd_ >= 0) close(fd_);
}

std::shared_ptr<const Terrain> Terrain::open(const std::string& path) {
  auto t = std::shared_ptr<Terrain>(new Terrain());
  t->fd_ = ::open(path.c_str(), O_RDONLY | O_CLOEXEC);
  struct stat st {};
  constexpr size_t kHead = 8 + 4 * 8 + 5 * 4;
  if (t->fd_ < 0 || fstat(t->fd_, &st) != 0 || st.st_size < static_cast<off_t>(kHead)) return nullptr;
  t->size_ = static_cast<size_t>(st.st_size);
  t->map_ = mmap(nullptr, t->size_, PROT_READ, MAP_SHARED, t->fd_, 0);
  if (t->map_ == MAP_FAILED) return nullptr;
  const auto* b = static_cast<const uint8_t*>(t->map_);
  if (std::memcmp(b, "DMHILL01", 8) != 0) return nullptr;
  t->south_ = get<double>(b + 8);
  t->west_ = get<double>(b + 16);
  t->stepN_ = get<double>(b + 24);
  t->stepE_ = get<double>(b + 32);
  t->rows_ = get<int32_t>(b + 40);
  t->cols_ = get<int32_t>(b + 44);
  t->side_ = get<int32_t>(b + 48);
  const int32_t up = get<int32_t>(b + 52);
  t->across_ = get<int32_t>(b + 56);
  if (!(t->stepN_ > 0) || !(t->stepE_ > 0) || t->side_ <= 0 || t->side_ > 4096 || up <= 0 || up > 4096 || t->across_ <= 0 || t->across_ > 4096 ||
      t->rows_ != up * t->side_ || t->cols_ != t->across_ * t->side_) return nullptr;
  const size_t index = static_cast<size_t>(up) * static_cast<size_t>(t->across_) * 4, block = static_cast<size_t>(t->side_) * static_cast<size_t>(t->side_) * 2;
  if (kHead + index > t->size_ || (t->size_ - kHead - index) % block != 0) return nullptr;
  t->blocks_ = static_cast<int32_t>((t->size_ - kHead - index) / block);
  t->index_ = b + kHead;
  t->data_ = t->index_ + index;
  return t;
}

double Terrain::at(int64_t row, int64_t col) const {
  if (row < 0 || col < 0 || row >= rows_ || col >= cols_) return std::nan("");
  const int32_t k = get<int32_t>(index_ + ((row / side_) * across_ + col / side_) * 4);
  if (k < 0 || k >= blocks_) return std::nan("");
  const int16_t v = get<int16_t>(data_ + (static_cast<int64_t>(k) * side_ * side_ + (row % side_) * side_ + col % side_) * 2);
  return v == -32768 ? std::nan("") : v / 4.0;
}

double Terrain::heightM(LatLon p) const {
  const double y = (p.lat - south_) / stepN_, x = (p.lon - west_) / stepE_;
  if (!std::isfinite(y) || !std::isfinite(x) || y < 0 || x < 0) return std::nan("");
  const auto r = static_cast<int64_t>(y), c = static_cast<int64_t>(x);
  const double fy = y - static_cast<double>(r), fx = x - static_cast<double>(c);
  const double a = at(r, c), b = at(r, c + 1), d = at(r + 1, c), e = at(r + 1, c + 1);
  const double h = (a * (1 - fx) + b * fx) * (1 - fy) + (d * (1 - fx) + e * fx) * fy;
  // At the sea's edge: any of them will do.
  if (std::isnan(h))
    for (const double v : {a, b, d, e})
      if (!std::isnan(v)) return v;
  return h;
}

}  // namespace dm
