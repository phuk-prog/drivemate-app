// House numbers offline, and postcodes that OS Code-Point Open does not have.

#include <unistd.h>

#include <algorithm>
#include <cstdio>
#include <fstream>
#include <iterator>
#include <string>

#include "check.hpp"
#include "dm/search/houses.hpp"
#include "dm/search/search_index.hpp"

using namespace dm::search;
using dm::LatLon;

namespace {

std::string numbers(std::string_view text) {
  std::string s;
  for (const auto& n : houseNumbers(text)) s += (s.empty() ? "" : " ") + formatHouse(n);
  return s;
}

struct TempFile {
  char path[32] = "/tmp/dm_houses_XXXXXX";
  TempFile() { close(mkstemp(path)); }
  ~TempFile() { unlink(path); }
};

const LatLon kPlymouth{50.3755, -4.1427}, kBath{51.3813, -2.3596};

std::unique_ptr<SearchIndex> town(const TempFile& f, bool withHouses = true) {
  std::vector<EntryIn> e = {
      {"Plymouth", "", Kind::City, 160, kPlymouth},
      {"Bath", "", Kind::City, 150, kBath},
      {"Saltash", "", Kind::Town, 120, {50.4080, -4.2110}},
      {"Bradford", "", Kind::City, 170, {53.7950, -1.7594}},
      {"South Milton Street", "Ford, Plymouth", Kind::Street, 45, {50.3870, -4.1640}},
      {"High Street", "Kingsmead, Bath", Kind::Street, 80, {51.3825, -2.3592}},
      {"High Street", "Bradford", Kind::Street, 80, {53.7950, -1.7500}},
      {"5 Guys", "Fast food \xC2\xB7 Plymouth", Kind::Poi, 90, {50.3710, -4.1430}},
  };
  std::vector<PostcodeIn> p = {{"PL46QF", {50.3871, -4.1641}}, {"PL46QG", {50.3890, -4.1600}}, {"BA15AQ", {51.3825, -2.3592}}};
  if (!withHouses) {
    writeIndex(f.path, e, p);
    return SearchIndex::open(f.path);
  }
  HouseGatherer g;
  g.add({"12", "South Milton Street", "Plymouth", "PL4 6QF", {50.38701, -4.16402}});
  g.add({"12", "South Milton St", "", "", {50.38702, -4.16401}});  // a shop in it: the same house
  g.add({"14-18", "South Milton Street", "Plymouth", "PL4 6QF", {50.38711, -4.16422}});
  g.add({"16", "South Milton Street", "Plymouth", "", {50.38719, -4.16431}});  // mapped by itself too
  g.add({"20A", "South Milton Street", "Plymouth", "PL4 6QG", {50.38731, -4.16452}});
  g.add({"7", "Guys Lane", "Plymouth", "", {50.3800, -4.1400}});
  g.add({"5", "Guys Lane", "Plymouth", "", {50.3801, -4.1401}});
  g.add({"12a", "High Street", "Bath", "BA1 5AQ", {51.38252, -2.35921}});
  g.add({"12", "High Street", "Bradford", "", {53.79502, -1.75001}});
  g.add({"3", "Fore Street", "Saltash", "", {50.4081, -4.2100}});
  g.add({"Unit 7", "High Street", "Bath", "", {51.3830, -2.3590}});
  auto more = g.postcodes();
  p.insert(p.end(), more.begin(), more.end());
  writeIndex(f.path, e, p, g.streets([](LatLon at) -> std::string {
    return at.lat < 50.4 ? "Ford, Plymouth" : at.lat < 51 ? "Plymouth" : at.lat < 52 ? "Kingsmead, Bath" : "Bradford";
  }));
  return SearchIndex::open(f.path);
}

double off(const Result& r, LatLon at) { return dm::distanceM(r.pos, at); }

}  // namespace

