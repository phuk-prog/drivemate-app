#include "dm/road_tracker.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <unordered_map>

namespace dm {

namespace {
constexpr double kRad = 3.14159265358979 / 180.0;
constexpr double kPerDeg = 111'195.0;
constexpr size_t kMost = 12;
constexpr double kDrop = 18.0;        // so much worse than the best: forgotten
constexpr double kLeaves = 3.0;       // drivers mostly do as the route says
constexpr double kSure = 6.0;         // 400 to 1
constexpr double kApartM = 5.0;       // roads nearer to each other than this are not told apart yet
constexpr double kMemoryS = 120.0;     // how slowly the GPS wanders

constexpr double kJump = 6.0;         // two and a half times what is usual: that is a jump
constexpr double kWander = 0.03;      // and how far it can go in a second: for a receiver that says 6 m, about 1 m

double sideM(double accuracyM) { return std::clamp(1.2 * accuracyM, 2.5, 15.0); }
}  // namespace

void RoadTracker::begin(const GpsEstimate& raw) {
  guesses_.clear();
  const double side = sideM(raw.accuracyM);
  for (const auto& r : core_.roadsAt(raw.pos, 30.0 + raw.accuracyM)) {
    const double turn = bearingDiffDeg(r.bearingDeg, raw.headingDeg);
    if (turn > 50.0) continue;
    Guess g;
    g.state = r.state;
    g.at = r;
    g.ee = g.nn = side * side;
    g.score = -0.5 * (r.distanceM * r.distanceM / (side * side + 9.0) + turn * turn / 200.0);
    guesses_.push_back(g);
  }
}

// Whether the guess is on the route: its place lies on the route's own line, near where the car is.
void RoadTracker::place(Guess& g, double alongM) const {
  double best = 1e9;
  const size_t end = line_->segmentAt(std::min(line_->lengthM(), alongM + 150.0));
  for (size_t i = line_->segmentAt(std::max(0.0, alongM - 150.0)); i <= end && i < line_->segmentCount(); ++i) {
    if (bearingDiffDeg(line_->segmentBearing(i), g.at.bearingDeg) > 80.0) continue;
    best = std::min(best, projectOntoSegment(g.at.foot, line_->points()[i], line_->points()[i + 1]).distanceM);
  }
  g.apartM = best;
  g.off = best > 1.5;
}

RoadTracker::Verdict RoadTracker::update(const GpsEstimate& raw, double alongM) {
  Verdict v;
  if (!line_ || !raw.valid || line_->segmentCount() == 0) return v;
  if (raw.coasting) return reset(), v;
  if (raw.speedMps < 2.5 || std::isnan(raw.headingDeg)) return v;  // a crawl shows nothing; the time is made up with the next one
  // Between fixes the filter carries the car straight on: no news, and not to be counted as any.
  if (raw.speedMps == speed_ && raw.headingDeg == heading_) return v;
  speed_ = raw.speedMps, heading_ = raw.headingDeg;
  const double dt = last_ < 0.0 ? 0.0 : raw.t - last_;
  if (guesses_.empty() || dt < 0.0 || dt > 15.0) {
    begin(raw);
    last_ = raw.t;
    for (Guess& g : guesses_) {
      place(g, alongM);
      if (g.off) g.score -= kLeaves;  // as for a car that leaves it later
    }
    return v;
  }
  if (dt < 0.5) return v;
  last_ = raw.t;

  // On along the roads, by legal moves, no further than the car can have come.
  const double reach = raw.speedMps * dt * 1.4 + 25.0;
  std::unordered_map<int32_t, Guess> next;
  struct Step { int32_t state; double gone; };
  std::vector<Step> todo;
  std::vector<int32_t> on;
  for (const Guess& g : guesses_) {
    todo.assign(1, {g.state, -g.at.fromStartM});
    for (size_t k = 0; k < todo.size() && k < 40; ++k) {
      const Step s = todo[k];
      const auto at = core_.onPiece(s.state, raw.pos);
      if (at.distanceM < 45.0 + 2.0 * raw.accuracyM && bearingDiffDeg(at.bearingDeg, raw.headingDeg) < 70.0) {
        Guess n = g;
        n.state = s.state;
        n.at = at;
        const auto it = next.find(s.state);
        if (it == next.end() || it->second.score < n.score) next[s.state] = n;
      }
      const double end = s.gone + at.lengthM;
      if (end > reach) continue;
      core_.leadsTo(s.state, on);
      for (int32_t o : on)
        if (std::none_of(todo.begin(), todo.end(), [&](const Step& x) { return x.state == o; })) todo.push_back({o, end});
    }
  }

  const double side = sideM(raw.accuracyM), keep = std::exp(-dt / kMemoryS), noise = 4.0;
  const double turnMiss = raw.speedMps > 8.0 ? 8.0 : 14.0;
  guesses_.clear();
  double top = -1e300;
  for (auto& [state, g] : next) {
    const bool was = g.off;
    place(g, alongM);
    if (g.off && !was) g.score -= kLeaves;
    // The error wanders on; then what this fix says of it, square to the road (along it a fix says nothing).
    g.e *= keep, g.n *= keep;
    const double more = (1.0 - keep * keep) * side * side + kWander * raw.accuracyM * raw.accuracyM * dt;
    g.ee = g.ee * keep * keep + more, g.nn = g.nn * keep * keep + more, g.en *= keep * keep;
    const double ue = std::cos(g.at.bearingDeg * kRad), un = -std::sin(g.at.bearingDeg * kRad);  // to the right of the road
    const double de = (raw.pos.lon - g.at.foot.lon) * kPerDeg * std::cos(raw.pos.lat * kRad), dn = (raw.pos.lat - g.at.foot.lat) * kPerDeg;
    const double pe = g.ee * ue + g.en * un, pn = g.en * ue + g.nn * un, var = ue * pe + un * pn + noise;
    // Off its end, all of the distance counts: the road does not go on there.
    const double miss = ue * de + un * dn - (ue * g.e + un * g.n), past = std::max(0.0, std::fabs(-un * de + ue * dn) - 8.0);
    const double turn = bearingDiffDeg(g.at.bearingDeg, raw.headingDeg);
    const double strange = miss * miss / var;
    g.score -= 0.5 * (std::min(strange, kJump) + std::log(var) + past * past / 100.0 + std::min(turn * turn / (turnMiss * turnMiss), 9.0));
    g.fit = 0.7 * g.fit + 0.3 * miss * miss / var;
    if (strange > kJump) {
      // Too far in one go for a wandering error: the GPS has jumped (off a building). It says no more than that, by any guess, and
      // from here on the error is what it is now.
      g.e += ue * miss, g.n += un * miss;
      g.ee = g.nn = side * side, g.en = 0.0;
    } else {
      g.e += pe / var * miss, g.n += pn / var * miss;
      g.ee -= pe * pe / var, g.en -= pe * pn / var, g.nn -= pn * pn / var;
    }
    top = std::max(top, g.score);
    guesses_.push_back(g);
  }
  std::sort(guesses_.begin(), guesses_.end(), [](const Guess& a, const Guess& b) { return a.score > b.score; });
  while (guesses_.size() > kMost || (!guesses_.empty() && guesses_.back().score < top - kDrop)) guesses_.pop_back();
  for (Guess& g : guesses_) g.score -= top;

  const Guess *off = nullptr, *on1 = nullptr;
  for (const Guess& g : guesses_) {
    if (g.off && !off) off = &g;
    if (!g.off && !on1) on1 = &g;
  }
  if (!off) return sure_ = 0, v;
  v.odds = off->score - (on1 ? on1->score : -kDrop);
  v.apartM = off->apartM;
  v.place = off->at.foot;
  v.bearingDeg = off->at.bearingDeg;
  if (std::getenv("DM_DBG") && v.odds > 3) { std::printf("t %.0f odds %.1f off %.1f fit %.1f |", raw.t, v.odds, off->apartM, off->fit); for (auto& g : guesses_) std::printf(" %d%s d%.0f s%.1f b%.0f,%.0f h%.0f;", g.state, g.off?"*":"", g.at.distanceM, g.score, g.e, g.n, g.at.bearingDeg); std::printf(" hdg %.0f\n", raw.headingDeg); }
  // A road that closes in on the route is on its way to join it: a slip road up from the services.
  const bool joining = off->state == offState_ && off->apartM < 25.0 && off->apartM < apartWas_ - 0.3;
  offState_ = off->state, apartWas_ = off->apartM;
  sure_ = joining ? 0 : v.odds > kSure && off->apartM > kApartM && off->fit < 4.0 ? sure_ + 1 : 0;
  v.left = sure_ >= (raw.accuracyM > 10.0 ? 5 : 2) && dt <= 3.0;  // fixes far apart miss the bends between them: then the matcher's own rules decide
  return v;
}

}  // namespace dm
