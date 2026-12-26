#include <limits>

#include "check.hpp"
#include "dm/gps_filter.hpp"

using dm::GnssPower;
using dm::GnssQuality;
using dm::GnssSignal;
using dm::GnssTracking;

namespace {

// Eight satellites on L1, and on L5 too if [two]. The first [bent] are [byM] late on L1; the first [flagged] the chip calls reflected.
std::vector<GnssSignal> sky(bool two, int bent = 0, double byM = 0.0, int flagged = 0, double strength = 40.0) {
  std::vector<GnssSignal> v;
  for (int i = 0; i < 8; ++i) {
    const double sent = 1e14 + 1e6 * i;
    v.push_back({1, i, 1575.42e6, strength, true, i < flagged ? 1 : 2, sent - (i < bent ? byM / 0.299792458 : 0.0), 5.0});
    if (two) v.push_back({1, i, 1176.45e6, strength, true, 2, sent - 20.0, 5.0});
  }
  return v;
}

}  // namespace

TEST(signals_of_one_band_change_nothing) {
  GnssQuality q;
  CHECK(q.scale(0.0) == 1.0);
  for (int t = 0; t < 40; ++t) q.signals(t, sky(false, 0, 0.0, 8, 20.0));
  CHECK(q.scale(39.0) == 1.0);
  for (int t = 40; t < 130; ++t) q.signals(t, sky(false));
  CHECK(q.useless());
}

TEST(signals_bent_are_doubted_and_forgotten) {
  GnssQuality q;
  for (int t = 0; t < 30; ++t) q.signals(t, sky(true));
  CHECK(q.scale(29.0) < 1.0 && q.scale(29.0) >= GnssQuality::kTrustMost);
  for (int t = 30; t < 35; ++t) q.signals(t, sky(true, 5, 40.0));
  CHECK(q.scale(34.0) > 1.3 && q.scale(34.0) <= GnssQuality::kTrustLeast);
  CHECK(q.scale(40.0) == 1.0);  // stale
  GnssQuality weak;             // weak alone is no proof
  for (int t = 0; t < 30; ++t) weak.signals(t, sky(true, 0, 0.0, 0, 20.0));
  CHECK(weak.scale(29.0) == 1.0);
}

TEST(signals_only_when_worth_the_power) {
  GnssQuality q;
  CHECK(q.tracking(0, {false, 0, false, 90, false}) == GnssTracking::Off);
  CHECK(q.tracking(0, {true, 0, false, 90, true}) == GnssTracking::Normal);
  CHECK(q.tracking(0, {true, 2, false, 90, true}) == GnssTracking::Off);
  CHECK(q.tracking(0, {true, 0, true, 90, false}) == GnssTracking::Off);
  CHECK(q.tracking(0, {true, 0, false, 19, false}) == GnssTracking::Off);
  CHECK(q.tracking(0, {true, 0, false, 22, false}) == GnssTracking::Off);
  CHECK(q.tracking(0, {true, 0, false, 25, false}) == GnssTracking::Normal);
  for (int t = 0; t < 5; ++t) q.signals(t, sky(true, 0, 0.0, 6));
  CHECK(q.tracking(5, {true, 0, false, 60, false}) == GnssTracking::Full);
  CHECK(q.tracking(5, {true, 1, false, 60, false}) == GnssTracking::Normal);
  CHECK(q.tracking(5, {true, 0, false, 40, false}) == GnssTracking::Normal);
  CHECK(q.tracking(90, {true, 0, false, 60, false}) == GnssTracking::Normal);
}

TEST(signals_doubted_never_let_a_jump_in) {
  dm::GpsFilter g;
  const dm::LatLon from{51.45, -2.59};
  const auto fix = [&](double t, double sideM) {
    dm::GpsFix f;
    f.t = t;
    f.pos = dm::destination(dm::destination(from, 90.0, 20.0 * t), 0.0, sideM);
    f.accuracyM = 5.0;
    f.speedMps = 20.0;
    f.bearingDeg = 90.0;
    return g.update(f);
  };
  for (int t = 0; t <= 20; ++t) {
    g.signals().signals(t, sky(true, 0, 0.0, 8));
    fix(t, 0.0);
  }
  CHECK(g.signals().scale(20.0) > 1.8);
  g.signals().signals(21, sky(true, 0, 0.0, 8));
  const auto e = fix(21, 80.0);
  CHECK(g.rejectedCount() == 1);
  CHECK(dm::distanceM(e.pos, dm::destination(from, 90.0, 420.0)) < 5.0);
}
