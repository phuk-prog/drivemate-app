#include "dm/blind_tracker.hpp"

#include <algorithm>
#include <cmath>

namespace dm {
namespace {

constexpr double kCalm = 0.8, kCalmMps = 0.4, kWakeS = 120.0;  // most cars keep their speed: this many, by so much, and for about so long
constexpr size_t kCars = 600;
constexpr double kUsualMps = 4.0, kUsualS = 30.0;  // how far, and for how long, a car's speed leaves what is usual there
constexpr double kRoadDeg = 4.0;    // how well the map knows the direction of a road under the ground
constexpr double kSameM = 40.0;      // that error is the same one for this far
constexpr double kFeltS = 4.0;       // and that of the speed felt for so long

}  // namespace

double BlindTracker::chance() {
  double sum = -6.0;
  for (int i = 0; i < 12; ++i) {
    seed_ = seed_ * 1664525u + 1013904223u;
    sum += static_cast<double>(seed_ >> 8) / 16777216.0;
  }
  return sum;
}

void BlindTracker::start(double alongM, double sigmaM, const At& bearing) {
  seed_ = 1, lost_ = 0.0, from_ = alongM, for_ = 0.0;
  cars_.resize(kCars);
  for (Car& c : cars_) {
    c = {alongM + sigmaM * chance(), 1.0 * chance(), 0.0, chance(), 1.0 / kCars, false};
    c.calm = static_cast<double>(&c - cars_.data()) < kCalm * kCars;
    if (c.calm) c.extra *= 0.5;
    c.off = bearing(c.s) + 2.0 * chance();
  }
  along_ = alongM, spread_ = sigmaM;
}

// Nowhere near fits: half of the guesses go anywhere it could have got to since.
void BlindTracker::lookAgain(const Felt& felt, const At& usualMps, const At& bearing) {
  lost_ = 0.0;
  const double reach = 1.5 * std::max(along_ - from_, usualMps(from_) * for_), n = static_cast<double>(cars_.size());
  for (size_t i = 0; i < cars_.size(); ++i) {
    Car& c = cars_[i];
    c.w = 1.0;
    if (i % 2) continue;
    c.calm = false;
    c.s = from_ + reach * static_cast<double>(i) / n;
    c.extra = usualMps(c.s) * std::clamp(-0.4 + 0.4 * chance(), -1.0, 0.2);
    c.drift = chance();
    c.off = bearing(from_) + 2.0 * chance() + c.drift * std::hypot(felt.doubtDegPerS, 0.03) * for_;
    c.w = std::exp(-0.5 * std::pow((c.s - along_) / (0.4 * reach + 50.0), 2));
  }
}

void BlindTracker::step(double dt, const Felt& felt, const At& usualMps, const At& bearing) {
  if (cars_.empty() || !(dt > 0.0)) return;
  for_ += dt;
  if (lost()) lookAgain(felt, usualMps, bearing);
  const double keep = std::exp(-dt / kUsualS), stir = kUsualMps * std::sqrt(1.0 - keep * keep);
  double all = 0.0, off = 0.0;
  for (Car& c : cars_) {
    const double usual = usualMps(c.s);
    if (c.calm) {
      seed_ = seed_ * 1664525u + 1013904223u;
      c.calm = static_cast<double>(seed_ >> 8) / 16777216.0 > dt / kWakeS;
    }
    c.extra = std::clamp(keep * c.extra + (c.calm ? kCalmMps / kUsualMps : 1.0) * stir * chance(), -usual, 0.5 * usual);
    const double v = usual + c.extra, went = v * dt;
    c.s += went;
    c.off += c.drift * std::hypot(felt.doubtDegPerS, 0.03) * dt;
    const double miss = std::isnan(felt.turnedDeg) ? 0.0 : std::remainder(felt.turnedDeg + c.off - bearing(c.s), 360.0) / kRoadDeg;
    double cost = 0.5 * std::min(miss * miss, 25.0) * std::clamp(went / kSameM, 0.05, 1.0);
    if (std::isfinite(felt.mps)) {
      const double slow = (felt.mps - v) / std::max(0.3, felt.sigma);
      cost += 0.5 * std::min(slow * slow, 25.0) * (felt.sigma < 0.2 ? 1.0 : std::min(1.0, dt / kFeltS));
    }
    c.w *= std::exp(-cost);
    all += c.w, off += c.w * std::fabs(miss);
  }
  if (!(all > 1e-250)) {
    for (Car& c : cars_) c.w = 1.0;
    all = static_cast<double>(cars_.size());
  }
  lost_ = off > 2.0 * all ? lost_ + dt : std::max(0.0, lost_ - dt);
  double few = 0.0;
  for (Car& c : cars_) c.w /= all, few += c.w * c.w;
  // The middle one: a few that are far off do not count.
  next_ = cars_;
  std::sort(next_.begin(), next_.end(), [](const Car& a, const Car& b) { return a.s < b.s; });
  double sum = 0.0, low = next_.front().s, high = next_.back().s;
  bool below = false, half = false;
  for (const Car& c : next_) {
    sum += c.w;
    if (!below && sum >= 0.16) low = c.s, below = true;
    if (!half && sum >= 0.5) along_ = c.s, half = true;
    if (sum >= 0.84) { high = c.s; break; }
  }
  spread_ = 0.5 * (high - low);
  if (few * static_cast<double>(cars_.size()) < 2.0) return;
  // The unlikely ones make room for more of the likely.
  next_.clear();
  const double n = static_cast<double>(cars_.size());
  sum = cars_[0].w;
  size_t i = 0;
  for (size_t k = 0; k < cars_.size(); ++k) {
    const double want = (static_cast<double>(k) + 0.5) / n;
    while (sum < want && i + 1 < cars_.size()) sum += cars_[++i].w;
    Car c = cars_[i];
    c.s += 1.0 * chance(), c.off += 0.3 * chance(), c.w = 1.0 / n;
    next_.push_back(c);
  }
  cars_.swap(next_);
}

}  // namespace dm
