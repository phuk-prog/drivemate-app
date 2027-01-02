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

// A misspelling that some shop has for a name is a misspelling all the same; and of many that could be meant, the one close by.
TEST(search_puts_a_slip_right_though_it_is_in_the_file) {
  std::vector<EntryIn> e = {
      {"Park Close", "Redfield, Bristol", Kind::Street, 40, {51.4600, -2.5600}},
      {"Park Close", "Leith, Edinburgh", Kind::Street, 40, {55.9700, -3.1700}},
      {"Clsoe Shave", "Barber \xC2\xB7 Hull", Kind::Poi, 10, {53.7400, -0.3300}},
      {"Seaton Road", "Yeovil", Kind::Street, 40, {50.9400, -2.6300}},
      {"Smeaton Road", "Hotwells, Bristol", Kind::Street, 40, {51.4500, -2.6250}},
  };
  char path[] = "/tmp/dm_search_XXXXXX";
  const int fd = mkstemp(path);
  CHECK(fd >= 0);
  close(fd);
  writeIndex(path, e, {});
  auto ix = SearchIndex::open(path);
  const dm::LatLon bristol{51.4545, -2.5879};
  auto r = ix->search("park clsoe", bristol);
  CHECK(!r.empty() && r[0].context == "Redfield, Bristol");
  // As typed there is one, 35 miles off: it stays first, and the one round the corner comes next.
  r = ix->search("seaton road", bristol);
  CHECK(r.size() >= 2 && r[0].name == "Seaton Road" && r[1].name == "Smeaton Road");
  unlink(path);
}

