#include "check.hpp"
#include "dm/uk_distance.hpp"

namespace {
double yd(double y) { return y * dm::kMetresPerYard; }
double mi(double m) { return m * dm::kMetresPerMile; }
}  // namespace

TEST(display_yards) {
  CHECK_EQ(dm::ukDisplayDistance(yd(300)).value, std::string("300"));
  CHECK_EQ(dm::ukDisplayDistance(yd(300)).unit, std::string("yds"));
  CHECK_EQ(dm::ukDisplayDistance(yd(312)).value, std::string("300"));
  CHECK_EQ(dm::ukDisplayDistance(yd(84)).value, std::string("80"));
  CHECK_EQ(dm::ukDisplayDistance(0).value, std::string("0"));
}

TEST(yards_until_one_mile) {
  CHECK_EQ(dm::ukDisplayDistance(mi(0.25)).value, std::string("440"));
  CHECK_EQ(dm::ukDisplayDistance(mi(0.5)).value, std::string("880"));
  CHECK_EQ(dm::ukDisplayDistance(mi(0.75)).value, std::string("1320"));
  for (int y = 0; y < 1760; ++y) {
    const auto d = dm::ukDisplayDistance(yd(y));
    CHECK_EQ(d.unit, std::string("yds"));
  }
  CHECK_EQ(dm::ukDisplayDistance(mi(1) - 0.001).unit, std::string("yds"));
  CHECK_EQ(dm::ukDisplayDistance(mi(1)).unit, std::string("mi"));
}

TEST(display_miles) {
  CHECK_EQ(dm::ukDisplayDistance(mi(1.0)).value, std::string("1"));
  CHECK_EQ(dm::ukDisplayDistance(mi(6.24)).value, std::string("6.2"));
  CHECK_EQ(dm::ukDisplayDistance(mi(14.4)).value, std::string("14"));
}

TEST(spoken) {
  CHECK_EQ(dm::ukSpokenDistance(yd(300)), std::string("300 yards"));
  CHECK_EQ(dm::ukSpokenDistance(yd(84)), std::string("80 yards"));
  CHECK_EQ(dm::ukSpokenDistance(mi(0.25)), std::string("450 yards"));
  CHECK_EQ(dm::ukSpokenDistance(mi(0.5)), std::string("half a mile"));
  CHECK_EQ(dm::ukSpokenDistance(mi(0.75)), std::string("three quarters of a mile"));
  CHECK_EQ(dm::ukSpokenDistance(mi(1.0)), std::string("1 mile"));
  CHECK_EQ(dm::ukSpokenDistance(yd(980)), std::string("half a mile"));
  CHECK_EQ(dm::ukSpokenDistance(yd(1420)), std::string("three quarters of a mile"));
  CHECK_EQ(dm::ukSpokenDistance(mi(1.5)), std::string("1 and a half miles"));
  CHECK_EQ(dm::ukSpokenDistance(mi(4.1)), std::string("4 miles"));
  CHECK_EQ(dm::ukSpokenDistance(mi(12.3)), std::string("12 miles"));
}
