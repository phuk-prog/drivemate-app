#include "dm/data_delta.hpp"

#include <fcntl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>
#include <zlib.h>

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstring>
#include <string_view>
#include <unordered_map>
#include <vector>

#include "dm/gzip_same.hpp"
#include "dm/map/slim.hpp"
#include "dm/map/pmtiles.hpp"
#include "dm/routing_core.hpp"  // RoutingError

namespace dm {
namespace {

constexpr char kMagic[] = "DMDELTA1";
constexpr size_t kMaxRaw = size_t{1} << 30;  // more than this is not a small update
constexpr size_t kCoreHead = 56, kWaysHead = 72 + 32;

[[noreturn]] void damaged() { throw RoutingError("The map update is damaged"); }

template <class T>
T load(const uint8_t* p) {
  T v;
  std::memcpy(&v, p, sizeof v);
  return v;
}
template <class T>
void store(uint8_t* p, T v) {
  std::memcpy(p, &v, sizeof v);
}

// ---------------------------------------------------------------- files

class Mapped {
 public:
  explicit Mapped(const std::string& path) {
    fd_ = ::open(path.c_str(), O_RDONLY | O_CLOEXEC);
    struct stat st {};
    if (fd_ < 0 || fstat(fd_, &st) != 0 || st.st_size <= 0) {
      if (fd_ >= 0) close(fd_);
      throw RoutingError("Cannot read " + path);
    }
    size = static_cast<size_t>(st.st_size);
    void* m = mmap(nullptr, size, PROT_READ, MAP_SHARED, fd_, 0);
    if (m == MAP_FAILED) {
      close(fd_);
      throw RoutingError("Cannot map " + path);
    }
    data = static_cast<const uint8_t*>(m);
  }
  ~Mapped() {
    munmap(const_cast<uint8_t*>(data), size);
    close(fd_);
  }
  Mapped(const Mapped&) = delete;
  Mapped& operator=(const Mapped&) = delete;

  const uint8_t* data = nullptr;
  size_t size = 0;

 private:
  int fd_ = -1;
};

// The file being written. Removed again unless keep() is called.
class Output {
 public:
  Output(const std::string& path, size_t bytes) : path_(path), size(bytes) {
    fd_ = ::open(path.c_str(), O_RDWR | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);
    if (fd_ < 0) throw RoutingError("Cannot write " + path);
    // Ask for the space now: running out later would crash a mapped write.
    if (posix_fallocate(fd_, 0, static_cast<off_t>(bytes)) != 0) {
      close(fd_);
      unlink(path.c_str());
      throw RoutingError("Not enough space for the map update");
    }
    void* m = mmap(nullptr, bytes, PROT_READ | PROT_WRITE, MAP_SHARED, fd_, 0);
    if (m == MAP_FAILED) {
      close(fd_);
      unlink(path.c_str());
      throw RoutingError("Cannot write " + path);
    }
    data = static_cast<uint8_t*>(m);
  }
  ~Output() {
    munmap(data, size);
    close(fd_);
    if (!keep_) unlink(path_.c_str());
  }
  Output(const Output&) = delete;
  Output& operator=(const Output&) = delete;

  void keep() {
    if (msync(data, size, MS_SYNC) != 0) throw RoutingError("Cannot save the map update");
    keep_ = true;
  }

 private:
  std::string path_;
  int fd_ = -1;
  bool keep_ = false;

 public:
  uint8_t* data = nullptr;
  size_t size = 0;
};

// ---------------------------------------------------------------- the delta's own numbers

uint64_t zig(int64_t v) { return (static_cast<uint64_t>(v) << 1) ^ static_cast<uint64_t>(v >> 63); }
int64_t zag(uint64_t v) { return static_cast<int64_t>(v >> 1) ^ -static_cast<int64_t>(v & 1); }

struct Writer {
  std::vector<uint8_t> out;
  void num(uint64_t v) {
    while (v >= 0x80) {
      out.push_back(static_cast<uint8_t>(v | 0x80));
      v >>= 7;
    }
    out.push_back(static_cast<uint8_t>(v));
  }
  void diff(int64_t v) { num(zig(v)); }
  void bytes(const uint8_t* p, size_t n) { out.insert(out.end(), p, p + n); }
};

struct Reader {
  const uint8_t* p;
  const uint8_t* end;
  uint64_t num() {
    uint64_t v = 0;
    for (int shift = 0; shift < 64; shift += 7) {
      if (p == end) damaged();
      const uint8_t b = *p++;
      v |= static_cast<uint64_t>(b & 0x7F) << shift;
      if (!(b & 0x80)) return v;
    }
    damaged();
  }
  int64_t diff() { return zag(num()); }
  // A count or position that must not pass `limit`.
  uint32_t upTo(uint64_t limit) {
    const uint64_t v = num();
    if (v > limit) damaged();
    return static_cast<uint32_t>(v);
  }
  const uint8_t* bytes(size_t n) {
    if (static_cast<size_t>(end - p) < n) damaged();
    const uint8_t* at = p;
    p += n;
    return at;
  }
};

void save(const std::string& path, const std::vector<uint8_t>& raw) {
  if (raw.size() > kMaxRaw) throw RoutingError("Too much has changed for a small update");
  gzFile f = gzopen(path.c_str(), "wb9");
  if (!f) throw RoutingError("Cannot write " + path);
  size_t at = 0;
  while (at < raw.size()) {
    const auto n = static_cast<unsigned>(std::min<size_t>(raw.size() - at, 1 << 20));
    if (gzwrite(f, raw.data() + at, n) != static_cast<int>(n)) {
      gzclose(f);
      throw RoutingError("Cannot write " + path);
    }
    at += n;
  }
  if (gzclose(f) != Z_OK) throw RoutingError("Cannot write " + path);
}

std::vector<uint8_t> open(const std::string& path) {
  gzFile f = gzopen(path.c_str(), "rb");
  if (!f) throw RoutingError("Cannot read " + path);
  std::vector<uint8_t> raw;
  size_t have = 0;
  int n = 0;
  do {
    raw.resize(have + (1 << 20));
    n = gzread(f, raw.data() + have, 1 << 20);
    if (n > 0) have += static_cast<size_t>(n);
  } while (n > 0 && have <= kMaxRaw);
  const bool whole = gzclose(f) == Z_OK && n == 0;
  if (!whole) damaged();
  raw.resize(have);
  return raw;
}

// ---------------------------------------------------------------- rows that are the same

// A list of rows made from an old list: stretches of old rows, and new rows between.
struct Run {
  uint32_t count;
  int64_t old;  // first old row, or -1 for new rows
};

uint64_t mix(uint64_t h, uint64_t v) {
  h ^= v + 0x9e3779b97f4a7c15ULL + (h << 6) + (h >> 2);
  return h * 0xff51afd7ed558ccdULL;
}
uint64_t hashBytes(const uint8_t* p, size_t n) {
  uint64_t h = n;
  for (; n >= 8; p += 8, n -= 8) h = mix(h, load<uint64_t>(p));
  uint64_t last = 0;
  std::memcpy(&last, p, n);
  return mix(h, last);
}

// Finds the stretches. An old row is used once, so old rows can be renumbered.
// `same` settles rows whose hashes agree.
template <class Same>
std::vector<Run> findRuns(const std::vector<uint64_t>& old, const std::vector<uint64_t>& now, Same same) {
  std::unordered_map<uint64_t, uint32_t> first;
  first.reserve(old.size());
  std::vector<uint32_t> next(old.size(), UINT32_MAX);
  for (size_t i = old.size(); i-- > 0;) {
    auto [it, fresh] = first.try_emplace(old[i], static_cast<uint32_t>(i));
    if (!fresh) {
      next[i] = it->second;
      it->second = static_cast<uint32_t>(i);
    }
  }
  std::vector<char> used(old.size(), 0);
  std::vector<Run> runs;
  size_t expect = 0;
  auto fits = [&](size_t o, size_t n) { return o < old.size() && !used[o] && old[o] == now[n] && same(o, n); };
  for (size_t n = 0; n < now.size(); ++n) {
    int64_t found = -1;
    if (fits(expect, n)) {
      found = static_cast<int64_t>(expect);
    } else if (const auto it = first.find(now[n]); it != first.end()) {
      for (uint32_t o = it->second; o != UINT32_MAX; o = next[o])
        if (fits(o, n)) {
          found = o;
          break;
        }
    }
    if (found >= 0) {
      used[static_cast<size_t>(found)] = 1;
      expect = static_cast<size_t>(found) + 1;
    }
    if (!runs.empty() && (found < 0 ? runs.back().old < 0 : runs.back().old >= 0 && runs.back().old + runs.back().count == found))
      ++runs.back().count;
    else
      runs.push_back({1, found});
  }
  return runs;
}

void writeRuns(Writer& w, const std::vector<Run>& runs) {
  w.num(runs.size());
  int64_t expect = 0;
  for (const Run& r : runs) {
    w.num(static_cast<uint64_t>(r.count) << 1 | (r.old < 0 ? 0 : 1));
    if (r.old >= 0) {
      w.diff(r.old - expect);
      expect = r.old + r.count;
    }
  }
}

std::vector<Run> readRuns(Reader& in, uint64_t oldRows, uint64_t newRows) {
  std::vector<Run> runs(in.upTo(newRows));
  int64_t expect = 0;
  uint64_t total = 0;
  for (Run& r : runs) {
    const uint64_t v = in.num();
    if ((v >> 1) > newRows - total) damaged();
    r.count = static_cast<uint32_t>(v >> 1);
    total += r.count;
    r.old = -1;
    if (v & 1) {
      r.old = expect + in.diff();
      if (r.old < 0 || static_cast<uint64_t>(r.old) + r.count > oldRows) damaged();
      expect = r.old + r.count;
    }
  }
  if (total != newRows) damaged();
  return runs;
}

// New number of each old row, -1 when it is gone.
std::vector<int32_t> renumbered(const std::vector<Run>& runs, size_t oldRows) {
  std::vector<int32_t> to(oldRows, -1);
  int32_t n = 0;
  for (const Run& r : runs) {
    if (r.old >= 0)
      for (uint32_t i = 0; i < r.count; ++i) to[static_cast<size_t>(r.old) + i] = n + static_cast<int32_t>(i);
    n += static_cast<int32_t>(r.count);
  }
  return to;
}

// A sorted list of 64-bit ids: what went and what came.
void writeIds(Writer& w, const uint8_t* old, size_t oldCount, const uint8_t* now, size_t nowCount) {
  std::vector<uint64_t> gone, came;
  size_t o = 0, n = 0, lastGone = 0;
  int64_t lastCame = 0;
  Writer g, c;
  size_t goneCount = 0, cameCount = 0;
  while (o < oldCount || n < nowCount) {
    const int64_t a = o < oldCount ? load<int64_t>(old + o * 8) : INT64_MAX;
    const int64_t b = n < nowCount ? load<int64_t>(now + n * 8) : INT64_MAX;
    if (o < oldCount && n < nowCount && a == b) {
      ++o;
      ++n;
    } else if (n >= nowCount || (o < oldCount && a < b)) {
      g.num(o - lastGone);
      lastGone = o++;
      ++goneCount;
    } else {
      c.diff(b - lastCame);
      lastCame = b;
      ++n;
      ++cameCount;
    }
  }
  w.num(goneCount);
  w.bytes(g.out.data(), g.out.size());
  w.num(cameCount);
  w.bytes(c.out.data(), c.out.size());
}

// Writes the new list to `now`; from[i] gets the old position of each, or -1.
void readIds(Reader& in, const uint8_t* old, size_t oldCount, uint8_t* now, size_t nowCount, std::vector<int32_t>* from) {
  std::vector<uint32_t> gone(in.upTo(oldCount));
  size_t at = 0;
  for (uint32_t& g : gone) {
    at += in.num();
    if (at >= oldCount) damaged();
    g = static_cast<uint32_t>(at);
  }
  std::vector<int64_t> came(in.upTo(nowCount));
  int64_t id = 0;
  for (int64_t& c : came) c = id += in.diff();
  if (oldCount - gone.size() + came.size() != nowCount) damaged();
  from->assign(nowCount, -1);
  size_t o = 0, g = 0, c = 0;
  for (size_t n = 0; n < nowCount; ++n) {
    while (g < gone.size() && gone[g] == o) {
      ++o;
      ++g;
    }
    const bool haveOld = o < oldCount;
    const int64_t a = haveOld ? load<int64_t>(old + o * 8) : 0;
    if (c < came.size() && (!haveOld || came[c] < a)) {
      store(now + n * 8, came[c++]);
    } else {
      if (!haveOld) damaged();
      store(now + n * 8, a);
      (*from)[n] = static_cast<int32_t>(o++);
    }
  }
}

std::vector<int32_t> joinIds(const uint8_t* old, size_t oldCount, const uint8_t* now, size_t nowCount) {
  std::vector<int32_t> from(nowCount, -1);
  size_t o = 0;
  for (size_t n = 0; n < nowCount; ++n) {
    const int64_t id = load<int64_t>(now + n * 8);
    while (o < oldCount && load<int64_t>(old + o * 8) < id) ++o;
    if (o < oldCount && load<int64_t>(old + o * 8) == id) from[n] = static_cast<int32_t>(o++);
  }
  return from;
}

// Values that can mostly be worked out: only the wrong guesses are kept.
class Corrections {
 public:
  void check(int64_t guess, int64_t value) {
    if (guess == value) {
      ++gap_;
      return;
    }
    w_.num(gap_);
    w_.diff(value - guess);
    gap_ = 0;
    ++count_;
  }
  void finish(Writer& w) {
    w.num(count_);
    w.bytes(w_.out.data(), w_.out.size());
  }

