#pragma once
// Offline search: places, streets, postcodes (and, from detailed regions,
// shops and other points of interest and house addresses).
//
// File "DMSRCH01" (little endian), memory-mapped:
//   header: magic, uint32 entries, words, string bytes, postcodes, bytes of
//              house numbers (0 = none, as in older files), 3 spare
//   entries:   20 bytes each: int32 lat e6, int32 lon e6, uint32 name, uint32
//              context (offsets into strings), uint8 kind, uint8 importance, 2 spare
//   words:     8 bytes each: uint32 word (string offset), uint32 entry; sorted by
//              word text then entry. A name's words (see text.hpp) point at it.
//   strings:   UTF-8, each ended by a zero byte
//   postcodes: 16 bytes each: 8 characters (compact capitals, padded with
//              spaces), int32 lat e6, int32 lon e6; sorted
//   houses:    house numbers by street, see houses.hpp
// Sections start on 8-byte boundaries.

#include <cstdint>
#include <deque>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <mutex>
#include <string_view>
#include <vector>

#include "dm/geo.hpp"

namespace dm::search {

enum class Kind : uint8_t {
  City = 0, Town, Suburb, Village, Hamlet, Locality, Street, Postcode, Poi, Address, Count
};
const char* kindName(Kind k);

struct Result {
  std::string name;
  std::string context;  // where it is: "Bedminster, Bristol"
  Kind kind = Kind::Street;
  LatLon pos;
  double distanceM = -1;  // from `near`, when given
  int tier = 0;           // 0 = name starts with the words typed ... 3 = only with the area's name
  double score = 0;       // lower is better
};

class Houses;
class SearchIndex;
struct HouseQuery;
struct HouseStreetIn;
std::vector<Result> searchHouses(const std::vector<const SearchIndex*>&, const HouseQuery&, std::optional<LatLon>, bool*);

class SearchIndex {
 public:
  static std::unique_ptr<SearchIndex> open(const std::string& path);  // throws std::runtime_error
  ~SearchIndex();
  SearchIndex(const SearchIndex&) = delete;
  SearchIndex& operator=(const SearchIndex&) = delete;

  // Best first. `near`: the car or the map's centre, so nearer matches win ties.
  std::vector<Result> search(std::string_view query, std::optional<LatLon> near, size_t limit = 20) const;

  // Places to go of one kind near a point ("Petrol station", "Car park", "EV
  // charging"), nearest first.
  std::vector<Result> nearby(const std::vector<std::string>& kinds, LatLon near, double radiusM, size_t limit = 20) const;

  // The town (or village) a point is in or near, for naming postcodes: "Chorley".
  // "" when nothing is within a few miles.
  std::string nearestPlace(LatLon at) const;

  uint32_t entryCount() const { return entries_; }
  uint32_t postcodeCount() const { return postcodes_; }
  uint32_t houseCount() const;  // 0 for a file without house numbers

 private:
  friend std::vector<Result> searchAll(const std::vector<const SearchIndex*>&, std::string_view, std::optional<LatLon>,
                                       size_t);
  friend std::vector<Result> searchFresh(const std::vector<const SearchIndex*>&, std::string_view, std::optional<LatLon>, size_t);
  friend std::vector<Result> searchHouses(const std::vector<const SearchIndex*>&, const HouseQuery&, std::optional<LatLon>,
                                          bool*);
  SearchIndex();
  const char* str(uint32_t off) const;
  // Word index range for words starting with `prefix`.
  std::pair<uint32_t, uint32_t> wordRange(std::string_view prefix) const;
  // The same for that word only.
  std::pair<uint32_t, uint32_t> wholeWordRange(std::string_view word) const;
  Result result(uint32_t entry, int tier, double score, std::optional<LatLon> near) const;
  void searchNames(std::string_view query, std::optional<LatLon> near, std::vector<Result>& out, uint32_t* budget = nullptr) const;
  // Towns, suburbs and villages with exactly this name (its words, folded, with a space between); quick, for trying
  // many spellings. `cost` is added to their score.
  void placesCalled(std::string_view key, std::optional<LatLon> near, double cost, std::vector<Result>& out) const;
  // The best three places whose whole name is one slip away from what was typed.
  void placesMeantBySlip(const std::vector<std::string>& typed, std::optional<LatLon> near, std::vector<Result>& out) const;
  // What may have been meant: the same with one slip put right (two letters swapped, one wrong, one missing or one too many), those soonest
  // read first. `begun`: the last word is the start of one. `none`: nothing at all has these words, so a word that is often there may be wrong too.
  // `road`: only the last word, where it is a slip for a kind of road ("kings rad", "the clse").
  struct Slips {
    bool begun = false, none = false, road = false;
  };
  std::vector<std::string> corrected(std::string_view query, Slips how) const;
  // What is called all of these words (and maybe more), for a corrected search: quick, as many are tried. Reads no more than `budget`.
  void calledAll(std::string_view query, std::optional<LatLon> near, double cost, std::vector<Result>& out, uint32_t* budget) const;
  // The first word in the index that is `s` or comes after it.
  std::string_view firstWordFrom(std::string_view s) const;
  void searchPostcodes(std::string_view compact, std::optional<LatLon> near, std::vector<Result>& out) const;
  // For a whole postcode that is not known: its sector or district, named as the area it is.
  void searchPostcodeArea(std::string_view compact, std::optional<LatLon> near, std::vector<Result>& out) const;

