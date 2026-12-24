// Offline search: word rules, postcodes, ranking.

#include <unistd.h>

#include <cstdio>
#include <string>

#include "check.hpp"
#include "dm/search/search_index.hpp"
#include "dm/search/text.hpp"

using namespace dm::search;

TEST(search_words_fold_and_shorten) {
  const auto w = words("St Mary's Road");
  CHECK_EQ(w.size(), 3u);
  CHECK_EQ(w[0], std::string("st"));
  CHECK_EQ(w[1], std::string("marys"));
  CHECK_EQ(w[2], std::string("rd"));
  CHECK(words("Saint Marys Rd") == w);
  CHECK(words("Ffordd Ŵyn-Glân") == (std::vector<std::string>{"ffordd", "wyn", "glan"}));
  CHECK(words("Café Rouge") == (std::vector<std::string>{"cafe", "rouge"}));
  const auto alts = typingAlternatives("stre");
  CHECK_EQ(alts.size(), 2u);
  CHECK_EQ(alts[1], std::string("st"));
}

TEST(search_postcode_queries) {
  CHECK_EQ(postcodeQuery("bs1 6qf"), std::string("BS16QF"));
  CHECK_EQ(postcodeQuery("BS1"), std::string("BS1"));
  CHECK_EQ(postcodeQuery("SW1A 1AA"), std::string("SW1A1AA"));
  CHECK_EQ(postcodeQuery("bristol"), std::string(""));
  CHECK_EQ(postcodeQuery("high st"), std::string(""));
  CHECK(isFullPostcode("BS16QF"));
  CHECK(!isFullPostcode("BS16"));
  CHECK_EQ(formatPostcode("SW1A1AA"), std::string("SW1A 1AA"));
}

