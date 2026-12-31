#include "dm/call_timing.hpp"

#include <algorithm>
#include <cmath>

namespace dm {
namespace {
constexpr double kGentle = 2.0;   // braking that nobody in the car notices much, metres a second squared
constexpr double kReactS = 1.5;   // from the last word to the foot on the brake
constexpr double kFixS = 0.5;     // places come once a second: on average half of one goes by before the call is made
constexpr double kMouthM = 5.0;   // half the width of a side road: past its middle by this much, it is behind the car
}  // namespace

double sayingS(const std::string& words, double rate) { return 0.3 + static_cast<double>(words.size()) / rate; }

double turnMps(const Step& s) {
  switch (s.type) {
    case Maneuver::Left: case Maneuver::Right: return 5.5;             // 12 mph
    case Maneuver::SharpLeft: case Maneuver::SharpRight: return 4.0;
    case Maneuver::UTurn: return 3.0;
    case Maneuver::SlightLeft: case Maneuver::SlightRight: return 10.0;
    case Maneuver::Roundabout: case Maneuver::MiniRoundabout: return 6.0;
    default: return -1.0;
  }
}

double lastWordM(const Step& s, double v, bool fast) {
  const double to = turnMps(s);
  if (to < 0.0) return v * (fast ? 7.0 : 4.5);  // a lane to be in: time to look, signal and move over
  const double slowing = v > to ? (v * v - to * to) / (2.0 * kGentle) : 0.0;
  return std::max(v * 4.0, v * kReactS + slowing);
}

double finalCallM(const Step& s, const std::string& words, double v, bool fast, double lateS, double more, double rate) {
  // Less time: only what is over and above gentle braking goes, and a little of that braking. More time: all of it is longer.
  const double last = lastWordM(s, v, fast) * (more >= 1.0 ? more : 0.5 + 0.5 * more);
  return std::clamp(std::max(v * 7.0 * more, last + v * sayingS(words, rate)), 40.0, 480.0 * std::max(1.0, more)) + v * (lateS + kFixS);
}

double leadM(const Step& s, double v) {
  if (s.laneAtM < 0.0) return 0.0;
  return s.laneAtM < s.atM ? s.atM - s.laneAtM : std::min(v * 5.0, 150.0);
}

double paceMps(const RoadPiece& road, int mph, double v) {
  const bool lane = mph >= 60 && road.kind == RoadKind::Minor && !road.dual && !road.motorway;
  return std::max(v, (lane ? 0.5 : 0.7) * mph * kMpsPerMph);
}

bool signedAhead(const RoadPiece& road) { return road.motorway || road.dual; }

double earlyCallM(double pace, bool fast, double more) { return std::clamp(pace * (fast ? 28.0 : 25.0) * more, 150.0, 800.0 * std::max(1.0, more)); }

double laneRangeM(const RoadPiece& road, int mph, double v, double more) {
  const double far = paceMps(road, mph, v) * 35.0;
  return more * (road.refStyle == RefStyle::Motorway || mph >= 50 ? std::clamp(far, 900.0, 1100.0) : std::clamp(far, 250.0, 700.0));
}

double lowerLimitReachM(double v, double lateS, double more) {
  const double down = std::max(0.0, v - 9.0);
  return std::clamp((v * (lateS + 4.5) + (v * v - down * down) / 2.4) * more, 150.0, 400.0 * std::max(1.0, more));
}

Before roadsBefore(const Step& s, double alongM) {
  Before b;
  double last = -1e9;
  for (const Opening& o : s.openings) {
    if (o.atM < alongM - kMouthM) continue;
    if (b.count++ == 0) b.firstM = o.atM - alongM;
    b.sure = b.sure && o.sure;
    b.lastM = o.atM - alongM;
    b.lastGapM = o.atM - last;
    last = o.atM;
  }
  return b;
}

PastCall pastCall(const Before& b, double toTurnM, double callM, double v, double lateS, bool told) {
  if (b.count == 0) return PastCall::Plain;
  // Past it, "Take the next left" takes 1.6 seconds; then time to brake. Told of the turn before, less will do.
  const double room = toTurnM - b.lastM - kMouthM;
  if (room >= v * (lateS + 1.6 + (told ? 2.5 : 4.0))) return PastCall::Wait;
  // "Go past the next left" has to be out, and understood, before the car is there.
  const double hear = v * (lateS + 1.9 + 1.0);
  if (!b.sure) return toTurnM <= callM ? PastCall::Distance : PastCall::Wait;
  // Several: when the last can be told by itself in time, only that one is spoken of.
  if (b.count > 1 && (b.count > 2 || b.lastGapM >= hear + kMouthM + v)) return PastCall::Wait;
  if (b.firstM >= hear) return b.firstM <= hear + v * 1.5 || toTurnM <= callM ? PastCall::GoPast : PastCall::Wait;
  if (b.count == 1 && b.firstM >= v * (lateS + 1.2)) return PastCall::NotThis;
  return PastCall::Wait;
}

}  // namespace dm
