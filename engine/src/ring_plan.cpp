// One plan for the lanes of a roundabout: the way in, every way out that is passed, and the way out.
//
// What is known for sure is the paint at each place (LanePass::ring). Between two places it follows from how the UK paints them (Traffic
// Signs Manual, chapter 5, 6.6; Design Manual for Roads and Bridges, CD 116): the outer lanes leave at a way out, and a new lane opens by the
// central island. So a lane that stays is counted from the left as before, less those that left. Where that does not add up there is no plan.
#include <algorithm>
#include <cmath>

#include "dm/guidance.hpp"

namespace dm {
namespace {

struct Place {
  double atM = 0.0;
  const LaneHint* lanes = nullptr;
  bool leave = false;
};

// Each lane the car can be in now, with the lane it came in by; both from the left, from 0.
struct Track {
  int in = 0, now = 0;
};

size_t outerLeaving(const LaneHint& l) { return static_cast<size_t>(std::find(l.use.begin(), l.use.end(), true) - l.use.begin()); }

}  // namespace

void planRings(Guidance& g) {
  for (Step& s : g.steps) {
    s.ring = {};
    if (s.type != Maneuver::Roundabout || s.roundaboutExit < 1 || s.leaveAtM <= s.atM) continue;
    std::vector<Place> places;
    for (const LanePass& p : g.passes)
      if (p.ring > 0 && p.atM > s.atM && p.atM <= s.leaveAtM + 5.0) places.push_back({p.atM, &p.lanes, p.ring == 2});
    if (places.empty()) continue;
    // Every way out that is passed must have its paint, and so must ours: else nobody knows what happened to the lanes there.
    const auto painted = [&](double at) { return std::any_of(places.begin(), places.end(), [&](const Place& p) { return std::fabs(p.atM - at) < 12.0; }); };
    s.ring.leaveKnown = places.back().leave;
    if (s.ring.leaveKnown) s.ring.leaveLanes = *places.back().lanes;
    bool whole = s.ring.leaveKnown && !s.lanes.usual;
    for (const double at : s.roundaboutExitsAtM)
      if (at < s.leaveAtM - 1.0) whole &= painted(at);
    const size_t n = s.lanes.use.size();
    if (!whole || n < 2 || n != places.front().lanes->use.size() || std::find(s.lanes.arrows.begin(), s.lanes.arrows.end(), "bus") != s.lanes.arrows.end()) continue;

    // The lanes that lead from the way in all the way out, counted through every place.
    const auto follow = [&](std::vector<Track> tracks) {
      for (size_t p = 0; p < places.size(); ++p) {
        const std::vector<bool>& use = places[p].lanes->use;
        std::erase_if(tracks, [&](const Track& t) { return t.now < 0 || t.now >= static_cast<int>(use.size()) || !use[static_cast<size_t>(t.now)]; });
        if (tracks.empty() || places[p].leave) return tracks;
        const size_t gone = outerLeaving(*places[p].lanes);
        // Fewer lanes at the next place than are left: one ended, and which is not known.
        if (p + 1 < places.size() && places[p + 1].lanes->use.size() + gone < use.size()) return std::vector<Track>{};
        for (Track& t : tracks) t.now -= static_cast<int>(gone);
      }
      return std::vector<Track>{};
    };
    std::vector<Track> lit, ahead;
    for (size_t k = 0; k < n; ++k) {
      const Track t{static_cast<int>(k), static_cast<int>(k)};
      if (s.lanes.use[k]) lit.push_back(t);
      else if (s.lanes.arrows[k].find("through") != std::string::npos || s.lanes.arrows[k].find("right") != std::string::npos) ahead.push_back(t);
    }
    std::vector<Track> tracks = follow(lit);
    if (tracks.empty()) {
      // The arrows at the way in are told by the angle of the way out. Another lane that is painted for going on, and that the paint on the
      // roundabout leads all the way out, is the better one.
      tracks = follow(ahead);
      if (tracks.empty()) continue;  // a change is needed, or the map has a slip in it: the lanes at the way out say enough
      for (size_t k = 0; k < n; ++k) {
        s.lanes.use[k] = std::any_of(tracks.begin(), tracks.end(), [&](const Track& t) { return t.in == static_cast<int>(k); });
        s.lanes.follow[k] = !s.lanes.use[k] ? "" : s.lanes.arrows[k].find("through") != std::string::npos ? "through" : "right";
      }
      s.lanes.best.clear();
    }
    s.ring.known = true;
    for (const Place& p : places) s.ring.most = std::max(s.ring.most, static_cast<int>(p.lanes->use.size()));
    s.ring.inLane = tracks.front().in + 1, s.ring.outLane = tracks.front().now + 1;
    // Of the lanes to come in by, only those that lead all the way.
    std::vector<bool> best(n, false);
    for (const Track& t : tracks) best[static_cast<size_t>(t.in)] = true;
    if (std::count(best.begin(), best.end(), true) < std::count(s.lanes.use.begin(), s.lanes.use.end(), true)) s.lanes.best = best;
  }
}

}  // namespace dm
