#pragma once
// Road details beside the routing core (uk.dmcore.ways, written by
// Drivemate-map/tools/routing_core/export.py): names, numbers,
// lanes, speed limits per way, and the signals, crossings, cameras and
// mini-roundabouts per node.
//
// File (little endian): "DMWAYS01" or "DMWAYS02", 64 hex characters of the
// source map's SHA-256, int32 counts (ways, nodes, tag sets) and, in format 2,
// five more (enforcement relations, relation-node pairs, motorway ends,
// places, place cells). Then way ids (int64, sorted), each way's tag set
// (int32), node ids (sorted), each node's tag set, where each tag set starts
// (sets + 1), then the tag sets as flat JSON objects of strings. Format 2's
// extra sections follow; this reader checks their sizes but does not use them yet.

#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

namespace dm {

// A way's or node's tags.
class Tags {
 public:
  Tags() = default;
  explicit Tags(std::vector<std::pair<std::string, std::string>> kv) : kv_(std::move(kv)) {}
  // The value, or "" when the tag is absent.
  const std::string& get(std::string_view key) const;
  bool has(std::string_view key) const;
  const std::vector<std::pair<std::string, std::string>>& all() const { return kv_; }

 private:
  std::vector<std::pair<std::string, std::string>> kv_;
};

// Where guidance gets tags from: the real file, or a table in tests.
class TagSource {
 public:
  virtual ~TagSource() = default;
  virtual const Tags* way(int64_t id) const = 0;   // null if unknown
  virtual const Tags* node(int64_t id) const = 0;  // null if the node has no tags
};

class WayTagsFile : public TagSource {
 public:
  static std::unique_ptr<WayTagsFile> open(const std::string& path);  // throws RoutingError
  ~WayTagsFile() override;
  const Tags* way(int64_t id) const override;
  const Tags* node(int64_t id) const override;
  const std::string& sourceSha() const { return sourceSha_; }

 private:
  WayTagsFile() = default;
  const Tags* find(int64_t id, uint64_t ids, uint64_t sets, int32_t count) const;
  const Tags* set(int32_t n) const;
  int fd_ = -1;
  void* map_ = nullptr;
  size_t size_ = 0;
  std::string sourceSha_;
  int32_t wayCount_ = 0, nodeCount_ = 0, setCount_ = 0;
  uint64_t wayIds_ = 0, waySets_ = 0, nodeIds_ = 0, nodeSets_ = 0, setStarts_ = 0, blob_ = 0;
  mutable std::unordered_map<int32_t, std::unique_ptr<Tags>> parsed_;
};

// Parses a flat JSON object whose values are strings, e.g. {"name":"A","ref":"B1"}.
// Returns false on anything else.
bool parseFlatJson(std::string_view text, std::vector<std::pair<std::string, std::string>>* out);

// Speed limit in mph from a way's tags (UK rules: national limits by road
// type), or 0 when not known.
int advisedSpeedMph(const Tags& way);  // below the limit, from maxspeed:advisory; 0: none
int speedLimitMph(const Tags& way);

}  // namespace dm
