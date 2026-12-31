// search_batch FILE < QUESTIONS > ANSWERS: many searches at once, for tools/search/score.py.
// In: id, query, lat, lon (where the car is). Out: id, rank, kind, tier, lat, lon, name, context; and "id  ms  time".
#include <chrono>
#include <cstdio>
#include <iostream>
#include <sstream>
#include <string>

#include "dm/search/search_index.hpp"

int main(int argc, char** argv) {
  if (argc < 2) return std::fprintf(stderr, "usage: search_batch FILE < QUESTIONS\n"), 2;
  const auto ix = dm::search::SearchIndex::open(argv[1]);
  for (std::string line; std::getline(std::cin, line);) {
    std::stringstream ss(line);
    std::string id, q, lat, lon;
    std::getline(ss, id, '\t'), std::getline(ss, q, '\t'), std::getline(ss, lat, '\t'), std::getline(ss, lon, '\t');
    const auto t0 = std::chrono::steady_clock::now();
    const auto r = ix->search(q, dm::LatLon{std::stod(lat), std::stod(lon)}, 20);
    std::printf("%s\tms\t%.2f\n", id.c_str(), std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count());
    for (size_t k = 0; k < r.size(); ++k)
      std::printf("%s\t%zu\t%s\t%d\t%.6f\t%.6f\t%s\t%s\n", id.c_str(), k + 1, dm::search::kindName(r[k].kind), r[k].tier, r[k].pos.lat, r[k].pos.lon, r[k].name.c_str(), r[k].context.c_str());
  }
}