 private:
  Writer w_;
  uint64_t gap_ = 0, count_ = 0;
};
class Corrected {
 public:
  explicit Corrected(Reader& in) : in_(in), left_(in.num()) { advance(); }
  int64_t value(int64_t guess) {
    if (!pending_) return guess;
    if (gap_ > 0) {
      --gap_;
      return guess;
    }
    const int64_t v = guess + by_;
    advance();
    return v;
  }
  void finish() const {
    if (pending_) damaged();
  }

 private:
  void advance() {
    pending_ = left_ > 0;
    if (!pending_) return;
    --left_;
    gap_ = in_.num();
    by_ = in_.diff();
  }
  Reader& in_;
  uint64_t left_, gap_ = 0;
  int64_t by_ = 0;
  bool pending_ = false;
};

// ---------------------------------------------------------------- the routing core

struct Core {
  uint32_t segments = 0, points = 0, ways = 0, up = 0, down = 0, cells = 0, cellEntries = 0, copies = 0, parts = 0, moves = 0;
  uint64_t states = 0, size = 0;
  int32_t baseLat = 0, baseLon = 0;
  uint64_t atSegments = 0, atPoints = 0, atWays = 0, atCopies = 0, atPart = 0, atPartSizes = 0, atFirst[3]{}, atArcs[3]{},
           atCellKeys = 0, atCellFirst = 0, atCellSegments = 0;

