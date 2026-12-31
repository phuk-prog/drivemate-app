#include "check.hpp"
#include "dm/uk_distance.hpp"

namespace {
double yd(double y) { return y * dm::kMetresPerYard; }
double mi(double m) { return m * dm::kMetresPerMile; }
}  // namespace

TEST(display_yards_below_a_tenth_of_a_mile) {
  CHECK_EQ(dm::ukDisplayDistance(yd(150)).value, std::string("150"));
  CHECK_EQ(dm::ukDisplayDistance(yd(150)).unit, std::string("yds"));
  CHECK_EQ(dm::ukDisplayDistance(yd(84)).value, std::string("80"));
  CHECK_EQ(dm::ukDisplayDistance(yd(175.9)).value, std::string("170"));
  CHECK_EQ(dm::ukDisplayDistance(0).value, std::string("0"));
}

TEST(display_tenths_from_there) {
  CHECK_EQ(dm::ukDisplayDistance(mi(0.1)).value, std::string("0.1"));
  CHECK_EQ(dm::ukDisplayDistance(mi(0.1)).unit, std::string("mi"));
  CHECK_EQ(dm::ukDisplayDistance(mi(0.5)).value, std::string("0.5"));
  CHECK_EQ(dm::ukDisplayDistance(mi(2.4)).value, std::string("2.4"));
}

TEST(kilometres) {
  CHECK_EQ(dm::metricDisplayDistance(150).value, std::string("150"));
  CHECK_EQ(dm::metricDisplayDistance(150).unit, std::string("m"));
  CHECK_EQ(dm::metricDisplayDistance(990).unit, std::string("km"));
  CHECK_EQ(dm::metricDisplayDistance(1400).value, std::string("1.4"));
  CHECK_EQ(dm::metricSpokenDistance(1000), std::string("1 kilometre"));
  CHECK_EQ(dm::metricSpokenDistance(1500), std::string("1.5 kilometres"));
  CHECK_EQ(dm::metricSpokenDistance(300), std::string("300 metres"));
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
