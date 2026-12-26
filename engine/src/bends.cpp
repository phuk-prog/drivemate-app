#include "dm/bends.hpp"

#include <algorithm>
#include <array>
#include <cmath>

namespace dm {

namespace {
constexpr double kStepM = 12.0;       // the shape is read every 12 m...
constexpr int kArm = 2;               // ...from points two steps each way: closer ones are mostly map drawing
constexpr double kBendM = 250.0, kSharpM = 120.0, kHairpinM = 60.0;
constexpr double kLeastTurnDeg = 25.0;  // a kink where two pieces of map meet turns less
}  // namespace

double Bend::easyMps() const { return std::sqrt(2.5 * radiusM); }

std::vector<Bend> bendsOn(const std::vector<LatLon>& points, const std::vector<double>& pointAtM, const std::vector<Span>& skip) {
  std::vector<Bend> out;
  if (points.size() < 3 || pointAtM.size() != points.size() || pointAtM.back() < kStepM * 6) return out;

  // Evenly spaced points, in metres from the first.
  const double kx = 111320.0 * std::cos(points.front().lat * 0.017453292519943295), ky = 111320.0;
  const size_t n = static_cast<size_t>(pointAtM.back() / kStepM) + 1;
  std::vector<std::array<double, 2>> p(n);
  double scale = kx;
  for (size_t i = 0, k = 0; i < n; ++i) {
    const double at = static_cast<double>(i) * kStepM;
    while (k + 2 < points.size() && pointAtM[k + 1] < at) ++k;
    const double len = pointAtM[k + 1] - pointAtM[k], f = len > 0 ? std::clamp((at - pointAtM[k]) / len, 0.0, 1.0) : 0.0;
    p[i] = {points[k].lon + (points[k + 1].lon - points[k].lon) * f, (points[k].lat + (points[k + 1].lat - points[k].lat) * f) * ky};
  }

  // How much the road turns at each point, in degrees a metre; the middle of five, so that one bad point is not a bend.
  std::vector<double> raw(n, 0.0), turn(n, 0.0);
  for (size_t i = kArm; i + kArm < n; ++i) {
    scale = 111320.0 * std::cos(p[i][1] / ky * 0.017453292519943295);
    const double ax = (p[i][0] - p[i - kArm][0]) * scale, ay = p[i][1] - p[i - kArm][1];
    const double bx = (p[i + kArm][0] - p[i][0]) * scale, by = p[i + kArm][1] - p[i][1];
    if (std::hypot(ax, ay) < 1.0 || std::hypot(bx, by) < 1.0) continue;
    // Clockwise is right.
    raw[i] = -std::atan2(ax * by - ay * bx, ax * bx + ay * by) * 57.29577951308232 / (kArm * kStepM);
  }
  for (size_t i = 2; i + 2 < n; ++i) {
    std::array<double, 5> five{raw[i - 2], raw[i - 1], raw[i], raw[i + 1], raw[i + 2]};
    std::nth_element(five.begin(), five.begin() + 2, five.end());
    turn[i] = five[2];
  }

  const double least = 57.29577951308232 / kBendM;
  for (size_t i = 0; i < n;) {
    if (std::fabs(turn[i]) < least) {
      ++i;
      continue;
    }
    const bool right = turn[i] > 0;
    size_t j = i;
    double sum = 0.0, most = 0.0;
    while (j < n && (turn[j] > 0) == right && std::fabs(turn[j]) >= least) {
      sum += turn[j] * kStepM;
      most = std::max(most, std::fabs(turn[j]));
      ++j;
    }
    Bend b;
    b.atM = static_cast<double>(i) * kStepM;
    b.endM = static_cast<double>(j - 1) * kStepM;
    b.radiusM = 57.29577951308232 / most;
    b.turnDeg = sum;
    b.kind = b.radiusM < kHairpinM && std::fabs(sum) >= 80.0 ? Bend::Hairpin : b.radiusM < kSharpM ? Bend::Sharp : Bend::Moderate;
    const bool atJunction = std::any_of(skip.begin(), skip.end(), [&](const Span& x) { return b.atM < x.toM + 30.0 && b.endM > x.fromM - 30.0; });
    if (std::fabs(sum) >= kLeastTurnDeg && !atJunction) out.push_back(b);
    i = j;
  }
  return out;
}

}  // namespace dm