  // `parts` and `moves` are written inside the file, so they are given.
  static Core layout(const uint8_t* head, uint32_t parts, uint32_t moves) {
    if (std::memcmp(head, "DMCORE04", 8) != 0) throw RoutingError("Small updates need routing format 4");
    Core c;
    const uint8_t* h = head + 8;
    c.segments = load<uint32_t>(h);
    c.points = load<uint32_t>(h + 4);
    c.ways = load<uint32_t>(h + 8);
    c.up = load<uint32_t>(h + 12);
    c.down = load<uint32_t>(h + 16);
    c.cells = load<uint32_t>(h + 20);
    c.cellEntries = load<uint32_t>(h + 24);
    c.copies = load<uint32_t>(h + 32);
    c.baseLat = load<int32_t>(h + 36);
    c.baseLon = load<int32_t>(h + 40);
    c.states = uint64_t{c.segments} * 2 + c.copies;
    c.parts = parts;
    c.moves = moves;
    uint64_t at = kCoreHead;
    auto take = [&](uint64_t bytes) {
      const uint64_t here = at;
      at += bytes;
      return here;
    };
    c.atSegments = take((uint64_t{c.segments} + 1) * 20);
    c.atPoints = take(uint64_t{c.points} * 12);
    c.atWays = take(uint64_t{c.ways} * 8);
    c.atCopies = take(uint64_t{c.copies} * 4);
    c.atPart = take(c.states * 4);
    c.atPartSizes = take(4 + uint64_t{parts} * 4) + 4;
    const uint64_t arcs[3] = {uint64_t{c.up} * 12, uint64_t{c.down} * 12, uint64_t{moves} * 8};
    for (int i = 0; i < 3; ++i) {
      c.atFirst[i] = take((c.states + 1) * 4);
      c.atArcs[i] = take(arcs[i]);
    }
    c.atCellKeys = take(uint64_t{c.cells} * 8);
    c.atCellFirst = take((uint64_t{c.cells} + 1) * 4);
    c.atCellSegments = take(uint64_t{c.cellEntries} * 4);
    c.size = at;
    return c;
  }
  static Core read(const Mapped& f) {
    if (f.size < kCoreHead) throw RoutingError("Routing core is incomplete");
    Core c = layout(f.data, 0, 0);
    if (c.atPartSizes > f.size) throw RoutingError("Routing core is incomplete");
    const uint32_t parts = load<uint32_t>(f.data + c.atPartSizes - 4);
    c = layout(f.data, parts, 0);
    if (c.atArcs[2] > f.size) throw RoutingError("Routing core is incomplete");
    c = layout(f.data, parts, load<uint32_t>(f.data + c.atArcs[2] - 4));
    if (c.size != f.size) throw RoutingError("Routing core is incomplete");
    return c;
  }
};

struct Point {
  int32_t lat, lon;
  int64_t node;
};
Point point(const uint8_t* p, const Core& c) {
  const uint64_t lo = load<uint64_t>(p);
  return {c.baseLat + static_cast<int32_t>(lo & 0xFFFFFF), c.baseLon + static_cast<int32_t>((lo >> 24) & 0xFFFFFF),
          static_cast<int64_t>((lo >> 48) | (static_cast<uint64_t>(load<uint32_t>(p + 8)) << 16))};
}
void putPoint(uint8_t* p, const Core& c, const Point& v) {
  const int64_t lat = int64_t{v.lat} - c.baseLat, lon = int64_t{v.lon} - c.baseLon;
  if (lat < 0 || lat >= (1 << 24) || lon < 0 || lon >= (1 << 24)) damaged();
  const auto id = static_cast<uint64_t>(v.node);
  store(p, static_cast<uint64_t>(lat) | static_cast<uint64_t>(lon) << 24 | id << 48);
  store(p + 8, static_cast<uint32_t>(id >> 16));
}

// An arc or a move, with the same fields for both.
struct Arc {
  int64_t to = 0, weight = 0, mid = -1, flags = 0;
  bool operator==(const Arc&) const = default;
};
Arc arc(const uint8_t* p, int table) {
  Arc a{load<uint32_t>(p), load<uint32_t>(p + 4), -1, 0};
  if (table < 2) {
    const uint32_t m = load<uint32_t>(p + 8);
    a.mid = static_cast<int64_t>(m & 0x1FFFFFF) - 1;
    a.flags = m >> 25;
  }
  return a;
}
void putArc(uint8_t* p, int table, const Arc& a) {
  store(p, static_cast<uint32_t>(a.to));
  store(p + 4, static_cast<uint32_t>(a.weight));
  if (table < 2) store(p + 8, static_cast<uint32_t>(a.mid + 1) | static_cast<uint32_t>(a.flags) << 25);
}

// Old state numbers in the new file, and the other way about.
struct States {
  uint32_t oldSegments, newSegments;
  std::vector<int32_t> segmentTo, copyTo;      // old -> new
  std::vector<Run> segmentRuns, copyRuns;      // new -> old
  int64_t to(int64_t old) const {
    if (old < 0) return old;
    if (old < int64_t{oldSegments} * 2) {
      const int32_t s = segmentTo[static_cast<size_t>(old >> 1)];
      return s < 0 ? -2 : int64_t{s} * 2 + (old & 1);
    }
    const auto c = static_cast<size_t>(old - int64_t{oldSegments} * 2);
    if (c >= copyTo.size() || copyTo[c] < 0) return -2;  // -2: no longer there
    return int64_t{newSegments} * 2 + copyTo[c];
  }
  Arc to(Arc a) const {
    a.to = to(a.to);
    a.mid = to(a.mid);
    return a;
  }
  // Calls f(newState, oldState or -1) for every state in order.
  template <class F>
  void each(F f) const {
    int64_t n = 0;
    for (const Run& r : segmentRuns)
      for (int64_t i = 0; i < int64_t{r.count} * 2; ++i, ++n) f(n, r.old < 0 ? int64_t{-1} : r.old * 2 + i);
    for (const Run& r : copyRuns)
      for (int64_t i = 0; i < r.count; ++i, ++n) f(n, r.old < 0 ? int64_t{-1} : int64_t{oldSegments} * 2 + r.old + i);
  }
};

void makeCore(const Mapped& of, const Mapped& nf, Writer& w) {
  const Core o = Core::read(of), n = Core::read(nf);
  w.bytes(nf.data, kCoreHead);
  w.num(n.parts);
  w.num(n.moves);

  // The roads: same way, points, times and rules.
  auto segment = [](const Mapped& f, const Core& c, size_t i) { return f.data + c.atSegments + i * 20; };
  auto wayOf = [&](const Mapped& f, const Core& c, size_t i) {
    return load<int64_t>(f.data + c.atWays + uint64_t{load<uint32_t>(segment(f, c, i) + 4)} * 8);
  };
  auto sizeOf = [&](const Mapped& f, const Core& c, size_t i) {
    return load<uint32_t>(segment(f, c, i + 1)) - load<uint32_t>(segment(f, c, i));
  };
  auto pointAt = [&](const Mapped& f, const Core& c, size_t i, uint32_t k) {
    return point(f.data + c.atPoints + uint64_t{load<uint32_t>(segment(f, c, i)) + k} * 12, c);
  };
  auto hashes = [&](const Mapped& f, const Core& c) {
    std::vector<uint64_t> h(c.segments);
    for (size_t i = 0; i < c.segments; ++i) {
      uint64_t v = mix(static_cast<uint64_t>(wayOf(f, c, i)), hashBytes(segment(f, c, i) + 8, 12));
      for (uint32_t k = 0, e = sizeOf(f, c, i); k < e; ++k) {
        const Point p = pointAt(f, c, i, k);
        v = mix(mix(mix(v, static_cast<uint32_t>(p.lat)), static_cast<uint32_t>(p.lon)), static_cast<uint64_t>(p.node));
      }
      h[i] = v;
    }
    return h;
  };
  States st{o.segments, n.segments, {}, {}, {}, {}};
  st.segmentRuns = findRuns(hashes(of, o), hashes(nf, n), [&](size_t a, size_t b) {
    if (wayOf(of, o, a) != wayOf(nf, n, b) || std::memcmp(segment(of, o, a) + 8, segment(nf, n, b) + 8, 12) != 0 ||
        sizeOf(of, o, a) != sizeOf(nf, n, b))
      return false;
    for (uint32_t k = 0, e = sizeOf(nf, n, b); k < e; ++k) {
      const Point p = pointAt(of, o, a, k), q = pointAt(nf, n, b, k);
      if (p.lat != q.lat || p.lon != q.lon || p.node != q.node) return false;
    }
    return true;
  });
  st.segmentTo = renumbered(st.segmentRuns, o.segments);
  writeIds(w, of.data + o.atWays, o.ways, nf.data + n.atWays, n.ways);
  writeRuns(w, st.segmentRuns);
  size_t at = 0;
  Point last{0, 0, 0};
  for (const Run& r : st.segmentRuns) {
    for (size_t i = at; r.old < 0 && i < at + r.count; ++i) {
      const uint8_t* s = segment(nf, n, i);
      const uint32_t count = sizeOf(nf, n, i);
      w.num(count);
      w.num(load<uint32_t>(s + 4));
      w.num(load<uint32_t>(s + 8));
      w.num(load<uint32_t>(s + 12));
      w.num(load<uint32_t>(s + 16));
      for (uint32_t k = 0; k < count; ++k) {
        const Point p = pointAt(nf, n, i, k);
        w.diff(int64_t{p.lat} - last.lat);
        w.diff(int64_t{p.lon} - last.lon);
        w.diff(p.node - last.node);
        last = p;
      }
    }
    at += r.count;
  }

  // Copies of states (turn rules over several roads): the same when they stand on the same road and allow the same moves.
  auto first = [](const Mapped& f, const Core& c, int table, uint64_t i) { return load<uint32_t>(f.data + c.atFirst[table] + i * 4); };
  auto copyHash = [&](const Mapped& f, const Core& c, bool old) {
    std::vector<uint64_t> h(c.copies);
    auto name = [&](int64_t s) {  // as the new file numbers it; a copy by the state it stands on
      const int64_t base = int64_t{c.segments} * 2;
      const bool copy = s >= base;
      if (copy) s = load<uint32_t>(f.data + c.atCopies + static_cast<uint64_t>(s - base) * 4);
      return static_cast<uint64_t>(old ? st.to(s) : s) * 2 + (copy ? 1 : 0);
    };
    for (size_t i = 0; i < c.copies; ++i) {
      const uint64_t s = uint64_t{c.segments} * 2 + i;
      uint64_t v = name(static_cast<int64_t>(s));
      for (uint32_t k = first(f, c, 2, s); k < first(f, c, 2, s + 1); ++k) {
        const Arc a = arc(f.data + c.atArcs[2] + uint64_t{k} * 8, 2);
        v = mix(mix(v, name(a.to)), static_cast<uint64_t>(a.weight));
      }
      h[i] = v;
    }
    return h;
  };
  auto baseOf = [](const Mapped& f, const Core& c, size_t i) { return load<uint32_t>(f.data + c.atCopies + i * 4); };
  st.copyRuns = findRuns(copyHash(of, o, true), copyHash(nf, n, false),
                         [&](size_t a, size_t b) { return st.to(baseOf(of, o, a)) == baseOf(nf, n, b); });
  st.copyTo = renumbered(st.copyRuns, o.copies);
  writeRuns(w, st.copyRuns);
  at = 0;
  for (const Run& r : st.copyRuns) {
    for (size_t i = at; r.old < 0 && i < at + r.count; ++i) w.num(baseOf(nf, n, i));
    at += r.count;
  }

  // The connected part each state is in: parts are renumbered too.
  {
    std::vector<int64_t> partTo(o.parts, -1);
    int64_t lastOld = 0, lastNew = 0;
    Corrections c;
    st.each([&](int64_t s, int64_t from) {
      const int64_t value = load<uint32_t>(nf.data + n.atPart + static_cast<uint64_t>(s) * 4);
      if (from < 0) {
        c.check(lastNew, value);
        return;
      }
      const uint32_t part = load<uint32_t>(of.data + o.atPart + static_cast<uint64_t>(from) * 4);
      c.check(partTo[part] >= 0 ? partTo[part] : lastNew + part - lastOld, value);
      partTo[part] = value;
      lastOld = part;
      lastNew = value;
    });
    c.finish(w);
  }

  // Arcs up and down the hierarchy, and moves: the lists that differ.
  std::vector<Arc> before, now;
  for (int table = 0; table < 3; ++table) {
    const uint64_t bytes = table < 2 ? 12 : 8;
    Writer lists;
    uint64_t gap = 0, changed = 0;
    st.each([&](int64_t s, int64_t from) {
      before.clear();
      now.clear();
      if (from >= 0)
        for (uint64_t k = first(of, o, table, static_cast<uint64_t>(from)), e = first(of, o, table, static_cast<uint64_t>(from) + 1); k < e; ++k)
          before.push_back(st.to(arc(of.data + o.atArcs[table] + k * bytes, table)));
      for (uint64_t k = first(nf, n, table, static_cast<uint64_t>(s)), e = first(nf, n, table, static_cast<uint64_t>(s) + 1); k < e; ++k)
        now.push_back(arc(nf.data + n.atArcs[table] + k * bytes, table));
      if (before == now) {
        ++gap;
        return;
      }
      ++changed;
      lists.num(gap);
      gap = 0;
      lists.num(now.size());
      int64_t expect = 0;
      for (const Arc& a : now) {
        int64_t whole = -1, near = -1;
        for (size_t j = 0; j < before.size(); ++j) {
          if (before[j] == a) {
            whole = static_cast<int64_t>(j);
            break;
          }
          if (near < 0 && before[j].to == a.to && before[j].flags == a.flags) near = static_cast<int64_t>(j);
        }
        if (whole >= 0) {
          lists.num(zig(whole - expect) + 2);
          expect = whole + 1;
        } else if (near >= 0) {  // the same arc with another weight or middle
          const Arc& b = before[static_cast<size_t>(near)];
          lists.num(1);
          lists.diff(near - expect);
          lists.diff(a.weight - b.weight);
          lists.num(a.mid == b.mid ? 0 : zig(a.mid - s) + 1);
          expect = near + 1;
        } else {
          lists.num(0);
          lists.diff(a.to - s);
          lists.num(static_cast<uint64_t>(a.weight));
          if (table < 2) {
            lists.num(a.mid < 0 ? 0 : zig(a.mid - s) + 1);
            lists.num(static_cast<uint64_t>(a.flags));
          }
        }
      }
    });
    w.num(changed);
    w.bytes(lists.out.data(), lists.out.size());
  }

  // The squares of the map and the roads in each.
  writeIds(w, of.data + o.atCellKeys, o.cells, nf.data + n.atCellKeys, n.cells);
  const auto from = joinIds(of.data + o.atCellKeys, o.cells, nf.data + n.atCellKeys, n.cells);
  Writer lists;
  uint64_t gap = 0, changed = 0;
  std::vector<int64_t> was, is;
  for (size_t c = 0; c < n.cells; ++c) {
    was.clear();
    is.clear();
    if (from[c] >= 0) {
      const uint8_t* f = of.data + o.atCellFirst + static_cast<uint64_t>(from[c]) * 4;
      for (uint32_t k = load<uint32_t>(f); k < load<uint32_t>(f + 4); ++k) {
        const int32_t s = st.segmentTo[load<uint32_t>(of.data + o.atCellSegments + uint64_t{k} * 4)];
        if (s >= 0) was.push_back(s);
      }
    }
    const uint8_t* f = nf.data + n.atCellFirst + c * 4;
    for (uint32_t k = load<uint32_t>(f); k < load<uint32_t>(f + 4); ++k)
      is.push_back(load<uint32_t>(nf.data + n.atCellSegments + uint64_t{k} * 4));
    if (was == is) {
      ++gap;
      continue;
    }
    ++changed;
    lists.num(gap);
    gap = 0;
    lists.num(is.size());
    int64_t before2 = 0;
    for (int64_t s : is) {
      lists.diff(s - before2);
      before2 = s;
    }
  }
  w.num(changed);
  w.bytes(lists.out.data(), lists.out.size());
}

// Where the lists that differ are, as they are read.
class Changed {
 public:
  explicit Changed(Reader& in) : in_(in), left_(in.num()) { advance(); }
  bool here() {
    if (!pending_) return false;
    if (gap_ > 0) {
      --gap_;
      return false;
    }
    return true;
  }
  void advance() {
    pending_ = left_ > 0;
    if (!pending_) return;
    --left_;
    gap_ = in_.num();
  }
  void finish() const {
    if (pending_) damaged();
  }

