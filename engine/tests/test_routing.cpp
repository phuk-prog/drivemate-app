#include <cstdio>
#include <fstream>
#include <string>

#include "check.hpp"
#include "dm/routing_core.hpp"

namespace {
std::string tempFile(const std::string& name, const std::string& bytes) {
  const std::string path = "/tmp/dm_test_" + name;
  std::ofstream(path, std::ios::binary) << bytes;
  return path;
}

bool opens(const std::string& path, std::string* why) {
  try {
    dm::RoutingCore::open(path);
    return true;
  } catch (const dm::RoutingError& e) {
    *why = e.what();
    return false;
  }
}
}  // namespace

TEST(routing_core_refuses_missing_file) {
  std::string why;
  CHECK(!opens("/tmp/dm_test_does_not_exist.dmcore", &why));
  CHECK(why.find("Cannot open") != std::string::npos);
}

TEST(routing_core_refuses_wrong_format) {
  std::string why;
  CHECK(!opens(tempFile("bad_magic", std::string("NOTACORE") + std::string(64, '\0')), &why));
  CHECK(why.find("Unsupported") != std::string::npos);
}

TEST(routing_core_refuses_truncated_file) {
  std::string why;
  // A plausible header (1 segment, cell size 1000) and nothing after it.
  std::string h = "DMCORE03";
  auto put = [&](int32_t v) { h.append(reinterpret_cast<const char*>(&v), 4); };
  for (int32_t v : {1, 2, 1, 0, 0, 0, 0, 1000, 0}) put(v);
  CHECK(!opens(tempFile("truncated", h), &why));
  CHECK(why.find("incomplete") != std::string::npos);
}