TEST(houses_numbers_as_mapped) {
  CHECK_EQ(numbers("12"), std::string("12"));
  CHECK_EQ(numbers("12a"), std::string("12A"));
  CHECK_EQ(numbers("12-16"), std::string("12 14 16"));
  CHECK_EQ(numbers("1 - 4"), std::string("1 2 3 4"));
  CHECK_EQ(numbers("7;9a"), std::string("7 9A"));
  CHECK_EQ(numbers("8,10, 12"), std::string("8 10 12"));
  CHECK_EQ(numbers("2-6 (even)"), std::string("2 4 6"));
  CHECK_EQ(numbers("47A-47C"), std::string("47A 47B 47C"));
  CHECK_EQ(numbers("8-8A"), std::string("8 8A"));
  CHECK_EQ(numbers("12/3"), std::string("12"));  // flat 3
  for (const char* no : {"", "Unit 7", "1 Bridge Cottages", "A5", "12th", "The Mill", "9-2", "0", "1-900"}) CHECK_EQ(numbers(no), std::string());
}

TEST(houses_queries) {
  auto q = houseQuery("12a high st, bath");
  CHECK(q && formatHouse(q->house) == "12A" && q->rest == "high st bath" && q->postcode.empty());
  q = houseQuery("12 PL4 6QF");
  CHECK(q && q->house.number == 12 && q->rest.empty() && q->postcode == "PL46QF");
  q = houseQuery("12 South Milton Street, Plymouth, pl46qf");
  CHECK(q && q->rest == "South Milton Street Plymouth" && q->postcode == "PL46QF");
  q = houseQuery("Flat 3, 12 High Street");
  CHECK(q && q->house.number == 12 && q->rest == "High Street");
  for (const char* no : {"high street", "12", "12th avenue", "bs1 6qf", "3 4"}) CHECK(!houseQuery(no));
}

TEST(houses_found_by_street_and_by_postcode) {
  const TempFile f;
  const auto ix = town(f);
  CHECK_EQ(ix->houseCount(), 10u);
  const LatLon twelve{50.38701, -4.16402};
  // In full, short, still being typed, with the postcode, and from the other end of the country.
  for (const char* q : {"12 South Milton Street Plymouth", "12 south milton st", "12 s milton stre", "12 PL4 6QF", "12 pl46qf",
                        "12 South Milton Street, Plymouth, PL4 6QF", "flat 2, 12 south milton street plymouth", "12 south milton street plymouth devon"})
    for (const LatLon car : {kPlymouth, LatLon{55.95, -3.19}}) {
      const auto r = ix->search(q, car);
      CHECK(!r.empty() && r[0].kind == Kind::Address && r[0].name == "12 South Milton Street" && off(r[0], twelve) < 3);
    }
  auto r = ix->search("12 South Milton Street Plymouth", kPlymouth);
  CHECK_EQ(r.size(), 1u);  // the shop in it is not another
  CHECK_EQ(r[0].context, std::string("Ford, Plymouth"));
  // A building for several numbers has them all; one that is mapped by itself is where it is mapped.
  r = ix->search("18 south milton street", kPlymouth);
  CHECK(!r.empty() && r[0].name == "18 South Milton Street" && off(r[0], {50.38711, -4.16422}) < 3);
  r = ix->search("16 south milton street", kPlymouth);
  CHECK(!r.empty() && off(r[0], {50.38719, -4.16431}) < 3);
  r = ix->search("12a high st bath", kPlymouth);
  CHECK(!r.empty() && r[0].name == "12A High Street" && r[0].context == "Kingsmead, Bath");
  // Its own town, though another is the nearest: from the address.
  r = ix->search("3 fore street saltash", kBath);
  CHECK(!r.empty() && r[0].kind == Kind::Address && r[0].context == "Saltash");
  // A name that begins with a number is still found first.
  r = ix->search("5 guys", kPlymouth);
  CHECK(!r.empty() && r[0].name == "5 Guys");
}