 private:
  Reader& in_;
  uint64_t left_, gap_ = 0;
  bool pending_ = false;
};

struct Stopped {};

bool applyCore(const Mapped& of, Reader& in, const std::string& path, const std::function<bool(double)>& progress) {
  const Core o = Core::read(of);
  const uint8_t* head = in.bytes(kCoreHead);
  const uint32_t parts = in.upTo(UINT32_MAX), moves = in.upTo(UINT32_MAX);
  const Core n = Core::layout(head, parts, moves);
  if (n.size > uint64_t{1} << 34 || n.states >= (1u << 25)) damaged();
  Output out(path, n.size);
  std::memcpy(out.data, head, kCoreHead);
  auto step = [&](double f) {
    if (progress && !progress(f)) throw Stopped{};
  };

  std::vector<int32_t> wayFrom;
  readIds(in, of.data + o.atWays, o.ways, out.data + n.atWays, n.ways, &wayFrom);
  std::vector<int32_t> wayTo(o.ways, -1);
  for (size_t i = 0; i < wayFrom.size(); ++i)
    if (wayFrom[i] >= 0) wayTo[static_cast<size_t>(wayFrom[i])] = static_cast<int32_t>(i);

  States st{o.segments, n.segments, {}, {}, {}, {}};
  st.segmentRuns = readRuns(in, o.segments, n.segments);
  st.segmentTo = renumbered(st.segmentRuns, o.segments);
  uint64_t seg = 0, pt = 0;
  Point last{0, 0, 0};
  auto newPoint = [&](const Point& p) {
    if (pt >= n.points) damaged();
    putPoint(out.data + n.atPoints + pt++ * 12, n, p);
  };
  for (const Run& r : st.segmentRuns)
    for (uint32_t i = 0; i < r.count; ++i, ++seg) {
      uint8_t* to = out.data + n.atSegments + seg * 20;
      store(to, static_cast<uint32_t>(pt));
      if (r.old >= 0) {
        const uint8_t* from = of.data + o.atSegments + (static_cast<uint64_t>(r.old) + i) * 20;
        const uint32_t way = load<uint32_t>(from + 4);
        if (way >= o.ways || wayTo[way] < 0) damaged();
        store(to + 4, static_cast<uint32_t>(wayTo[way]));
        std::memcpy(to + 8, from + 8, 12);
        for (uint64_t k = load<uint32_t>(from), e = load<uint32_t>(from + 20); k < e && k < o.points; ++k)
          newPoint(point(of.data + o.atPoints + k * 12, o));
      } else {
        const uint32_t count = in.upTo(n.points);
        store(to + 4, in.upTo(n.ways));
        store(to + 8, in.upTo(UINT32_MAX));
        store(to + 12, in.upTo(UINT32_MAX));
        store(to + 16, in.upTo(UINT32_MAX));
        for (uint32_t k = 0; k < count; ++k) {
          last.lat = static_cast<int32_t>(static_cast<uint32_t>(last.lat) + static_cast<uint32_t>(in.diff()));
          last.lon = static_cast<int32_t>(static_cast<uint32_t>(last.lon) + static_cast<uint32_t>(in.diff()));
          last.node += in.diff();
          newPoint(last);
        }
      }
    }
  if (pt != n.points) damaged();
  std::memset(out.data + n.atSegments + seg * 20, 0, 20);
  store(out.data + n.atSegments + seg * 20, static_cast<uint32_t>(pt));
  step(0.2);

  st.copyRuns = readRuns(in, o.copies, n.copies);
  st.copyTo = renumbered(st.copyRuns, o.copies);
  uint64_t copy = 0;
  for (const Run& r : st.copyRuns)
    for (uint32_t i = 0; i < r.count; ++i, ++copy) {
      const int64_t base = r.old >= 0 ? st.to(load<uint32_t>(of.data + o.atCopies + (static_cast<uint64_t>(r.old) + i) * 4))
                                      : int64_t{in.upTo(n.states)};
      if (base < 0) damaged();
      store(out.data + n.atCopies + copy * 4, static_cast<uint32_t>(base));
    }

  {
    std::vector<int64_t> partTo(o.parts, -1);
    std::vector<uint32_t> size(n.parts, 0);
    int64_t lastOld = 0, lastNew = 0;
    Corrected c(in);
    st.each([&](int64_t s, int64_t from) {
      int64_t value;
      if (from < 0) {
        value = c.value(lastNew);
      } else {
        const uint32_t part = load<uint32_t>(of.data + o.atPart + static_cast<uint64_t>(from) * 4);
        if (part >= o.parts) damaged();
        value = c.value(partTo[part] >= 0 ? partTo[part] : lastNew + part - lastOld);
        partTo[part] = value;
        lastOld = part;
        lastNew = value;
      }
      if (value < 0 || value >= n.parts) damaged();
      ++size[static_cast<size_t>(value)];
      store(out.data + n.atPart + static_cast<uint64_t>(s) * 4, static_cast<uint32_t>(value));
    });
    c.finish();
    store(out.data + n.atPartSizes - 4, n.parts);
    if (n.parts) std::memcpy(out.data + n.atPartSizes, size.data(), size.size() * 4);
  }
  step(0.3);

  std::vector<Arc> before;
  const uint64_t total[3] = {n.up, n.down, n.moves};
  for (int table = 0; table < 3; ++table) {
    const uint64_t bytes = table < 2 ? 12 : 8;
    uint64_t at = 0;
    Changed changed(in);
    auto put = [&](const Arc& a) {
      if (at >= total[table] || a.to < 0 || a.to >= static_cast<int64_t>(n.states) || a.mid < -1 ||
          a.mid >= static_cast<int64_t>(n.states) || a.flags < 0 || a.flags > 127 || a.weight < 0 || a.weight > UINT32_MAX)
        damaged();
      putArc(out.data + n.atArcs[table] + at++ * bytes, table, a);
    };
    st.each([&](int64_t s, int64_t from) {
      store(out.data + n.atFirst[table] + static_cast<uint64_t>(s) * 4, static_cast<uint32_t>(at));
      if ((s & 0x7FFFF) == 0) step(0.3 + 0.2 * (table + static_cast<double>(s) / static_cast<double>(n.states)));
      uint64_t k = 0, e = 0;
      if (from >= 0) {
        k = load<uint32_t>(of.data + o.atFirst[table] + static_cast<uint64_t>(from) * 4);
        e = load<uint32_t>(of.data + o.atFirst[table] + static_cast<uint64_t>(from) * 4 + 4);
        if (o.atArcs[table] + e * bytes > of.size) damaged();
      }
      if (!changed.here()) {
        for (; k < e; ++k) put(st.to(arc(of.data + o.atArcs[table] + k * bytes, table)));
        return;
      }
      before.clear();
      for (; k < e; ++k) before.push_back(st.to(arc(of.data + o.atArcs[table] + k * bytes, table)));
      const uint32_t count = in.upTo(total[table]);
      int64_t expect = 0;
      auto old = [&](int64_t j) -> const Arc& {
        if (j < 0 || j >= static_cast<int64_t>(before.size())) damaged();
        expect = j + 1;
        return before[static_cast<size_t>(j)];
      };
      for (uint32_t i = 0; i < count; ++i) {
        const uint64_t kind = in.num();
        if (kind >= 2) {
          put(old(expect + zag(kind - 2)));
        } else if (kind == 1) {
          Arc a = old(expect + in.diff());
          a.weight += in.diff();
          if (const uint64_t m = in.num()) a.mid = s + zag(m - 1);
          put(a);
        } else {
          Arc a;
          a.to = s + in.diff();
          a.weight = in.upTo(UINT32_MAX);
          if (table < 2) {
            if (const uint64_t m = in.num()) a.mid = s + zag(m - 1);
            a.flags = in.upTo(127);
          }
          put(a);
        }
      }
      changed.advance();
    });
    changed.finish();
    if (at != total[table]) damaged();
    store(out.data + n.atFirst[table] + n.states * 4, static_cast<uint32_t>(at));
  }

  std::vector<int32_t> from;
  readIds(in, of.data + o.atCellKeys, o.cells, out.data + n.atCellKeys, n.cells, &from);
  Changed changed(in);
  uint64_t at = 0;
  auto put = [&](int64_t s) {
    if (at >= n.cellEntries || s < 0 || s >= n.segments) damaged();
    store(out.data + n.atCellSegments + at++ * 4, static_cast<uint32_t>(s));
  };
  for (size_t c = 0; c < n.cells; ++c) {
    store(out.data + n.atCellFirst + c * 4, static_cast<uint32_t>(at));
    if (changed.here()) {
      const uint32_t count = in.upTo(n.cellEntries);
      int64_t s = 0;
      for (uint32_t i = 0; i < count; ++i) put(s += in.diff());
      changed.advance();
    } else if (from[c] >= 0) {
      const uint8_t* f = of.data + o.atCellFirst + static_cast<uint64_t>(from[c]) * 4;
      for (uint32_t k = load<uint32_t>(f), e = std::min(load<uint32_t>(f + 4), o.cellEntries); k < e; ++k) {
        const uint32_t old = load<uint32_t>(of.data + o.atCellSegments + uint64_t{k} * 4);
        if (old < o.segments && st.segmentTo[old] >= 0) put(st.segmentTo[old]);
      }
    }
  }
  changed.finish();
  if (at != n.cellEntries || in.p != in.end) damaged();
  store(out.data + n.atCellFirst + uint64_t{n.cells} * 4, static_cast<uint32_t>(at));
  step(0.95);
  out.keep();
  return true;
}

// ---------------------------------------------------------------- the road details

struct Ways {
  uint32_t count[8]{};  // ways, nodes, texts, relations, pairs, ends, places, cells
  uint64_t atTable[2]{}, atStarts = 0, atTexts = 0, atRelations = 0, atRest = 0, restBytes = 0, atCellKeys = 0,
           atCellFirst = 0, atPlaces = 0, size = 0;
  uint32_t ids(int t) const { return count[t]; }