// People type the town on their letters; a street's own line has only the nearest suburb and town.
TEST(search_thing_and_town) {
  const std::string dot = " \xC2\xB7 ";
  std::vector<EntryIn> e = {
      {"Bristol", "", Kind::City, 169, {51.4538, -2.5973}},
      {"Bath", "", Kind::City, 148, {51.3814, -2.3597}},
      {"Kingswood", "", Kind::Town, 138, {51.4600, -2.5050}},
      {"Newport", "", Kind::City, 153, {51.5860, -2.9939}},
      {"Newport", "", Kind::Town, 110, {50.7004, -1.2952}},
      {"Newport", "Berkeley", Kind::Hamlet, 50, {51.6771, -2.4366}},
      {"Street", "Glastonbury", Kind::Village, 122, {51.1267, -2.7397}},
      {"Kent", "Fordingbridge", Kind::Hamlet, 50, {50.8930, -1.8037}},
      {"Ashford", "", Kind::Town, 143, {51.1486, 0.8723}},
      {"Ashford", "", Kind::Town, 110, {51.4330, -0.4620}},
      {"Bexhill-on-Sea", "", Kind::Town, 139, {50.8419, 0.4709}},
      {"Teewell Avenue", "Staple Hill, Kingswood", Kind::Street, 45, {51.4795, -2.5038}},
      {"Bristol Road", "Whitchurch", Kind::Street, 80, {51.4100, -2.5600}},
      {"Bristol Road", "Hardwicke, Gloucester", Kind::Street, 80, {51.8300, -2.2800}},
      {"London Road", "Walcot, Bath", Kind::Street, 120, {51.3930, -2.3500}},
      {"Bath Road", "Hounslow", Kind::Street, 120, {51.4700, -0.4000}},
      {"London", "", Kind::City, 208, {51.5075, -0.1278}},
      {"Church Road", "Redfield, Kingswood", Kind::Street, 80, {51.4600, -2.5600}},
      {"Church Road", "Caerleon", Kind::Street, 40, {51.6100, -2.9600}},
      {"Church Road", "Carisbrooke", Kind::Street, 40, {50.6900, -1.3100}},
      {"High Street", "Clifton, Bristol", Kind::Street, 40, {51.4600, -2.6100}},
      {"High Street", "Glastonbury", Kind::Street, 80, {51.1280, -2.7370}},
      {"High Street", "Willesborough", Kind::Street, 80, {51.1440, 0.9000}},
      {"Odeon", "Cinema" + dot + "Emersons Green", Kind::Poi, 140, {51.4900, -2.4900}},
      {"The Feathers", "Pub" + dot + "Weston", Kind::Poi, 110, {51.3900, -2.3800}},
      {"Fox & Hounds", "Pub" + dot + "Weston", Kind::Poi, 110, {51.3910, -2.3810}},
      {"Saxon Rise", "Sidley", Kind::Street, 40, {50.8560, 0.4700}},
      {"The Street", "Draycott", Kind::Street, 80, {51.3600, -2.3300}},
      {"St Mary", "Church" + dot + "Weston", Kind::Poi, 90, {51.3800, -2.3600}},
  };
  char path[] = "/tmp/dm_town_XXXXXX";
  const int fd = mkstemp(path);
  CHECK(fd >= 0);
  close(fd);
  writeIndex(path, e, {{"BS16QF", {51.4497, -2.5806}}});
  auto ix = SearchIndex::open(path);
  const dm::LatLon bristol{51.4545, -2.5879}, leeds{53.8, -1.55};
  const auto first = [&](const char* q, dm::LatLon at, const char* name, const char* context) {
    const auto r = ix->search(q, at);
    const bool ok = !r.empty() && r[0].name == name && r[0].context.find(context) != std::string::npos;
    if (!ok) std::printf("  '%s' gave %s (%s)\n", q, r.empty() ? "nothing" : r[0].name.c_str(), r.empty() ? "" : r[0].context.c_str());
    CHECK(ok);
  };
  // The postal town, in every order people type it, and only half typed.
  for (const char* q : {"teewell avenue bristol", "teewell ave, bristol", "bristol, teewell avenue", "teewell avenue near bristol", "teewell avenue brist", "teewell avenue staple hill bristol"})
    first(q, leeds, "Teewell Avenue", "Kingswood");
  first("odeon bristol", bristol, "Odeon", "Cinema");
  first("feathers bath", bristol, "The Feathers", "Pub");
  first("fox and hounds bath", bristol, "Fox & Hounds", "Pub");
  first("the street bath", bristol, "The Street", "Draycott");
  // Short and long names of a town.
  first("saxon rise bexhill", leeds, "Saxon Rise", "Sidley");
  first("saxon rise bexhill-on-sea", leeds, "Saxon Rise", "Sidley");
  // Two places of one name: the bigger, unless the car is at the other or the county is typed.
  first("church road newport", leeds, "Church Road", "Caerleon");
  first("church road newport", {50.70, -1.30}, "Church Road", "Carisbrooke");
  first("church road newport isle of wight", leeds, "Church Road", "Carisbrooke");
  auto r = ix->search("ashford kent", dm::LatLon{51.45, -0.45});
  CHECK(!r.empty() && r[0].kind == Kind::Town && r[0].pos.lon > 0.8);
  first("high street ashford kent", bristol, "High Street", "Willesborough");
  // Streets called after a town are not taken apart, and a village called Street is not every street.
  first("bristol road", bristol, "Bristol Road", "Whitchurch");
  first("bristol road", {51.83, -2.28}, "Bristol Road", "Hardwicke");
  first("london road bath", bristol, "London Road", "Walcot");
  first("bath road", {51.5, -0.3}, "Bath Road", "Hounslow");
  first("high street", bristol, "High Street", "Clifton");
  first("high street street", bristol, "High Street", "Glastonbury");
  // The nearest first when no town is typed.
  first("church road", bristol, "Church Road", "Redfield");
  // One slip in the street or the town.
  first("teewlel avenue bristol", bristol, "Teewell Avenue", "Kingswood");
  first("teewell avenue brsitol", bristol, "Teewell Avenue", "Kingswood");
  // Nowhere near the town typed: not offered.
  CHECK(ix->search("teewell avenue london", bristol).empty());
  first("bs1 6qf", leeds, "BS1 6QF", "Bristol");
  unlink(path);
}