  int fd_ = -1;
  void* map_ = nullptr;
  size_t size_ = 0;
  const uint8_t* entryBase_ = nullptr;
  const uint8_t* wordBase_ = nullptr;
  const char* strings_ = nullptr;
  const uint8_t* postcodeBase_ = nullptr;
  std::unique_ptr<Houses> houses_;  // null when the file has none
  uint32_t entries_ = 0, words_ = 0, stringBytes_ = 0, postcodes_ = 0;
  // A place that some of the words typed may mean.
  struct Where {
    LatLon pos;
    std::string_view name;
    double sizeKm = 0, reachKm = 0;  // where its houses end about, and how far away it is still given as the town
    double cost = 0;                 // more for a small one
    bool region = false;             // a county: all of it is as near
  };
  friend void searchWithPlace(const std::vector<const SearchIndex*>&, std::string_view, std::optional<LatLon>, std::vector<Result>&, uint32_t*);
  void placesMeant(std::span<const std::string> typed, bool typing, std::vector<Where>& out) const;
  void searchIn(std::vector<std::string> thing, bool typing, const std::vector<Where>& where, double cost, std::optional<LatLon> near, std::vector<Result>& out,
                uint32_t* budget) const;

  // Towns and villages (entry numbers), and every place's name in order, gathered the first time they are needed.
  struct PlaceName {
    uint32_t text, entry;
  };
  void gatherPlaces() const;
  std::span<const PlaceName> placesStarting(std::string_view key) const;
  // The last answers: what was typed a moment ago is asked for again when a letter is taken back or a screen comes back.
  struct Kept {
    std::string query;
    std::vector<const SearchIndex*> files;
    std::optional<LatLon> near;
    size_t limit = 0;
    std::vector<Result> out;
  };
  mutable std::mutex keptLock_;
  mutable std::deque<Kept> kept_;
  mutable std::once_flag placesOnce_;
  mutable std::vector<uint32_t> places_;
  mutable std::vector<PlaceName> placeNames_;
  mutable std::string placeText_;
};

// Several index files (UK-wide plus detailed regions) searched as one.
std::vector<Result> searchAll(const std::vector<const SearchIndex*>& indexes, std::string_view query,
                              std::optional<LatLon> near, size_t limit = 20);

// ---- writing (the builder and region indexing)
struct EntryIn {
  std::string name, context;
  Kind kind = Kind::Street;
  uint8_t importance = 0;  // 0..255, higher shows first among equals
  LatLon pos;
};
struct PostcodeIn {
  std::string compact;  // "BS16QF"
  LatLon pos;
};
void writeIndex(const std::string& path, std::vector<EntryIn> entries, std::vector<PostcodeIn> postcodes);
// With house numbers (houses.hpp).
void writeIndex(const std::string& path, std::vector<EntryIn> entries, std::vector<PostcodeIn> postcodes,
                std::vector<HouseStreetIn> houses);

}  // namespace dm::search