  // Text sizes are given: they are written inside the file.
  static Ways layout(const uint8_t* head, uint64_t texts, uint64_t relations, uint64_t places) {
    if (std::memcmp(head, "DMWAYS02", 8) != 0) throw RoutingError("Small updates need road details format 2");
    Ways w;
    for (int i = 0; i < 8; ++i) w.count[i] = load<uint32_t>(head + 72 + i * 4);
    uint64_t at = kWaysHead;
    auto take = [&](uint64_t bytes) {
      const uint64_t here = at;
      at += bytes;
      return here;
    };
    for (int t = 0; t < 2; ++t) w.atTable[t] = take(uint64_t{w.count[t]} * 12);
    w.atStarts = take((uint64_t{w.count[2]} + 1) * 4);
    w.atTexts = take(texts);
    w.atRelations = take((uint64_t{w.count[3]} + 1) * 4 + relations);
    w.restBytes = uint64_t{w.count[4]} * 12 + uint64_t{w.count[5]} * 16;
    w.atRest = take(w.restBytes);
    w.atCellKeys = take(uint64_t{w.count[7]} * 8);
    w.atCellFirst = take((uint64_t{w.count[7]} + 1) * 4);
    w.atPlaces = take((uint64_t{w.count[6]} + 1) * 4 + places);
    w.size = at;
    return w;
  }
  static Ways read(const Mapped& f) {
    auto last = [&](uint64_t table, uint32_t rows) -> uint64_t {
      const uint64_t at = table + uint64_t{rows} * 4;
      if (at + 4 > f.size) throw RoutingError("Road details are incomplete");
      return load<uint32_t>(f.data + at);
    };
    if (f.size < kWaysHead) throw RoutingError("Road details are incomplete");
    Ways w = layout(f.data, 0, 0, 0);
    const uint64_t texts = last(w.atStarts, w.count[2]);
    w = layout(f.data, texts, 0, 0);
    const uint64_t relations = last(w.atRelations, w.count[3]);
    w = layout(f.data, texts, relations, 0);
    w = layout(f.data, texts, relations, last(w.atPlaces, w.count[6]));
    if (w.size != f.size) throw RoutingError("Road details are incomplete");
    return w;
  }
};

// A table of texts: where each starts, then the texts.
struct Texts {
  const uint8_t* starts;
  uint32_t rows;
  std::string_view at(size_t i) const {
    const uint32_t a = load<uint32_t>(starts + i * 4), b = load<uint32_t>(starts + i * 4 + 4);
    return {reinterpret_cast<const char*>(starts) + (uint64_t{rows} + 1) * 4 + a, b < a ? 0 : b - a};
  }
};

std::vector<Run> writeTexts(Writer& w, const Texts& o, const Texts& n) {
  auto hashes = [](const Texts& t) {
    std::vector<uint64_t> h(t.rows);
    for (size_t i = 0; i < t.rows; ++i) h[i] = hashBytes(reinterpret_cast<const uint8_t*>(t.at(i).data()), t.at(i).size());
    return h;
  };
  auto runs = findRuns(hashes(o), hashes(n), [&](size_t a, size_t b) { return o.at(a) == n.at(b); });
  writeRuns(w, runs);
  size_t at = 0;
  for (const Run& r : runs) {
    for (size_t i = at; r.old < 0 && i < at + r.count; ++i) {
      w.num(n.at(i).size());
      w.bytes(reinterpret_cast<const uint8_t*>(n.at(i).data()), n.at(i).size());
    }
    at += r.count;
  }
  return runs;
}

// `end`: just past the room for this table and its texts.
std::vector<Run> readTexts(Reader& in, const Texts& o, const uint8_t* oldEnd, uint8_t* starts, uint32_t rows, const uint8_t* end) {
  auto runs = readRuns(in, o.rows, rows);
  uint8_t* const base = starts + (uint64_t{rows} + 1) * 4;
  uint8_t* to = base;
  size_t at = 0;
  auto put = [&](const void* p, size_t n) {
    if (static_cast<size_t>(end - to) < n) damaged();
    std::memcpy(to, p, n);
    to += n;
  };
  for (const Run& r : runs)
    for (uint32_t i = 0; i < r.count; ++i, ++at) {
      store(starts + at * 4, static_cast<uint32_t>(to - base));
      if (r.old >= 0) {
        const std::string_view t = o.at(static_cast<size_t>(r.old) + i);
        if (reinterpret_cast<const uint8_t*>(t.data()) + t.size() > oldEnd) damaged();
        put(t.data(), t.size());
      } else {
        const uint32_t n = in.upTo(1 << 24);
        put(in.bytes(n), n);
      }
    }
  store(starts + at * 4, static_cast<uint32_t>(to - base));
  if (to != end) damaged();
  return runs;
}

void makeWays(const Mapped& of, const Mapped& nf, Writer& w) {
  const Ways o = Ways::read(of), n = Ways::read(nf);
  w.bytes(nf.data, kWaysHead);
  w.num(n.atRelations - n.atTexts);
  w.num(n.atRest - n.atRelations - (uint64_t{n.count[3]} + 1) * 4);
  w.num(n.size - n.atPlaces - (uint64_t{n.count[6]} + 1) * 4);
  const auto runs = writeTexts(w, {of.data + o.atStarts, o.count[2]}, {nf.data + n.atStarts, n.count[2]});
  const auto textTo = renumbered(runs, o.count[2]);
  for (int t = 0; t < 2; ++t) {
    const uint8_t *oi = of.data + o.atTable[t], *ni = nf.data + n.atTable[t];
    writeIds(w, oi, o.count[t], ni, n.count[t]);
    const auto from = joinIds(oi, o.count[t], ni, n.count[t]);
    Corrections c;
    for (size_t i = 0; i < n.count[t]; ++i)
      c.check(from[i] < 0 ? 0 : textTo[load<uint32_t>(oi + uint64_t{o.count[t]} * 8 + static_cast<uint64_t>(from[i]) * 4)],
              load<int32_t>(ni + uint64_t{n.count[t]} * 8 + i * 4));
    c.finish(w);
  }
  writeTexts(w, {of.data + o.atRelations, o.count[3]}, {nf.data + n.atRelations, n.count[3]});
  w.bytes(nf.data + n.atRest, n.restBytes);  // small: camera zones and where motorways end
  writeIds(w, of.data + o.atCellKeys, o.count[7], nf.data + n.atCellKeys, n.count[7]);
  const auto from = joinIds(of.data + o.atCellKeys, o.count[7], nf.data + n.atCellKeys, n.count[7]);
  auto rows = [](const Mapped& f, const Ways& l, size_t i) {
    return int64_t{load<uint32_t>(f.data + l.atCellFirst + i * 4 + 4)} - load<uint32_t>(f.data + l.atCellFirst + i * 4);
  };
  Corrections c;
  for (size_t i = 0; i < n.count[7]; ++i) c.check(from[i] < 0 ? 1 : rows(of, o, static_cast<size_t>(from[i])), rows(nf, n, i));
  c.finish(w);
  writeTexts(w, {of.data + o.atPlaces, o.count[6]}, {nf.data + n.atPlaces, n.count[6]});
}

bool applyWays(const Mapped& of, Reader& in, const std::string& path, const std::function<bool(double)>& progress) {
  const Ways o = Ways::read(of);
  const uint8_t* head = in.bytes(kWaysHead);
  const uint32_t texts = in.upTo(UINT32_MAX), relations = in.upTo(UINT32_MAX), places = in.upTo(UINT32_MAX);
  const Ways n = Ways::layout(head, texts, relations, places);
  if (n.size > uint64_t{1} << 32) damaged();
  Output out(path, n.size);
  std::memcpy(out.data, head, kWaysHead);
  const auto runs = readTexts(in, {of.data + o.atStarts, o.count[2]}, of.data + o.atRelations, out.data + n.atStarts, n.count[2],
                              out.data + n.atRelations);
  const auto textTo = renumbered(runs, o.count[2]);
  for (int t = 0; t < 2; ++t) {
    std::vector<int32_t> from;
    const uint8_t* oi = of.data + o.atTable[t];
    uint8_t* ni = out.data + n.atTable[t];
    readIds(in, oi, o.count[t], ni, n.count[t], &from);
    Corrected c(in);
    for (size_t i = 0; i < n.count[t]; ++i) {
      int64_t guess = 0;
      if (from[i] >= 0) {
        const uint32_t old = load<uint32_t>(oi + uint64_t{o.count[t]} * 8 + static_cast<uint64_t>(from[i]) * 4);
        if (old >= textTo.size()) damaged();
        guess = textTo[old];
      }
      const int64_t v = c.value(guess);
      if (v < 0 || v >= n.count[2]) damaged();
      store(ni + uint64_t{n.count[t]} * 8 + i * 4, static_cast<uint32_t>(v));
    }
    c.finish();
  }
  if (progress && !progress(0.5)) return false;
  readTexts(in, {of.data + o.atRelations, o.count[3]}, of.data + o.atRest, out.data + n.atRelations, n.count[3], out.data + n.atRest);
  std::memcpy(out.data + n.atRest, in.bytes(n.restBytes), n.restBytes);
  std::vector<int32_t> from;
  readIds(in, of.data + o.atCellKeys, o.count[7], out.data + n.atCellKeys, n.count[7], &from);
  Corrected c(in);
  int64_t at = 0;
  for (size_t i = 0; i < n.count[7]; ++i) {
    store(out.data + n.atCellFirst + i * 4, static_cast<uint32_t>(at));
    int64_t guess = 1;
    if (from[i] >= 0) {
      const uint8_t* f = of.data + o.atCellFirst + static_cast<uint64_t>(from[i]) * 4;
      guess = int64_t{load<uint32_t>(f + 4)} - load<uint32_t>(f);
    }
    at += c.value(guess);
    if (at < 0 || at > n.count[6]) damaged();
  }
  c.finish();
  store(out.data + n.atCellFirst + uint64_t{n.count[7]} * 4, static_cast<uint32_t>(at));
  readTexts(in, {of.data + o.atPlaces, o.count[6]}, of.data + o.size, out.data + n.atPlaces, n.count[6], out.data + n.size);
  if (in.p != in.end) damaged();
  out.keep();
  return true;
}

// ---------------------------------------------------------------- map packs (PMTiles)

struct Piece {
  uint64_t at, size, tile;  // `tile`: the first tile id it is used for
};
struct TileRun {
  uint64_t tile, count, piece;
};

struct Pack {
  uint64_t tiles = 0;         // where the tile data starts
  std::vector<Piece> pieces;  // the tiles as they lie in the file, each once
  std::vector<TileRun> runs;  // which tile ids use which
  bool zipped = true;
};

Pack readPack(const Mapped& f) {
  if (f.size < 127 || std::memcmp(f.data, "PMTiles\x03", 8) != 0) throw RoutingError("Map file is damaged");
  auto u64 = [&](size_t at) { return load<uint64_t>(f.data + at); };
  const uint64_t rootAt = u64(8), rootSize = u64(16), leafAt = u64(40), tileAt = u64(56);
  const bool zippedDirs = f.data[97] == 2;
  Pack p;
  p.tiles = tileAt;
  p.zipped = f.data[98] == 2;
  std::vector<std::pair<uint64_t, uint64_t>> dirs{{rootAt, rootSize}};
  while (!dirs.empty()) {
    const auto [dirAt, dirSize] = dirs.back();
    dirs.pop_back();
    if (dirAt > f.size || dirSize > f.size - dirAt) throw RoutingError("Map file is damaged");
    const std::string raw = zippedDirs ? map::inflateBytes(f.data + dirAt, dirSize)
                                       : std::string(reinterpret_cast<const char*>(f.data + dirAt), dirSize);
    const auto* start = reinterpret_cast<const uint8_t*>(raw.data());
    Reader in{start, start + raw.size()};
    const size_t n = in.upTo(raw.size());
    std::vector<uint64_t> tile(n), run(n), size(n);
    uint64_t id = 0, at = 0;
    for (auto& v : tile) v = id += in.num();
    for (auto& v : run) v = in.num();
    for (auto& v : size) v = in.num();
    for (size_t i = 0; i < n; ++i) {
      const uint64_t v = in.num();
      at = v == 0 && i > 0 ? at + size[i - 1] : v - 1;
      if (run[i] == 0) {
        dirs.push_back({leafAt + at, size[i]});
      } else {
        if (tileAt + at > f.size || size[i] > f.size - tileAt - at) throw RoutingError("Map file is damaged");
        p.pieces.push_back({tileAt + at, size[i], tile[i]});
        p.runs.push_back({tile[i], run[i], tileAt + at});
      }
    }
  }
  std::sort(p.pieces.begin(), p.pieces.end(), [](const Piece& a, const Piece& b) { return a.at != b.at ? a.at < b.at : a.tile < b.tile; });
  p.pieces.erase(std::unique(p.pieces.begin(), p.pieces.end(), [](const Piece& a, const Piece& b) { return a.at == b.at; }), p.pieces.end());
  for (TileRun& r : p.runs)
    r.piece = static_cast<uint64_t>(std::lower_bound(p.pieces.begin(), p.pieces.end(), r.piece, [](const Piece& a, uint64_t v) { return a.at < v; }) - p.pieces.begin());
  std::sort(p.runs.begin(), p.runs.end(), [](const TileRun& a, const TileRun& b) { return a.tile < b.tile; });
  return p;
}

std::string content(const Mapped& f, const Pack& p, size_t i) {
  const Piece& t = p.pieces[i];
  return p.zipped ? map::inflateBytes(f.data + t.at, t.size) : std::string(reinterpret_cast<const char*>(f.data + t.at), t.size);
}

const uint8_t* raw(const std::string& s) { return reinterpret_cast<const uint8_t*>(s.data()); }

// What changed inside one map square: stretches of the old one, and new bytes.
void writePatch(Writer& w, const std::string& o, const std::string& n) {
  constexpr size_t kWord = 8;
  size_t slots = 1 << 10;
  while (slots < o.size()) slots <<= 1;
  std::vector<int32_t> head(slots, -1), next(o.size(), -1);
  auto slot = [&](const uint8_t* p) { return static_cast<size_t>(mix(1, load<uint64_t>(p)) >> 20) & (slots - 1); };
  for (size_t i = o.size() < kWord ? 0 : o.size() - kWord + 1; i-- > 0;) {
    int32_t& h = head[slot(raw(o) + i)];
    next[i] = h;
    h = static_cast<int32_t>(i);
  }
  w.num(n.size());
  size_t fresh = 0, i = 0;  // new bytes not written yet start at `fresh`
  int64_t expect = 0;
  while (i < n.size()) {
    size_t best = 0, from = 0;
    auto test = [&](size_t a) {
      size_t len = 0;
      while (a + len < o.size() && i + len < n.size() && o[a + len] == n[i + len]) ++len;
      if (len > best) {
        best = len;
        from = a;
      }
    };
    // Straight after the last stretch comes first: most changes are a number or two.
    const int64_t along = expect + static_cast<int64_t>(i - fresh);
    if (along >= 0 && along < static_cast<int64_t>(o.size())) test(static_cast<size_t>(along));
    if (best < 32 && i + kWord <= n.size()) {
      int tries = 0;
      for (int32_t a = head[slot(raw(n) + i)]; a >= 0 && tries < 64; a = next[static_cast<size_t>(a)], ++tries) test(static_cast<size_t>(a));
    }
    if (best < (static_cast<int64_t>(from) == along ? 4u : 12u)) {
      ++i;
      continue;
    }
    w.num(i - fresh);
    w.bytes(raw(n) + fresh, i - fresh);
    w.num(best);
    w.diff(static_cast<int64_t>(from) - along);
    i += best;
    fresh = i;
    expect = static_cast<int64_t>(from + best);
  }
  w.num(n.size() - fresh);
  w.bytes(raw(n) + fresh, n.size() - fresh);
}

std::string readPatch(Reader& in, const std::string& o) {
  const uint32_t size = in.upTo(1 << 28);
  std::string n;
  n.reserve(size);
  int64_t expect = 0;
  for (;;) {
    const uint32_t fresh = in.upTo(size - n.size());
    n.append(reinterpret_cast<const char*>(in.bytes(fresh)), fresh);
    if (n.size() == size) return n;
    const uint32_t count = in.upTo(size - n.size());
    const int64_t from = expect + fresh + in.diff();
    if (from < 0 || count > o.size() || from > static_cast<int64_t>(o.size() - count)) damaged();
    n.append(o, static_cast<size_t>(from), count);
    expect = from + count;
    if (n.size() == size && in.upTo(0) == 0) return n;
  }
}

enum PackStep : uint64_t { kNewTile = 0, kCopy = 1, kPress = 2, kPatch = 3 };

void makePack(const Mapped& of, const Mapped& nf, Writer& w) {
  const Pack o = readPack(of), n = readPack(nf);
  uint64_t end = n.tiles;
  for (const Piece& t : n.pieces) {
    if (t.at != end) throw RoutingError("The new map pack must be written by dm_data_delta pack");
    end += t.size;
  }
  if (end != nf.size || !n.zipped) throw RoutingError("The new map pack must be written by dm_data_delta pack");
  w.num(nf.size);
  w.num(n.tiles);
  w.bytes(nf.data, n.tiles);  // the lists of tiles go whole: about 0.1% of the pack
  auto hashes = [](const Mapped& f, const Pack& p) {
    std::vector<uint64_t> h;
    h.reserve(p.pieces.size());
    for (size_t i = 0; i < p.pieces.size(); ++i) {
      const std::string t = content(f, p, i);
      h.push_back(hashBytes(raw(t), t.size()));
    }
    return h;
  };
  const auto runs = findRuns(hashes(of, o), hashes(nf, n), [&](size_t a, size_t b) { return content(of, o, a) == content(nf, n, b); });
  std::unordered_map<uint64_t, size_t> oldTile;
  for (const TileRun& r : o.runs)
    for (uint64_t i = 0; i < std::min<uint64_t>(r.count, 4096); ++i) oldTile[r.tile + i] = r.piece;
  int64_t expect = 0;
  size_t at = 0;
  for (const Run& r : runs) {
    for (size_t i = 0; i < r.count;) {
      const Piece& t = n.pieces[at + i];
      if (r.old >= 0) {
        const size_t a = static_cast<size_t>(r.old) + i;
        auto sameBytes = [&](size_t k) {
          const Piece &p = o.pieces[a + k], &q = n.pieces[at + i + k];
          return p.size == q.size && std::memcmp(of.data + p.at, nf.data + q.at, q.size) == 0;
        };
        const bool copy = sameBytes(0);
        size_t count = 1;
        while (i + count < r.count && sameBytes(count) == copy) ++count;
        w.num(count << 2 | (copy ? kCopy : kPress));
        w.diff(static_cast<int64_t>(a) - expect);
        expect = static_cast<int64_t>(a + count);
        i += count;
        continue;
      }
      const std::string now = content(nf, n, at + i);
      if (const auto it = oldTile.find(t.tile); it != oldTile.end()) {
        w.num(1 << 2 | kPatch);
        w.diff(static_cast<int64_t>(it->second) - expect);
        expect = static_cast<int64_t>(it->second) + 1;
        writePatch(w, content(of, o, it->second), now);
      } else {
        w.num(1 << 2 | kNewTile);
        w.num(now.size());
        w.bytes(raw(now), now.size());
      }
      ++i;
    }
    at += r.count;
  }
}

bool applyPack(const Mapped& of, Reader& in, const std::string& path, const std::function<bool(double)>& progress) {
  const Pack o = readPack(of);
  const uint64_t size = in.num(), head = in.num();
  if (size > uint64_t{1} << 32 || head > size) damaged();
  Output out(path, size);
  std::memcpy(out.data, in.bytes(head), head);
  uint64_t at = head;
  auto put = [&](const uint8_t* p, uint64_t n) {
    if (n > size - at) damaged();
    std::memcpy(out.data + at, p, n);
    at += n;
  };
  auto press = [&](const std::string& t) {
    const auto z = gzipSame(raw(t), t.size());
    put(z.data(), z.size());
  };
  int64_t expect = 0;
  auto old = [&](uint64_t count) {
    const int64_t a = expect + in.diff();
    if (a < 0 || count > o.pieces.size() || a > static_cast<int64_t>(o.pieces.size() - count)) damaged();
    expect = a + static_cast<int64_t>(count);
    return static_cast<size_t>(a);
  };
  while (at < size) {
    if (progress && !progress(static_cast<double>(at) / static_cast<double>(size))) return false;
    const uint64_t v = in.num(), count = v >> 2;
    if (count == 0) damaged();
    switch (v & 3) {
      case kCopy:
        for (size_t a = old(count), e = a + count; a < e; ++a) put(of.data + o.pieces[a].at, o.pieces[a].size);
        break;
      case kPress:
        for (size_t a = old(count), e = a + count; a < e; ++a) {
          press(content(of, o, a));
          if (progress && !progress(static_cast<double>(at) / static_cast<double>(size))) return false;
        }
        break;
      case kPatch:
        press(readPatch(in, content(of, o, old(1))));
        break;
      default: {
        const uint32_t n = in.upTo(1 << 28);
        const uint8_t* p = in.bytes(n);
        const auto z = gzipSame(p, n);
        put(z.data(), z.size());
      }
    }
  }
  if (in.p != in.end) damaged();
  out.keep();
  return true;
}

// One list of tiles as PMTiles writes it.
std::vector<uint8_t> directory(const std::vector<std::array<uint64_t, 4>>& rows) {  // tile, run, size, offset
  Writer w;
  w.num(rows.size());
  uint64_t last = 0;
  for (const auto& r : rows) {
    w.num(r[0] - last);
    last = r[0];
  }
  for (const auto& r : rows) w.num(r[1]);
  for (const auto& r : rows) w.num(r[2]);
  for (size_t i = 0; i < rows.size(); ++i)
    w.num(i > 0 && rows[i][3] == rows[i - 1][3] + rows[i - 1][2] ? 0 : rows[i][3] + 1);
  return gzipSame(w.out.data(), w.out.size());
}

}  // namespace

void rewritePack(const std::string& from, const std::string& to, bool slim) {
  const Mapped f(from);
  const Pack p = readPack(f);
  std::vector<uint64_t> tileAt(p.pieces.size()), tileSize(p.pieces.size());
  std::vector<uint8_t> tiles;
  for (size_t i = 0; i < p.pieces.size(); ++i) {
    const std::string t = slim ? map::slimTile(content(f, p, i)) : content(f, p, i);
    const auto z = gzipSame(raw(t), t.size());
    tileAt[i] = tiles.size();
    tileSize[i] = z.size();
    tiles.insert(tiles.end(), z.begin(), z.end());
  }
  std::vector<std::array<uint64_t, 4>> rows, root;
  for (const TileRun& r : p.runs) rows.push_back({r.tile, r.count, tileSize[r.piece], tileAt[r.piece]});
  std::vector<uint8_t> leaves, rootBytes = directory(rows);
  if (rootBytes.size() > 16384 - 127) {
    for (size_t each = 4096;; each *= 2) {
      root.clear();
      leaves.clear();
      for (size_t i = 0; i < rows.size(); i += each) {
        const auto leaf = directory({rows.begin() + static_cast<long>(i), rows.begin() + static_cast<long>(std::min(rows.size(), i + each))});
        root.push_back({rows[i][0], 0, leaf.size(), leaves.size()});
        leaves.insert(leaves.end(), leaf.begin(), leaf.end());
      }
      rootBytes = directory(root);
      if (rootBytes.size() <= 16384 - 127) break;
    }
  }
  const uint64_t metaAt = load<uint64_t>(f.data + 24), metaSize = load<uint64_t>(f.data + 32);
  if (metaAt > f.size || metaSize > f.size - metaAt) throw RoutingError("Map file is damaged");
  const std::string meta = f.data[97] == 2 ? map::inflateBytes(f.data + metaAt, metaSize)
                                           : std::string(reinterpret_cast<const char*>(f.data + metaAt), metaSize);
  const auto metaBytes = gzipSame(raw(meta), meta.size());
  uint8_t head[127];
  std::memcpy(head, f.data, 127);
  uint64_t at = 127;
  auto section = [&](size_t field, uint64_t size) {
    store(head + field, at);
    store(head + field + 8, size);
    at += size;
  };
  section(8, rootBytes.size());
  section(24, metaBytes.size());
  section(40, leaves.size());
  section(56, tiles.size());
  head[96] = 1;  // the tiles lie in order
  head[97] = head[98] = 2;
  Output out(to, at);
  uint8_t* o = out.data;
  auto put = [&](const uint8_t* b, size_t n) {
    if (n) std::memcpy(o, b, n);
    o += n;
  };
  put(head, 127);
  put(rootBytes.data(), rootBytes.size());
  put(metaBytes.data(), metaBytes.size());
  put(leaves.data(), leaves.size());
  put(tiles.data(), tiles.size());
  out.keep();
}

void makeDelta(const std::string& oldPath, const std::string& newPath, const std::string& deltaPath) {
  const Mapped o(oldPath), n(newPath);
  if (o.size < kWaysHead || n.size < kWaysHead) throw RoutingError("Routing file is incomplete");
  Writer w;
  w.bytes(reinterpret_cast<const uint8_t*>(kMagic), 8);
  w.num(o.size);
  w.num(hashBytes(o.data, kWaysHead));  // which file it is for
  const bool core = std::memcmp(n.data, "DMCORE", 6) == 0, pack = std::memcmp(n.data, "PMTiles", 7) == 0;
  w.num(core ? 1 : pack ? 3 : 2);
  if (core)
    makeCore(o, n, w);
  else if (pack)
    makePack(o, n, w);
  else
    makeWays(o, n, w);
  save(deltaPath, w.out);
}

bool applyDelta(const std::string& oldPath, const std::string& deltaPath, const std::string& newPath,
                const std::function<bool(double)>& progress) {
  const Mapped o(oldPath);
  const std::vector<uint8_t> raw = open(deltaPath);
  Reader in{raw.data(), raw.data() + raw.size()};
  if (std::memcmp(in.bytes(8), kMagic, 8) != 0) damaged();
  if (in.num() != o.size || o.size < kWaysHead || in.num() != hashBytes(o.data, kWaysHead))
    throw RoutingError("This map update is for another version");
  const uint64_t kind = in.num();
  try {
    if (kind == 1) return applyCore(o, in, newPath, progress);
    if (kind == 2) return applyWays(o, in, newPath, progress);
    if (kind == 3) return applyPack(o, in, newPath, progress);
  } catch (const Stopped&) {
    return false;
  }
  damaged();
}

}  // namespace dm
