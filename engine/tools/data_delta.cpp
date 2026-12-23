// Small updates for the routing files (dm/data_delta.hpp).
//   dm_data_delta make OLD NEW OUT.delta
//   dm_data_delta apply OLD IN.delta NEW
//   dm_data_delta pack IN.pmtiles OUT.pmtiles
#include <cstdio>
#include <exception>
#include <string>

#include "dm/data_delta.hpp"

int main(int argc, char** argv) {
  const std::string what = argc > 1 ? argv[1] : "";
  if (!((argc == 5 && (what == "make" || what == "apply")) || (argc == 4 && what == "pack"))) {
    std::fprintf(stderr, "usage: dm_data_delta make OLD NEW OUT.delta | apply OLD IN.delta NEW | pack IN OUT\n");
    return 2;
  }
  try {
    if (what == "make") dm::makeDelta(argv[2], argv[3], argv[4]);
    else if (what == "pack") dm::rewritePack(argv[2], argv[3]);
    else dm::applyDelta(argv[2], argv[3], argv[4]);
  } catch (const std::exception& e) {
    std::fprintf(stderr, "%s\n", e.what());
    return 1;
  }
  return 0;
}
