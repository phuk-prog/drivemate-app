#include "dm/gnss_quality.hpp"

#include <algorithm>
#include <cmath>
#include <limits>

namespace dm {
namespace {

constexpr double kL1 = 1575.42e6, kL5 = 1176.45e6;
constexpr double kMetresPerNs = 0.299792458;
constexpr double kSplitM = 10.0;    // bands this far from their usual difference: one came the long way
constexpr double kAgreeM = 4.0;
constexpr int kSettled = 8;         // seconds before a satellite's usual difference counts
constexpr double kStaleS = 3.0;     // older than this says nothing about a fix
constexpr double kForgetS = 10.0;
constexpr double kTroubled = 1.3;

struct Sat {
  const GnssSignal* l1 = nullptr;
  const GnssSignal* l5 = nullptr;
  bool used = false;
  bool flagged = false, told = false;
  double best = 0.0;
};

bool isL1(double hz) { return std::isnan(hz) || (hz > 1550e6 && hz < 1620e6); }
bool isL5(double hz) { return hz > 1160e6 && hz < 1215e6; }

// A system can have two signals in a band (B1I and B1C): the one nearest the middle.
void keep(const GnssSignal*& now, const GnssSignal& s, double middle) {
  const auto off = [&](const GnssSignal& g) { return std::isnan(g.carrierHz) ? 0.0 : std::fabs(g.carrierHz - middle); };
  if (!now || off(s) < off(*now)) now = &s;
}

bool timed(const GnssSignal* s) {
  return s && std::isfinite(s->sentNs) && std::isfinite(s->sentSigmaNs) && s->sentSigmaNs >= 0.0 && s->sentSigmaNs < 30.0;
}

}  // namespace

void GnssQuality::signals(double t, const std::vector<GnssSignal>& all) {
  if (!std::isfinite(t) || t <= t_) return;
  if (t - t_ > kForgetS) scale_ = 1.0, clearInRow_ = 0;
  t_ = t;

  std::map<std::pair<int, int>, Sat> sats;
  bool anyUsed = false;
  for (const auto& s : all) {
    if (!std::isfinite(s.cn0DbHz) || s.cn0DbHz < 15.0) continue;  // as good as not heard
    const bool one = isL1(s.carrierHz), five = isL5(s.carrierHz);
    if (!one && !five) continue;
    auto& sat = sats[{s.system, s.satellite}];
    if (one) keep(sat.l1, s, kL1);
    else keep(sat.l5, s, kL5);
    if (five) two_ = true;
    sat.used |= s.used;
    sat.flagged |= s.multipath == 1;
    sat.told |= s.multipath != 0;
    sat.best = std::max(sat.best, s.cn0DbHz);
    anyUsed |= s.used;
  }
  if (sats.size() >= 4 && epochs_ < 1000) ++epochs_;

  int judged = 0, told = 0, flagged = 0, paired = 0, split = 0, agree = 0;
  std::vector<double> strength;
  for (const auto& [id, sat] : sats) {
    // The two bands' difference is followed for all of them, so that it is known by the time a satellite is used.
    double apartM = std::numeric_limits<double>::quiet_NaN();
    if (timed(sat.l1) && timed(sat.l5)) {
      const double f1 = std::isnan(sat.l1->carrierHz) ? kL1 : sat.l1->carrierHz, f5 = sat.l5->carrierHz;
      const double d = (sat.l1->sentNs - sat.l5->sentNs) * kMetresPerNs;
      // More than a kilometre is a muddled clock, not a wall.
      if (std::fabs(d) < 1000.0) {
        auto& p = pairs_[id];
        if (p.n == 0 || t - p.t > kForgetS || std::fabs(p.f1 - f1) > 1e6 || std::fabs(p.f5 - f5) > 1e6) p = {f1, f5, d, t, 0};
        const double off = d - p.usualM;
        if (p.n >= kSettled) apartM = std::fabs(off);
        // Quick to begin with, then slow; and one wild second hardly moves it.
        p.usualM += std::clamp(off, -kSplitM, kSplitM) / std::min(p.n + 2, 60);
        p.t = t;
        ++p.n;
      }
    }
    if (anyUsed && !sat.used) continue;  // not in the fix: its troubles are not the fix's
    ++judged;
    strength.push_back(sat.best);
    if (sat.told) ++told;
    if (sat.flagged) ++flagged;
    if (!std::isnan(apartM)) {
      ++paired;
      if (apartM > kSplitM) ++split;
      if (apartM < kAgreeM) ++agree;
    }
  }
  std::erase_if(pairs_, [&](const auto& e) { return t - e.second.t > kForgetS; });
  if (two_ && (told > 0 || paired > 0)) told_ = true;
  // One band, or nothing to judge by: as if there were no raw signals.
  if (!two_ || judged < 4) {
    scale_ = 1.0;
    clearInRow_ = 0;
    return;
  }

  // One bad satellite among many the receiver can leave out by itself: it takes two.
  const double byChip = flagged >= 2 && told >= 4 ? static_cast<double>(flagged) / told : 0.0;
  const double byBands = split >= 2 && paired >= 3 ? static_cast<double>(split) / paired : 0.0;
  const double trouble = std::max(byChip, byBands);
  std::nth_element(strength.begin(), strength.begin() + static_cast<long>(strength.size() / 2), strength.end());
  const double middling = strength[strength.size() / 2];

  double want = 1.0;
  if (trouble >= 0.2) {
    want = 1.0 + trouble + (middling < 28.0 ? 0.25 : 0.0);  // weak as well: they came through or round something
    clearInRow_ = 0;
  } else if (flagged == 0 && split == 0 && agree >= 5 && agree >= 0.8 * paired && middling >= 35.0) {
    if (++clearInRow_ >= 10) want = kTrustMost;
  } else {
    clearInRow_ = 0;
  }
  // Doubt comes quickly and goes slowly.
  scale_ += (want - scale_) * (want > scale_ ? 0.5 : 0.15);
  scale_ = std::clamp(scale_, kTrustMost, kTrustLeast);
  if (scale_ >= kTroubled) troubledT_ = t;
}

double GnssQuality::scale(double t) const { return std::fabs(t - t_) <= kStaleS ? scale_ : 1.0; }

GnssTracking GnssQuality::tracking(double t, const GnssPower& p) {
  // Off below 20%, and on again only from 25%, so that it does not go to and fro.
  low_ = !p.charging && p.batteryPct >= 0 && p.batteryPct < (low_ ? 25 : 20);
  // It may have been the place (a car park), not the phone: ask again after ten minutes.
  if (!useless()) uselessT_ = -1.0;
  else if (uselessT_ < 0.0) uselessT_ = t;
  else if (t - uselessT_ > 600.0) uselessT_ = -1.0, epochs_ = 0;
  if (!p.driving || p.heat >= 2 || p.saving || low_ || useless()) return GnssTracking::Off;
  // Without rests the chip follows each signal unbroken, at a price: only for a while after signs of reflections.
  const bool plenty = p.charging || p.batteryPct >= 50;
  return p.heat == 0 && plenty && t - troubledT_ < 60.0 ? GnssTracking::Full : GnssTracking::Normal;
}

}  // namespace dm
