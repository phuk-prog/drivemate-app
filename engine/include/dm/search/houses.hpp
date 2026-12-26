#pragma once
// House numbers, offline: "12 South Milton Street Plymouth", "12a high st bath",
// "12 PL4 6QF". Only houses that are on the map (OpenStreetMap) with their
// number are in it, each where the map has it. A number that is not there is
// never worked out from its neighbours: the street is offered, saying so.
//
// They are a section at the end of the search file (search_index.hpp), which an
// older app does not look at; an older file does not have one.
//   header:  "DMHOUS01", uint32 streets, uint32 data bytes, uint32 houses, 4 spare bytes
//   streets: 20 bytes each: uint32 name, uint32 context (the search file's strings), int32 lat e5,
//            int32 lon e5 (its middle), uint32 where its houses start in the data;
//            sorted by the words of the name. One street in two parts of town is two of these.
//   data:    for each street, runs of houses with one postcode: its number in the file's postcodes + 1
//            (0 = not known) less the run before's, then how many houses, then for each house, lowest
//            number first: (number less the one before) * 2 + 1 if a letter follows, the letter, and
//            lat and lon e5 less the house before's (the first: the street's middle).
//            All as variable length numbers, 7 bits a byte; the ones that can be negative zigzagged.
//
// Also here: postcodes from addresses, for the places OS Code-Point Open does not
// cover, and the area of a postcode that is not known.

#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

#include "dm/geo.hpp"
#include "dm/search/search_index.hpp"

namespace dm::search {

struct HouseNumber {
  uint32_t number = 0;
  char letter = 0;       // 'A' in 12A, 0 for none
  bool between = false;  // 14 in "12-16": the building is that one, but its number is not written out
  bool operator==(const HouseNumber& o) const { return number == o.number && letter == o.letter; }
};
// The numbers in a house number as mapped: "12a", "12-16" (12, 14, 16), "7;9", "2-12 (even)". Empty when it is
// not a number on the street ("Unit 7", "1 Bridge Cottages").
std::vector<HouseNumber> houseNumbers(std::string_view text);
std::string formatHouse(const HouseNumber& n);  // "12A"

// A search that starts with a house number.
struct HouseQuery {
  HouseNumber house;
  std::string rest;      // "south milton street plymouth"; empty when only a postcode was given
  std::string postcode;  // compact, "" when none
};
std::optional<HouseQuery> houseQuery(std::string_view text);

// The search file's postcodes, sorted: which one, and where.
class PostcodeTable {
 public:
  PostcodeTable() = default;
  PostcodeTable(const uint8_t* base, uint32_t count) : base_(base), count_(count) {}
  std::string_view code(uint32_t i) const;
  LatLon at(uint32_t i) const;
  std::optional<uint32_t> find(std::string_view compact) const;
  // For a whole postcode that is not known: its sector ("BT36 4"), or else its district ("BT36"), and the known
  // postcode nearest the middle of those in it. Empty when none of the district is known.
  struct Area {
    std::string name;
    LatLon pos;
  };
  std::optional<Area> area(std::string_view compact) const;

 private:
  uint32_t lowerBound(std::string_view compact) const;
  const uint8_t* base_ = nullptr;
  uint32_t count_ = 0;
};

// The houses of one search file, read where they lie.
class Houses {
 public:
  Houses() = default;
  // Throws std::runtime_error when the section is damaged.
  Houses(const uint8_t* section, size_t bytes, const char* strings, uint32_t stringBytes, PostcodeTable postcodes);
  uint32_t count() const { return houses_; }

  struct Place {
    LatLon pos;
    double reachM;  // how far out its streets may be
  };
  using PlacesCalled = std::function<std::vector<Place>(const std::string&)>;
  // Houses for the query, best first. `exact`: whether the number was found, and not only 12A for 12 or 12 for 12A.
  std::vector<Result> find(const HouseQuery& q, std::optional<LatLon> near, const PlacesCalled& placesCalled, bool* exact) const;

 private:
  struct House {
    HouseNumber n;
    uint32_t postcode;  // + 1; 0 = not known
    LatLon pos;
  };
  struct Street {
    uint32_t name, context, data;
    LatLon pos;
  };
  Street street(uint32_t i) const;
  const char* str(uint32_t off) const { return off < stringBytes_ ? strings_ + off : ""; }
  std::string key(uint32_t i) const;
  uint32_t lowerBound(const std::string& key) const;
  void each(uint32_t i, const std::function<void(const House&)>& f) const;

  const uint8_t* streetBase_ = nullptr;
  const uint8_t* data_ = nullptr;
  const char* strings_ = nullptr;
  uint32_t streets_ = 0, dataBytes_ = 0, houses_ = 0, stringBytes_ = 0;
  PostcodeTable postcodes_;
};

// What to show first for a search that starts with a house number: the house; or 12A when only that is mapped; or
// the street or postcode, marked "Street only" or "Postcode only". `sure`: the very house was found, in the place asked for.
std::vector<Result> searchHouses(const std::vector<const SearchIndex*>& indexes, const HouseQuery& q,
                                 std::optional<LatLon> near, bool* sure);

// ---- building
struct AddressIn {
  std::string number, street, town, postcode;  // as on the map; any may be empty
  LatLon pos;
};
struct HouseStreetIn {
  std::string name, context;
  struct House {
    HouseNumber n;
    std::string postcode;  // compact, or ""
    LatLon pos;
  };
  std::vector<House> houses;  // sorted by number
};

// Gathers mapped addresses into streets, and into postcodes.
class HouseGatherer {
 public:
  void add(const AddressIn& a);
  // Streets with their houses. `areaOf`: which part of which town a point is in ("Ford, Plymouth").
  // Hands over what was gathered: call once, after postcodes().
  std::vector<HouseStreetIn> streets(const std::function<std::string(LatLon)>& areaOf);
  // Postcodes of Northern Ireland, the Isle of Man and the Channel Islands, each at the address nearest the
  // middle of those that carry it. OS Code-Point Open has the rest of the UK, and better.
  std::vector<PostcodeIn> postcodes() const;

 private:
  struct Rec {
    int32_t lat, lon;  // e6
    uint32_t number, street, town, postcode;
    char letter;
    bool between;
  };
  uint32_t id(const std::string& s);
  std::unordered_map<std::string, uint32_t> ids_;
  std::vector<std::string> texts_;
  std::unordered_map<std::string, std::vector<Rec>> byStreet_;  // by the words of its name
  std::unordered_map<std::string, std::vector<LatLon>> byPostcode_;
};

// The section for the search file. `intern`: puts a text in the file's strings; `postcodes`: sorted, as in the file.
std::string packHouses(std::vector<HouseStreetIn> streets, const std::function<uint32_t(const std::string&)>& intern,
                       const std::vector<PostcodeIn>& postcodes);

}  // namespace dm::search