TEST(search_place_with_a_slip_comes_early) {
  std::vector<EntryIn> e = {
      {"Preston", "", Kind::City, 151, {53.7593, -2.6993}},       {"Perton", "Wolverhampton", Kind::Suburb, 90, {52.5957, -2.2034}},
      {"Thorley", "Bishop's Stortford", Kind::Village, 90, {51.8497, 0.1424}}, {"Bangor", "", Kind::City, 142, {54.6626, -5.6679}},
      {"Bagnor", "Newbury", Kind::Hamlet, 50, {51.4200, -1.3500}}, {"London", "", Kind::City, 208, {51.5075, -0.1278}},
      {"Lound", "Retford", Kind::Village, 60, {53.3600, -0.9500}},
  };
  // Things near the car that begin like the words with the slip.
  for (int i = 0; i < 6; ++i) {
    const dm::LatLon at{53.75 + i * 0.01, -2.70};
    e.push_back({"Thorlyn Street", "Preston", Kind::Street, 80, at});
    e.push_back({"Londis", "Convenience \xC2\xB7 Preston", Kind::Poi, 80, at});
  }
  char path[] = "/tmp/dm_slip_XXXXXX";
  const int fd = mkstemp(path);
  CHECK(fd >= 0);
  close(fd);
  writeIndex(path, e, {});
  auto ix = SearchIndex::open(path);
  const dm::LatLon preston{53.76, -2.70};
  auto r = ix->search("preton", preston);
  CHECK(!r.empty() && r[0].name == "Preston");
  r = ix->search("thorly", preston);
  CHECK(!r.empty() && r[0].name == "Thorley");
  // A name that is right stays first, with the big town it may be a slip for next.
  r = ix->search("bagnor", dm::LatLon{54.60, -5.70});
  CHECK(r.size() >= 2u && r[0].name == "Bagnor" && r[1].name == "Bangor");
  // Half typed, it is the city, not a village one slip away.
  r = ix->search("lond", preston);
  CHECK(r.size() >= 2u && r[0].name == "London" && r[1].name == "Londis");
  // Still what is near when it is typed right.
  r = ix->search("londis", preston);
  CHECK(!r.empty() && r[0].name == "Londis");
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
  // Typed, it is the nearest too, and not whatever has those words in its name.
  const auto typed = ix->search("petrol station", dm::LatLon{51.4545, -2.5879});
  CHECK(typed.size() >= 3u && typed[0].name == "Shell" && typed[1].name == "BP");
  CHECK_EQ(ix->search("ev charger", dm::LatLon{51.4545, -2.5879}).size(), 0u);
  unlink(path);
}

TEST(search_kind_of_road_with_a_slip_and_villages_far_away) {
  const dm::LatLon here{51.28, 1.08};
  std::vector<EntryIn> e = {
      {"King's Road", "Canterbury", Kind::Street, 41, {51.285, 1.09}},
      {"St Radigunds", "Car park \xC2\xB7 The King's Mile, Canterbury", Kind::Poi, 110, {51.283, 1.08}},
      {"The Oval", "Canterbury", Kind::Street, 41, {51.27, 1.07}},
      {"The Oval", "Leeds", Kind::Suburb, 10, {53.8, -1.5}},
      {"The Oval", "Clarkston", Kind::Suburb, 10, {55.8, -4.3}},
      {"The Oval", "Hull", Kind::Suburb, 10, {53.7, -0.3}},
  };
  char path[] = "/tmp/dm_road_XXXXXX";
  close(mkstemp(path));
  writeIndex(path, e, {});
  auto ix = SearchIndex::open(path);
  // All of it is in the car park's line as well, but the road is what was meant.
  const auto has = [](const std::vector<dm::search::Result>& r, const char* name, dm::LatLon at) {
    for (size_t i = 0; i < r.size() && i < 3; ++i)
      if (r[i].name == name && dm::distanceM(r[i].pos, at) < 100) return true;
    return false;
  };
  CHECK(has(ix->search("King's Rad", here), "King's Road", {51.285, 1.09}));
  CHECK(has(ix->search("The Obal", here), "The Oval", {51.27, 1.07}));
  // The same again is the same answer; from somewhere else it is not.
  const auto a = ix->search("the oval", here), b = ix->search("the oval", here), c = ix->search("the oval", dm::LatLon{53.8, -1.5});
  CHECK(a.size() == b.size() && a[0].distanceM == b[0].distanceM && a[0].distanceM != c[0].distanceM);
  unlink(path);
}
