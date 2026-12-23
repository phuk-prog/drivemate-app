#include "dm/gzip_same.hpp"

#include <zlib.h>  // crc32 only

#include <algorithm>
#include <array>
#include <cstring>

// Deflate (RFC 1951): repeats found with hash chains, one step of looking
// ahead, and a Huffman code made for each block. Integers only, and every tie
// is settled, so the output depends on nothing but the input.

namespace dm {
namespace {

constexpr int kWindow = 32768, kMinMatch = 3, kMaxMatch = 258, kTries = 48, kGood = 64;
constexpr size_t kBlockTokens = 1 << 15;
constexpr uint32_t kHashBits = 15;

constexpr std::array<uint16_t, 29> kLenBase{3,  4,  5,  6,  7,  8,  9,  10, 11,  13,  15,  17,  19,  23, 27,
                                            31, 35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258};
constexpr std::array<uint8_t, 29> kLenExtra{0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0};
constexpr std::array<uint16_t, 30> kDistBase{1,   2,   3,   4,   5,   7,    9,    13,   17,   25,   33,   49,   65,    97,    129,
                                             193, 257, 385, 513, 769, 1025, 1537, 2049, 3073, 4097, 6145, 8193, 12289, 16385, 24577};
constexpr std::array<uint8_t, 30> kDistExtra{0, 0, 0, 0, 1, 1, 2, 2,  3,  3,  4,  4,  5,  5,  6,
                                             6, 7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13};

struct Bits {
  std::vector<uint8_t>& out;
  uint64_t hold = 0;
  int have = 0;
  void put(uint32_t v, int n) {
    hold |= static_cast<uint64_t>(v) << have;
    have += n;
    while (have >= 8) {
      out.push_back(static_cast<uint8_t>(hold));
      hold >>= 8;
      have -= 8;
    }
  }
  void end() {
    if (have > 0) out.push_back(static_cast<uint8_t>(hold));
    hold = 0;
    have = 0;
  }
};

struct Token {
  uint16_t length;  // 0: a plain byte
  uint16_t value;   // the byte, or the distance less one
};

template <class Table>
int slot(const Table& base, int v) {
  return static_cast<int>(std::upper_bound(base.begin(), base.end(), v) - base.begin()) - 1;
}

// The best code lengths of at most `limit` bits (package-merge).
std::vector<uint8_t> codeLengths(const std::vector<uint32_t>& freq, int limit) {
  struct Item {
    uint64_t weight;
    int symbol;       // -1: a package of two items of the row before
    int first;        // where those are
  };
  std::vector<Item> leaves;
  for (size_t i = 0; i < freq.size(); ++i)
    if (freq[i]) leaves.push_back({freq[i], static_cast<int>(i), 0});
  std::vector<uint8_t> length(freq.size(), 0);
  if (leaves.size() == 1) length[static_cast<size_t>(leaves[0].symbol)] = 1;
  if (leaves.size() < 2) return length;
  std::sort(leaves.begin(), leaves.end(), [](const Item& a, const Item& b) { return a.weight != b.weight ? a.weight < b.weight : a.symbol < b.symbol; });
  std::vector<std::vector<Item>> rows{leaves};
  for (int r = 1; r < limit; ++r) {
    const auto& prev = rows.back();
    std::vector<Item> row;
    size_t l = 0, p = 0;
    while (l < leaves.size() || p + 1 < prev.size()) {
      const bool package = p + 1 < prev.size() && (l >= leaves.size() || prev[p].weight + prev[p + 1].weight < leaves[l].weight);
      if (package) {
        row.push_back({prev[p].weight + prev[p + 1].weight, -1, static_cast<int>(p)});
        p += 2;
      } else {
        row.push_back(leaves[l++]);
      }
    }
    rows.push_back(std::move(row));
  }
  size_t take = 2 * leaves.size() - 2;
  for (size_t r = rows.size(); r-- > 0;) {
    size_t below = 0;
    for (size_t i = 0; i < take; ++i) {
      const Item& it = rows[r][i];
      if (it.symbol >= 0) ++length[static_cast<size_t>(it.symbol)];
      else below += 2;
    }
    take = below;
  }
  return length;
}

// The codes for those lengths, already turned round for writing low bit first.
std::vector<uint16_t> codes(const std::vector<uint8_t>& length) {
  std::array<int, 17> count{}, next{};
  for (uint8_t l : length) ++count[l];
  count[0] = 0;
  int code = 0;
  for (size_t b = 1; b < 16; ++b) next[b] = code = (code + count[b - 1]) << 1;
  std::vector<uint16_t> out(length.size(), 0);
  for (size_t i = 0; i < length.size(); ++i) {
    if (!length[i]) continue;
    int c = next[length[i]]++, r = 0;
    for (int b = 0; b < length[i]; ++b, c >>= 1) r = r << 1 | (c & 1);
    out[i] = static_cast<uint16_t>(r);
  }
  return out;
}

void writeBlock(Bits& bits, const std::vector<Token>& tokens, bool last) {
  std::vector<uint32_t> lit(286, 0), dist(30, 0);
  for (const Token& t : tokens) {
    if (t.length) {
      ++lit[static_cast<size_t>(257 + slot(kLenBase, t.length))];
      ++dist[static_cast<size_t>(slot(kDistBase, t.value + 1))];
    } else {
      ++lit[t.value];
    }
  }
  lit[256] = 1;
  if (std::none_of(dist.begin(), dist.end(), [](uint32_t f) { return f > 0; })) dist[0] = 1;
  const auto litLen = codeLengths(lit, 15), distLen = codeLengths(dist, 15);
  size_t nl = 286, nd = 30;
  while (nl > 257 && !litLen[nl - 1]) --nl;
  while (nd > 1 && !distLen[nd - 1]) --nd;

  // The two lists of lengths, with runs shortened, in a code of their own.
  std::vector<uint8_t> all(litLen.begin(), litLen.begin() + static_cast<long>(nl));
  all.insert(all.end(), distLen.begin(), distLen.begin() + static_cast<long>(nd));
  struct Sym {
    uint8_t s, extra, bits;
  };
  std::vector<Sym> syms;
  for (size_t i = 0; i < all.size();) {
    size_t run = 1;
    while (i + run < all.size() && all[i + run] == all[i]) ++run;
    if (all[i] == 0 && run >= 3) {
      run = std::min<size_t>(run, 138);
      if (run <= 10) syms.push_back({17, static_cast<uint8_t>(run - 3), 3});
      else syms.push_back({18, static_cast<uint8_t>(run - 11), 7});
    } else if (run >= 4) {
      run = std::min<size_t>(run, 7);
      syms.push_back({all[i], 0, 0});
      syms.push_back({16, static_cast<uint8_t>(run - 4), 2});
    } else {
      run = 1;
      syms.push_back({all[i], 0, 0});
    }
    i += run;
  }
  std::vector<uint32_t> cf(19, 0);
  for (const Sym& s : syms) ++cf[s.s];
  const auto cLen = codeLengths(cf, 7);
  const auto cCode = codes(cLen);
  constexpr std::array<uint8_t, 19> kOrder{16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15};
  size_t nc = 19;
  while (nc > 4 && !cLen[kOrder[nc - 1]]) --nc;
  bits.put(last ? 1 : 0, 1);
  bits.put(2, 2);
  bits.put(static_cast<uint32_t>(nl - 257), 5);
  bits.put(static_cast<uint32_t>(nd - 1), 5);
  bits.put(static_cast<uint32_t>(nc - 4), 4);
  for (size_t i = 0; i < nc; ++i) bits.put(cLen[kOrder[i]], 3);
  for (const Sym& s : syms) {
    bits.put(cCode[s.s], cLen[s.s]);
    if (s.bits) bits.put(s.extra, s.bits);
  }
  const auto litCode = codes(litLen), distCode = codes(distLen);
  for (const Token& t : tokens) {
    if (!t.length) {
      bits.put(litCode[t.value], litLen[t.value]);
      continue;
    }
    const auto l = static_cast<size_t>(slot(kLenBase, t.length)), d = static_cast<size_t>(slot(kDistBase, t.value + 1));
    bits.put(litCode[257 + l], litLen[257 + l]);
    if (kLenExtra[l]) bits.put(static_cast<uint32_t>(t.length - kLenBase[l]), kLenExtra[l]);
    bits.put(distCode[d], distLen[d]);
    if (kDistExtra[d]) bits.put(static_cast<uint32_t>(t.value + 1 - kDistBase[d]), kDistExtra[d]);
  }
  bits.put(litCode[256], litLen[256]);
}

}  // namespace

std::vector<uint8_t> gzipSame(const uint8_t* data, size_t size) {
  std::vector<uint8_t> out{0x1f, 0x8b, 8, 0, 0, 0, 0, 0, 2, 255};
  Bits bits{out};
  std::vector<int64_t> head(size_t{1} << kHashBits, -1), prev(kWindow, -1);
  auto hash = [&](size_t i) {
    const uint32_t v = static_cast<uint32_t>(data[i]) | static_cast<uint32_t>(data[i + 1]) << 8 | static_cast<uint32_t>(data[i + 2]) << 16;
    return static_cast<size_t>((v * 0x9E3779B1u) >> (32 - kHashBits));
  };
  auto insert = [&](size_t i) {
    if (i + kMinMatch > size) return;
    int64_t& h = head[hash(i)];
    prev[i % kWindow] = h;
    h = static_cast<int64_t>(i);
  };
  struct Match {
    int length = 0, distance = 0;
  };
  auto find = [&](size_t i) {
    Match best;
    if (i + kMinMatch > size) return best;
    const int most = static_cast<int>(std::min<size_t>(kMaxMatch, size - i));
    int64_t at = head[hash(i)];
    for (int tries = 0; tries < kTries && at >= 0 && static_cast<int64_t>(i) - at < kWindow; ++tries) {
      const auto a = static_cast<size_t>(at);
      if (best.length == 0 || (best.length < most && data[a + static_cast<size_t>(best.length)] == data[i + static_cast<size_t>(best.length)])) {
        int n = 0;
        while (n < most && data[a + static_cast<size_t>(n)] == data[i + static_cast<size_t>(n)]) ++n;
        if (n > best.length) best = {n, static_cast<int>(i - a)};
        if (n >= most) break;
      }
      const int64_t before = prev[a % kWindow];
      if (before >= at) break;  // that place in the ring now belongs to a later byte
      at = before;
    }
    // Three bytes from far back cost more than they save.
    if (best.length < kMinMatch || (best.length == kMinMatch && best.distance > 4096)) return Match{};
    return best;
  };

  std::vector<Token> tokens;
  tokens.reserve(kBlockTokens);
  auto add = [&](Token t) {
    if (tokens.size() == kBlockTokens) {
      writeBlock(bits, tokens, false);
      tokens.clear();
    }
    tokens.push_back(t);
  };
  size_t i = 0;
  Match m = find(0);
  while (i < size) {
    insert(i);
    if (!m.length) {
      add({0, data[i++]});
      m = find(i);
      continue;
    }
    if (m.length < kGood) {
      const Match next = find(i + 1);
      if (next.length > m.length) {
        add({0, data[i++]});
        m = next;
        continue;
      }
    }
    add({static_cast<uint16_t>(m.length), static_cast<uint16_t>(m.distance - 1)});
    const size_t end = i + static_cast<size_t>(m.length);
    for (++i; i < end; ++i) insert(i);
    m = find(i);
  }
  writeBlock(bits, tokens, true);
  bits.end();
  const auto crc = static_cast<uint32_t>(::crc32_z(0, data, size));
  for (int k = 0; k < 4; ++k) out.push_back(static_cast<uint8_t>(crc >> (8 * k)));
  for (int k = 0; k < 4; ++k) out.push_back(static_cast<uint8_t>(size >> (8 * k)));
  return out;
}

}  // namespace dm