TEST(search_index_round_trip_and_ranking) {
  std::vector<EntryIn> e = {
      {"High Street", "Old City, Bristol", Kind::Street, 80, {51.4549, -2.5927}},
      {"High Street", "Keynsham", Kind::Street, 80, {51.4163, -2.4987}},
      {"High Street", "Camden, London", Kind::Street, 80, {51.539, -0.142}},
      {"Bedminster", "Bristol", Kind::Suburb, 100, {51.4367, -2.6042}},
      {"Bedminster Parade", "Bristol", Kind::Street, 80, {51.4448, -2.5926}},
      {"St Mary's Road", "Leigh Woods, Bristol", Kind::Street, 40, {51.453, -2.638}},
      {"High Street", "Kingsmead, Bath", Kind::Street, 80, {51.3825, -2.3592}},
      {"Bathurst High School", "School \xC2\xB7 Walsall", Kind::Poi, 120, {52.58, -1.98}},
      {"Paddington", "Station \xC2\xB7 Paddington, London", Kind::Poi, 180, {51.5155, -0.1754}},
      {"Paddington Fire Station", "Fire station \xC2\xB7 Westbourne Green, London", Kind::Poi, 70, {51.52, -0.19}},
      {"Edinburgh Castle", "Pub \xC2\xB7 Ancoats, Manchester", Kind::Poi, 110, {53.485, -2.226}},
      {"Edinburgh Castle", "Castle \xC2\xB7 Old Town, Edinburgh", Kind::Poi, 200, {55.9486, -3.1999}},
      {"Penzance", "", Kind::Town, 130, {50.1186, -5.5371}},
      {"Bristol", "", Kind::City, 250, {51.4545, -2.5879}},
      {"Bristol", "Pub \xC2\xB7 Ancoats, Manchester", Kind::Poi, 110, {53.481, -2.241}},
      {"Penzance", "Station \xC2\xB7 Treneere, Penzance", Kind::Poi, 180, {50.1217, -5.5328}},
  };
  std::vector<PostcodeIn> p = {{"BS16QF", {51.4497, -2.5806}}, {"BS11AA", {51.458, -2.574}},
                               {"BS101AA", {51.49, -2.61}}, {"BS12AB", {51.457, -2.593}}};
  char path[] = "/tmp/dm_search_XXXXXX";
  const int fd = mkstemp(path);
  CHECK(fd >= 0);
  close(fd);
  writeIndex(path, e, p);
  auto ix = SearchIndex::open(path);
  CHECK_EQ(ix->entryCount(), 16u);
  CHECK_EQ(ix->postcodeCount(), 4u);
  const dm::LatLon bristol{51.4545, -2.5879};
  // Nearest High Street first.
  auto r = ix->search("high st", bristol);
  CHECK(r.size() >= 3u);
  CHECK_EQ(r[0].context, std::string("Old City, Bristol"));
  // A whole word typed is not the start of another ("bath" is not "Bathurst").
  r = ix->search("high st bath", bristol);
  CHECK_EQ(r[0].context, std::string("Kingsmead, Bath"));
  // What a place is counts ("station"), and so does its town ("edinburgh").
  r = ix->search("paddington station", bristol);
  CHECK(r[0].context.rfind("Station", 0) == 0);
  r = ix->search("penzance", bristol);
  CHECK(r[0].kind == Kind::Town);
  r = ix->search("edinburgh castle", bristol);
  CHECK(r[0].context.find("Edinburgh") != std::string::npos);
  // The area's name narrows it, wherever the car is.
  r = ix->search("high street london", bristol);
  CHECK_EQ(r.size(), 1u);
  CHECK_EQ(r[0].context, std::string("Camden, London"));
  // The place itself before streets named after it; still being typed works.
  r = ix->search("bedminster", bristol);
  CHECK(r[0].kind == Kind::Suburb);
  r = ix->search("bedminster par", bristol);
  CHECK_EQ(r[0].name, std::string("Bedminster Parade"));
  r = ix->search("saint marys roa", bristol);
  CHECK_EQ(r.size(), 1u);
  // Postcodes: whole, and the first half (BS1, not BS10).
  r = ix->search("bs1 6qf", bristol);
  CHECK_EQ(r.size(), 1u);
  CHECK_EQ(r[0].name, std::string("BS1 6QF"));
  CHECK_EQ(r[0].context, std::string("Bristol"));  // named by the nearest town
  CHECK_EQ(ix->nearestPlace({50.12, -5.54}), std::string("Penzance"));
  CHECK_EQ(ix->nearestPlace({57.0, -4.0}), std::string(""));
  r = ix->search("BS1", bristol);
  CHECK_EQ(r.size(), 3u);
  for (const auto& x : r) CHECK(x.name.rfind("BS1 ", 0) == 0);
  CHECK(ix->search("x", bristol).empty());
  // A slip of the finger: swapped, missing, doubled and wrong letters, also while still typing.
  for (const char* q : {"pnezance", "penznce", "pennzance", "penzamce", "penzamc"}) {
    r = ix->search(q, bristol);
    CHECK(!r.empty());
    if (!r.empty()) CHECK_EQ(r[0].name, std::string("Penzance"));
  }
  r = ix->search("bedmisnter parade", bristol);
  CHECK(!r.empty() && r[0].name == "Bedminster Parade");
  // One slip in a name of several words, the short ones too.
  for (const char* q : {"edinburhg castle", "edinburgh castel", "bedminster paade"}) CHECK(!ix->search(q, bristol).empty());
  // A name that is right as typed keeps its place at the top.
  r = ix->search("bristol", bristol);
  CHECK(!r.empty() && r[0].name == "Bristol");
  // The city first, however far, not the local pub named after it.
  r = ix->search("bristol", dm::LatLon{53.48, -2.24});
  CHECK(!r.empty() && r[0].kind == Kind::City);
  CHECK(ix->search("qqqqzzzz", bristol).empty());
  unlink(path);
}

TEST(search_nearby_by_kind) {
  std::vector<EntryIn> e = {
      {"Shell", "Petrol station \xC2\xB7 Bedminster, Bristol", Kind::Poi, 150, {51.440, -2.600}},
      {"BP", "Petrol station \xC2\xB7 Clifton, Bristol", Kind::Poi, 150, {51.460, -2.620}},
      {"Esso", "Petrol station \xC2\xB7 Cardiff", Kind::Poi, 150, {51.48, -3.18}},
      {"NCP", "Car park \xC2\xB7 Old City, Bristol", Kind::Poi, 110, {51.455, -2.59}},
      {"Petrol Station Road", "Bristol", Kind::Street, 40, {51.45, -2.59}},
  };
  char path[] = "/tmp/dm_near_XXXXXX";
  const int fd = mkstemp(path);
  close(fd);
  writeIndex(path, e, {});
  auto ix = SearchIndex::open(path);
  const auto r = ix->nearby({"Petrol station"}, {51.4545, -2.5879}, 10000);
  CHECK_EQ(r.size(), 2u);  // not Cardiff (too far), not the street
  CHECK_EQ(r[0].name, std::string("Shell"));
  CHECK(r[0].distanceM < r[1].distanceM);
  unlink(path);
}