TEST(houses_not_on_the_map_are_never_made_up) {
  const TempFile f;
  const auto ix = town(f);
  // Not between 12 and 16 on our say-so: the street, and it says so.
  auto r = ix->search("13 South Milton Street Plymouth", kPlymouth);
  CHECK(!r.empty() && r[0].kind == Kind::Street && r[0].name == "South Milton Street");
  CHECK_EQ(r[0].context, std::string("Street only \xC2\xB7 Ford, Plymouth"));
  for (const auto& x : r) CHECK(x.kind != Kind::Address);
  // 20A is offered for 20, by its own name.
  r = ix->search("20 south milton street", kPlymouth);
  CHECK(!r.empty() && r[0].name == "20A South Milton Street");
  // Number 99 of a known postcode: the postcode, saying so.
  r = ix->search("99 PL4 6QF", kPlymouth);
  CHECK(!r.empty() && r[0].kind == Kind::Postcode && r[0].context.rfind("Postcode only", 0) == 0);
  // The street close by before a house with that number in a street of the same name 200 miles away.
  r = ix->search("12 high street", kBath);
  CHECK(r.size() >= 2 && r[0].context == "Street only \xC2\xB7 Kingsmead, Bath" && r[1].context == "Bradford");
  // But the town asked for wins, however far.
  r = ix->search("12 high street bradford", kBath);
  CHECK(!r.empty() && r[0].kind == Kind::Address && r[0].context == "Bradford");
}

TEST(houses_older_file_still_opens) {
  const TempFile f;
  const auto ix = town(f, false);
  CHECK_EQ(ix->houseCount(), 0u);
  const auto r = ix->search("12 South Milton Street Plymouth", kPlymouth);
  CHECK(!r.empty() && r[0].context == "Street only \xC2\xB7 Ford, Plymouth");
  // A file cut short is refused, not read past its end.
  const TempFile g;
  town(g);
  std::ifstream in(g.path, std::ios::binary);
  std::string all((std::istreambuf_iterator<char>(in)), {});
  const TempFile h;
  std::ofstream(h.path, std::ios::binary) << all.substr(0, all.size() - 8);
  bool refused = false;
  try {
    SearchIndex::open(h.path);
  } catch (const std::exception&) {
    refused = true;
  }
  CHECK(refused);
}

TEST(postcodes_from_addresses) {
  const TempFile f;
  HouseGatherer g;
  const LatLon home{54.6800, -5.9600};
  for (int i = 0; i < 5; ++i) g.add({std::to_string(i + 1), "Antrim Road", "Newtownabbey", "BT36 4AB", {54.6800 + i * 1e-4, -5.9600}});
  g.add({"9", "Antrim Road", "Belfast", "BT36 4AB", {54.3000, -6.9000}});  // typed on the wrong house
  g.add({"", "", "", "bt36 4ad", {54.6830, -5.9610}});
  g.add({"1", "Shore Road", "", "BT36 7XY", {54.6600, -5.9200}});
  g.add({"1", "Royal Avenue", "Belfast", "BT3 9AA", {54.6010, -5.9300}});
  g.add({"1", "High Street", "Bath", "BA1 5AQ", {51.3825, -2.3592}});  // Code-Point Open has it
  g.add({"1", "High Street", "Bath", "BT36", {51.3825, -2.3592}});
  const auto pc = g.postcodes();
  CHECK_EQ(pc.size(), 4u);
  writeIndex(f.path, {{"Newtownabbey", "", Kind::Town, 140, {54.6690, -5.9040}}}, pc);
  const auto ix = SearchIndex::open(f.path);
  auto r = ix->search("bt36 4ab", home);
  CHECK(r.size() == 1 && r[0].kind == Kind::Postcode && off(r[0], {54.6802, -5.9600}) < 5);
  // One that is not on the map: its sector, or its district, called an area and not that postcode.
  r = ix->search("BT36 4ZZ", home);
  CHECK(r.size() == 1 && r[0].name == "BT36 4 area" && r[0].kind != Kind::Postcode);
  CHECK(!r.empty() && r[0].context.rfind("BT36 4ZZ is not on the map", 0) == 0);
  r = ix->search("BT361ZZ", home);
  CHECK(r.size() == 1 && r[0].name == "BT36 area");
  CHECK(ix->search("BT99 1ZZ", home).empty());
}
