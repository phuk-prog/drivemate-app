// Which painted lanes lead the route's way, and how to say it.
#include <algorithm>
#include <cctype>
#include <cmath>

#include "dm/guidance.hpp"

namespace dm {
namespace {

std::vector<std::string> split(const std::string& v, char by) {
  std::vector<std::string> out;
  for (size_t at = 0;;) {
    const size_t end = v.find(by, at);
    out.push_back(v.substr(at, end == std::string::npos ? std::string::npos : end - at));
    if (end == std::string::npos) return out;
    at = end + 1;
  }
}

// The way a painted arrow points, degrees from straight on; NaN when it is no way through a junction.
double pointsTo(const std::string& a) {
  if (a.empty() || a == "none" || a == "through") return 0.0;  // a lane with no arrow goes ahead
  if (a == "sharp_left") return -135.0;
  if (a == "left") return -90.0;
  if (a == "slight_left") return -35.0;
  if (a == "slight_right") return 35.0;
  if (a == "right") return 90.0;
  if (a == "sharp_right") return 135.0;
  if (a == "reverse") return 178.0;  // the UK turns round to the right
  return std::nan("");               // merge_to_...: the lane ends
}

// No arrow and an arrow ahead lead the same way.
std::string plain(const std::string& a) { return a.empty() || a == "none" ? "through" : a; }

std::string count(int n) {
  static const char* words[] = {"", "", "two ", "three ", "four ", "five ", "six "};
  return n < 7 ? words[n] : std::to_string(n) + " ";
}

}  // namespace

LaneHint lanesTo(const std::string& v, double ours, std::vector<double> others) {
  LaneHint h;
  if (v.find('|') == std::string::npos) return h;  // one lane is no choice
  h.arrows = split(v, '|');
  bool painted = false;
  size_t cars = 0;
  std::vector<std::string> kinds;  // each arrow there is, left to right
  for (std::string& lane : h.arrows) {
    if (lane.empty()) lane = "none";
    if (lane == "bus") continue;  // not for a car, whatever is painted in it
    ++cars;
    painted |= lane != "none";
    for (const std::string& a : split(lane, ';'))
      if (!std::isnan(pointsTo(a)) && std::find(kinds.begin(), kinds.end(), plain(a)) == kinds.end()) kinds.push_back(plain(a));
  }
  if (!painted || kinds.empty()) return LaneHint{};
  std::stable_sort(kinds.begin(), kinds.end(), [](const auto& a, const auto& b) { return pointsTo(a) < pointsTo(b); });

  // Each arrow leads to one way out, in order from the left, as near to where it points as can be. So "slight right"
  // beside "right" is the nearer of two roads to the right, and at a fork of two slight arrows the straighter arm
  // still gets its own.
  others.push_back(ours);
  std::sort(others.begin(), others.end());
  const size_t n = others.size(), m = kinds.size();
  const size_t me = static_cast<size_t>(std::find(others.begin(), others.end(), ours) - others.begin());
  constexpr double kFar = 1e9;
  const auto unserved = [&](size_t e) { return e == me ? 50.0 : 25.0; };
  // best[k][e]: arrows 0..k placed, the last one on way e.
  std::vector<std::vector<double>> best(m, std::vector<double>(n, kFar));
  std::vector<std::vector<size_t>> from(m, std::vector<size_t>(n, 0));
  for (size_t k = 0; k < m; ++k)
    for (size_t e = 0; e < n; ++e) {
      const double miss = std::fabs(pointsTo(kinds[k]) - others[e]);
      if (k == 0) {
        double skipped = 0.0;
        for (size_t x = 0; x < e; ++x) skipped += unserved(x);
        best[k][e] = miss + skipped;
        continue;
      }
      double skipped = 0.0;
      for (size_t p = e + 1; p-- > 0;) {
        if (p + 1 < e) skipped += unserved(p + 1);
        const double cost = best[k - 1][p] + skipped + miss;
        if (cost < best[k][e]) best[k][e] = cost, from[k][e] = p;
      }
    }
  size_t end = 0;
  double least = kFar;
  for (size_t e = 0; e < n; ++e) {
    double after = 0.0;
    for (size_t x = e + 1; x < n; ++x) after += unserved(x);
    if (best[m - 1][e] + after < least) least = best[m - 1][e] + after, end = e;
  }
  std::vector<std::string> mine, far;
  for (size_t k = m, e = end; k-- > 0; e = from[k][e]) {
    if (e != me) continue;
    const double miss = std::fabs(pointsTo(kinds[k]) - ours);
    if (miss <= 65.0) mine.push_back(kinds[k]);
    else if (miss <= 100.0) far.push_back(kinds[k]);
  }
  // A full "right" painted for an exit that peels off gently: by its place in the row it can only be that.
  if (mine.empty() && far.size() == 1 && m > 1) mine = far;
  if (mine.empty()) {
    // Two roads to the same side share an arrow.
    const auto near = std::min_element(kinds.begin(), kinds.end(), [&](const auto& a, const auto& b) {
      return std::fabs(pointsTo(a) - ours) < std::fabs(pointsTo(b) - ours);
    });
    if (std::fabs(pointsTo(*near) - ours) > 50.0) return LaneHint{};
    mine.push_back(*near);
  }
  size_t used = 0;
  for (const std::string& lane : h.arrows) {
    std::string way;
    for (const std::string& a : split(lane, ';'))
      if (std::find(mine.begin(), mine.end(), plain(a)) != mine.end()) way = a;
    h.follow.push_back(way);
    h.use.push_back(!way.empty());
    used += !way.empty();
  }
  // Nothing to choose, or nothing known.
  if (used == 0 || used == cars) return LaneHint{};
  return h;
}

LaneHint lanesFor(const std::string& v, int dir) {
  // The arrows for a side, whatever roads there are.
  const std::vector<std::string> lanes = v.empty() ? std::vector<std::string>{} : split(v, '|');
  LaneHint h;
  size_t used = 0, cars = 0;
  bool painted = false;
  for (const std::string& lane : lanes) {
    cars += lane != "bus";
    std::string way;
    for (const std::string& a : split(lane, ';')) {
      const double p = pointsTo(a);
      if (std::isnan(p)) continue;
      if (dir < 0 ? p < 0.0 : dir > 0 ? p > 0.0 && a != "reverse" : p == 0.0) way = a.empty() ? "none" : a;
    }
    painted |= !lane.empty() && lane != "none" && lane != "bus";
    h.arrows.push_back(lane.empty() ? "none" : lane);
    h.follow.push_back(way);
    h.use.push_back(!way.empty());
    used += !way.empty();
  }
  if (!painted || used == 0 || used == cars) return LaneHint{};
  return h;
}

void followArrows(LaneHint& h, double turn) {
  h.follow.assign(h.arrows.size(), "");
  for (size_t i = 0; i < h.arrows.size(); ++i) {
    if (!h.use[i]) continue;
    double least = 1e9;
    for (const std::string& a : split(h.arrows[i], ';'))
      if (const double p = pointsTo(a); !std::isnan(p) && std::fabs(p - turn) < least) least = std::fabs(p - turn), h.follow[i] = a.empty() ? "none" : a;
  }
}

std::string withLanes(const std::string& text, const std::string& advice) {
  if (advice.empty() || text.empty()) return text;
  // At a roundabout the lane is a thing of its own: the exit comes after.
  if (text.rfind("At the roundabout", 0) == 0 || text.rfind("At the mini", 0) == 0) return text + ". " + advice;
  std::string place, action = text;  // "At the lights, " or "At junction 9, " stays in front
  if (text.rfind("At ", 0) == 0)
    if (const size_t comma = text.find(", "); comma != std::string::npos) place = text.substr(0, comma + 2), action = text.substr(comma + 2);
  const auto lower = [](std::string s) {
    s[0] = static_cast<char>(std::tolower(static_cast<unsigned char>(s[0])));
    return s;
  };
  action = lower(action);
  std::string joined = advice + " to " + action;
  const size_t stay = action.find(" to stay on ");
  const bool keep = action.rfind("keep ", 0) == 0;
  if (stay != std::string::npos) joined = keep ? advice + action.substr(stay) : advice + " and " + action;
  // "Use the left lane to keep left towards the M876" says left twice.
  if (const size_t to = action.find(" towards "); keep && to != std::string::npos) joined = advice + action.substr(to);
  if (const size_t onto = action.find(" onto "); keep && onto != std::string::npos) joined = advice + " for " + action.substr(onto + 6);
  return place.empty() ? joined : place + lower(joined);
}

double laneRangeM(const RoadPiece& road, int mph) {
  // As Waze does: 1 km on motorways and fast roads, 500 m elsewhere.
  return road.refStyle == RefStyle::Motorway || mph >= 50 ? 1000.0 : 500.0;
}

void preferLane(LaneHint& h, int side, int lanes) {
  h.best.clear();
  const int usable = static_cast<int>(std::count(h.use.begin(), h.use.end(), true));
  if (side == 0 || usable <= lanes) return;
  h.best.assign(h.use.size(), false);
  int left = lanes;
  for (size_t k = 0; k < h.use.size() && left > 0; ++k) {
    const size_t i = side < 0 ? k : h.use.size() - 1 - k;
    if (h.use[i]) h.best[i] = true, --left;
  }
}

std::string laneAdvice(const LaneHint& h) {
  if (h.usual) return "";
  const std::vector<bool>& use = h.best.empty() ? h.use : h.best;
  const int n = static_cast<int>(use.size());
  if (n < 2 || h.arrows.size() != use.size()) return "";
  int first = -1, last = -1, k = 0;
  for (int i = 0; i < n; ++i)
    if (use[static_cast<size_t>(i)]) {
      if (first < 0) first = i;
      last = i;
      ++k;
    }
  if (k == 0 || k == n || last - first + 1 != k) return "";
  const std::string lanes = k == 1 ? "lane" : "lanes";
  if (first == 0) return "Use the left " + count(k) + lanes;
  if (last == n - 1) return "Use the right " + count(k) + lanes;
  if (first == n - 1 - last) return "Use the middle " + count(k) + lanes;
  if (k == 1) return "Use the " + ordinal(first + 1) + " lane from the left";
  return "Use lanes " + std::to_string(first + 1) + (k == 2 ? " and " : " to ") + std::to_string(last + 1) + " from the left";
}

}  // namespace dm
