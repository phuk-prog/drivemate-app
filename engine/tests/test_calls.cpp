// When things are said and in which words, each against an answer worked out by hand: call_timing, turn_count, and the navigator on a few streets.
#include <cmath>
#include <map>

#include "check.hpp"
#include "dm/call_timing.hpp"
#include "dm/spoken_line.hpp"
#include "dm/navigator.hpp"
#include "dm/turn_count.hpp"
#include "tiny_core.hpp"

using dm::Maneuver;
using dm::PastCall;

namespace {
dm::Step step(Maneuver t, const std::string& text = "Turn left onto Mill Lane") {
  dm::Step s;
  s.type = t, s.text = text, s.atM = 1000;
  return s;
}
dm::Step openings(Maneuver t, std::vector<dm::Opening> o, const std::string& text) {
  dm::Step s = step(t, text);
  s.openings = std::move(o), s.countable = true;
  return s;
}
constexpr double k30 = 13.4, k70 = 31.3;  // miles an hour in metres a second
}  // namespace

TEST(words_take_as_long_as_a_voice_takes) {
  CHECK_NEAR(dm::sayingS(""), 0.3, 1e-9);
  CHECK_NEAR(dm::sayingS("Turn left onto Mill Lane"), 0.3 + 24 / 14.0, 1e-9);
}

TEST(how_slow_each_turn_is) {
  const std::map<Maneuver, double> want = {{Maneuver::Left, 5.5}, {Maneuver::Right, 5.5}, {Maneuver::SharpLeft, 4.0}, {Maneuver::SharpRight, 4.0}, {Maneuver::UTurn, 3.0},
                                           {Maneuver::SlightLeft, 10.0}, {Maneuver::SlightRight, 10.0}, {Maneuver::Roundabout, 6.0}, {Maneuver::MiniRoundabout, 6.0},
                                           {Maneuver::KeepLeft, -1.0}, {Maneuver::ExitLeft, -1.0}, {Maneuver::Join, -1.0}, {Maneuver::Continue, -1.0}};
  for (const auto& [t, v] : want) CHECK_EQ(dm::turnMps(step(t)), v);
}

TEST(the_last_word_leaves_time_to_brake_gently) {
  // 1.5 s to react, then from 30 mph to 12 mph at 2 m/s2: 20.1 + 37.3 m.
  CHECK_NEAR(dm::lastWordM(step(Maneuver::Left), k30, false), k30 * 1.5 + (k30 * k30 - 5.5 * 5.5) / 4.0, 0.01);
  CHECK_NEAR(dm::lastWordM(step(Maneuver::Left), 5.0, false), 20.0, 0.01);  // slow already: four seconds
  CHECK_NEAR(dm::lastWordM(step(Maneuver::KeepLeft), k70, true), 7 * k70, 0.01);  // a lane to be in
  CHECK_NEAR(dm::lastWordM(step(Maneuver::KeepLeft), k30, false), 4.5 * k30, 0.01);
}

TEST(the_final_call) {
  const auto left = step(Maneuver::Left);
  CHECK_NEAR(dm::finalCallM(left, left.text, k30, false, 0.0), 7.5 * k30, 0.01);  // seven seconds, and half of one between two places
  const auto out = step(Maneuver::ExitLeft, "At junction 1, take the exit");
  CHECK_NEAR(dm::finalCallM(out, out.text, k70, true, 0.0), k70 * (7.0 + 0.3 + 28 / 14.0 + 0.5), 0.01);
  // A car that plays it late has it that much sooner. More time to react: more. Less: less, but still with room to brake.
  CHECK_NEAR(dm::finalCallM(left, left.text, k30, false, 1.0) - dm::finalCallM(left, left.text, k30, false, 0.0), k30, 0.01);
  CHECK(dm::finalCallM(left, left.text, k30, false, 0.0, 1.5) > 1.3 * dm::finalCallM(left, left.text, k30, false, 0.0));
  CHECK(dm::finalCallM(left, left.text, k30, false, 0.0, 0.5) > dm::lastWordM(left, k30, false));
  CHECK_NEAR(dm::finalCallM(left, "", 1.0, false, 0.0), 40.5, 0.01);  // never nearer than 40 m
}

TEST(early_calls_and_lanes_by_the_pace_of_the_road) {
  dm::RoadPiece lane, main, motorway;
  main.kind = dm::RoadKind::ARoad;
  motorway.motorway = true, motorway.refStyle = dm::RefStyle::Motorway;
  CHECK_NEAR(dm::paceMps(lane, 60, 5.0), 0.5 * 60 * 0.44704, 0.01);  // a narrow country lane is driven at 30
  CHECK_NEAR(dm::paceMps(main, 60, 5.0), 0.7 * 60 * 0.44704, 0.01);
  CHECK_NEAR(dm::paceMps(main, 30, 20.0), 20.0, 0.01);
  CHECK(dm::signedAhead(motorway) && !dm::signedAhead(main));
  CHECK_NEAR(dm::earlyCallM(k30, false), 25 * k30, 0.01);
  CHECK_NEAR(dm::earlyCallM(20.0, true), 560.0, 0.01);
  CHECK_NEAR(dm::earlyCallM(2.0, false), 150.0, 0.01);
  CHECK_NEAR(dm::earlyCallM(60.0, true), 800.0, 0.01);
  CHECK_NEAR(dm::laneRangeM(motorway, 70, k70), 35 * k70, 0.01);
  CHECK_NEAR(dm::laneRangeM(main, 30, k30), 35 * k30, 0.01);
  CHECK_NEAR(dm::laneRangeM(main, 30, 1.0), 35 * 0.7 * 30 * 0.44704, 0.01);
  CHECK_NEAR(dm::lowerLimitReachM(k30, 0.0), 150.0, 0.01);
  CHECK(dm::lowerLimitReachM(k70, 0.0) > 300 && dm::lowerLimitReachM(k70, 0.0) <= 400);
}

TEST(other_roads_before_the_turn) {
  const auto s = openings(Maneuver::Left, {{700, true}, {800, false}, {900, true}}, "Turn left onto Mill Lane");
  const auto b = dm::roadsBefore(s, 750);
  CHECK_EQ(b.count, 2);
  CHECK(!b.sure);
  CHECK_NEAR(b.firstM, 50.0, 1e-9);
  CHECK_NEAR(b.lastM, 150.0, 1e-9);
  CHECK_NEAR(b.lastGapM, 100.0, 1e-9);
  CHECK_EQ(dm::roadsBefore(s, 703).count, 3);  // its mouth is not behind the car yet
  CHECK_EQ(dm::roadsBefore(s, 706).count, 2);
  CHECK_EQ(dm::roadsBefore(s, 950).count, 0);
}

TEST(what_to_do_about_them) {
  const double v = k30, call = 100;
  const auto of = [&](std::vector<dm::Opening> o, double at, bool told = false) { return dm::pastCall(dm::roadsBefore(openings(Maneuver::Left, std::move(o), ""), at), 1000 - at, call, v, 0.0, told); };
  CHECK(of({}, 900) == PastCall::Plain);
  CHECK(of({{880, true}}, 850) == PastCall::Wait);           // 115 m from it to the turn: time enough once past it
  CHECK(of({{950, true}}, 906) == PastCall::GoPast);         // too near the turn for that, and 44 m to say so
  CHECK(of({{950, true}}, 930) == PastCall::NotThis);        // 20 m before it: only that
  CHECK(of({{950, true}}, 940) == PastCall::Wait);           // beside it: nothing would be understood
  CHECK(of({{950, false}}, 906) == PastCall::Distance);      // nobody can count it: how far
  CHECK(of({{950, false}}, 850) == PastCall::Wait);          // and not before the call is due
  CHECK(of({{860, true}, {950, true}}, 840) == PastCall::Wait);  // far enough apart to tell the last by itself
  CHECK(of({{920, true}, {950, true}}, 880) == PastCall::GoPast);
  CHECK(of({{900, true}, {925, true}, {950, true}}, 860) == PastCall::Wait);
  CHECK(of({{935, true}}, 900, true) == PastCall::Wait && of({{935, true}}, 900, false) != PastCall::Wait);  // told of the turn before, less will do
}

TEST(second_left_only_where_it_is_certain) {
  const std::string w = "Turn left onto Mill Lane";
  const auto one = openings(Maneuver::Left, {{800, true}}, w), two = openings(Maneuver::Left, {{750, true}, {800, true}}, w);
  CHECK_EQ(dm::withCount(one, w, 700, 20), std::string("Take the second left onto Mill Lane"));
  CHECK_EQ(dm::withCount(two, w, 700, 20), std::string("Take the third left onto Mill Lane"));
  CHECK_EQ(dm::withCount(one, w, 850, 20), w);   // passed: it is the first now
  CHECK_EQ(dm::withCount(one, w, 790, 20), w);   // beside the car
  CHECK_EQ(dm::withCount(openings(Maneuver::Left, {{800, false}}, w), w, 700, 20), w);
  CHECK_EQ(dm::withCount(one, w, 500, 20), w);   // too far off to count from
  auto unsure = one;
  unsure.countable = false;
  CHECK_EQ(dm::withCount(unsure, w, 700, 20), w);
  CHECK_EQ(dm::withCount(one, "Turn left again", 700, 20), std::string("Turn left again"));
  CHECK_EQ(dm::withCount(openings(Maneuver::Right, {{800, true}}, w), "Turn right onto High Street", 700, 20), std::string("Take the second right onto High Street"));
  CHECK_EQ(dm::withCount(openings(Maneuver::ExitLeft, {{800, true}}, w), "Take the exit", 700, 20), std::string("Take the exit, not the one before it"));
}

// ---- the navigator, on a few streets

namespace {
struct Streets : dm::TagSource {
  std::map<int64_t, dm::Tags> ways;
  void add(int64_t id, const std::string& kind, const std::string& name, const std::string& mph) {
    ways[id] = dm::Tags(std::vector<std::pair<std::string, std::string>>{{"highway", kind}, {"name", name}, {"maxspeed", mph + " mph"}});
  }
  const dm::Tags* way(int64_t id) const override { const auto i = ways.find(id); return i == ways.end() ? nullptr : &i->second; }
  const dm::Tags* node(int64_t) const override { return nullptr; }
};

// High Street east for a mile and more (50, then 30 from node 7), left up Mill Lane, right along Back Lane to its end. Two dead ends make junctions.
const std::vector<dmtest::TinyNode> kNodes = {{1, 51.500, -1.030}, {7, 51.500, -1.010}, {2, 51.500, -1.000}, {3, 51.506, -1.000}, {4, 51.506, -0.992}, {5, 51.500, -0.990}, {6, 51.512, -1.000}};
std::unique_ptr<dm::RoutingCore> streets() {
  return dm::RoutingCore::open(dmtest::tinyCore("/tmp/dm_test_streets.dmcore", kNodes, {{1, {1, 7}}, {5, {7, 2}}, {2, {2, 3}}, {3, {3, 4}}, {4, {2, 5}}, {6, {3, 6}}}));
}
Streets names() {
  Streets t;
  t.add(1, "primary", "High Street", "50"), t.add(5, "primary", "High Street", "30"), t.add(4, "primary", "High Street", "30");
  t.add(2, "residential", "Mill Lane", "30"), t.add(6, "residential", "Mill Lane", "30"), t.add(3, "residential", "Back Lane", "30");
  return t;
}

struct Said {
  double t, toM, v;
  int step;
  std::string text;
  dm::Navigator::Cue cue;
};
struct Drive {
  std::vector<Said> said;
  dm::NavState last;
  int reroutes = 0;
};
// Along the route at 45 mph, 27 near the turns, a place a second, as the filter gives them.
Drive drive(dm::Navigator& nav, const std::function<bool(double)>& gps = [](double) { return true; }, double stand = 0, double standAtM = -1) {
  Drive d;
  const dm::RouteLine line(nav.route().points);
  double at = 0, t = 100, stood = 0;
  dm::GpsEstimate e;
  for (int i = 0; i < 600 && !d.last.arrived; ++i, t += 1) {
    double near = line.lengthM() - at;
    for (const auto& s : nav.guidance().steps) if (s.atM > at) near = std::min(near, s.atM - at);
    double v = near < 120 ? 12.0 : 20.0;
    if (standAtM >= 0 && at >= standAtM && stood < stand) v = 0, stood += 1;
    e.t = t, e.valid = true, e.accuracyM = 5, e.speedMps = v;
    if (gps(t - 100)) e.pos = line.pointAt(at), e.headingDeg = e.courseDeg = line.bearingAt(at), e.coasting = false, e.track = dm::TrackState::Tracked, e.acceptedAgeS = e.receivedAgeS = 0;
    else e.coasting = true, e.courseDeg = dm::kNoValue, e.accuracyM = 60, e.track = dm::TrackState::Estimated, e.acceptedAgeS += 1, e.receivedAgeS += 1;
    d.last = nav.update(e);
    d.reroutes += d.last.rerouted;
    for (const auto& x : d.last.say) d.said.push_back({t - 100, d.last.toStepM, v, d.last.stepIndex, x, nav.cueOf(x)});
    at = std::min(line.lengthM(), at + v);
  }
  return d;
}
std::vector<std::string> texts(const Drive& d) { std::vector<std::string> o; for (const auto& s : d.said) o.push_back(s.text); return o; }
const Said* find(const Drive& d, const std::string& t) { for (const auto& s : d.said) if (s.text == t) return &s; return nullptr; }
std::string list(const Drive& d) { std::string o; for (const auto& s : d.said) o += s.text + " | "; return o; }
#define SAME(d, ...) do { const std::vector<std::string> want = __VA_ARGS__; if (texts(d) != want) dmtest::fail(__FILE__, __LINE__, list(d)); } while (0)
const dm::LatLon kStart{51.500, -1.028}, kEnd{51.506, -0.9925};
}  // namespace

TEST(a_drive_word_for_word) {
  const auto core = streets();
  const Streets t = names();
  dm::Navigator nav(*core, t);
  std::string err;
  CHECK(nav.start(kStart, kEnd, 90, &err));
  const Drive d = drive(nav);
  SAME(d, {"Head east on High Street", "Speed limit 30 ahead", "In 550 yards, turn left onto Mill Lane", "Turn left onto Mill Lane", "Turn left", "In 550 yards, turn right onto Back Lane", "Turn right onto Back Lane", "Turn right", "In 550 yards, your destination is ahead", "You have arrived"});
  CHECK_EQ(d.reroutes, 0);
  // Each in time, and with what it is about.
  const Said* limit = find(d, "Speed limit 30 ahead");
  if (limit) CHECK(limit->cue.kind == dm::Navigator::Alert::LowerLimit && limit->cue.step == -2);
  const Said* call = find(d, "Turn left onto Mill Lane");
  if (call) CHECK(call->cue.last && call->cue.step == 1 && call->toM > 70 && call->toM < 160 && call->cue.untilM > 0);
  const Said* again = find(d, "Turn left");
  if (again) CHECK(!again->cue.last && again->toM >= 12 && again->toM <= 40);  // the reminder has no sound before it
  for (size_t i = 1; i < d.said.size(); ++i) CHECK(d.said[i].t - d.said[i - 1].t >= 3.0);  // never on top of each other
}

TEST(three_moves_in_a_row_are_one_line) {
  // Left, right and left again within some 30 m each: only the last is told with its road.
  const std::vector<dmtest::TinyNode> n = {{1, 51.500, -1.030}, {2, 51.500, -1.000}, {3, 51.50025, -1.000}, {4, 51.50025, -0.9996}, {5, 51.510, -0.9996}, {6, 51.500, -0.990}, {7, 51.499, -1.000}, {8, 51.50025, -0.990}};
  const auto core = dm::RoutingCore::open(dmtest::tinyCore("/tmp/dm_test_three.dmcore", n, {{1, {1, 2}}, {2, {2, 3}}, {3, {3, 4}}, {4, {4, 5}}, {5, {2, 6}}, {6, {4, 8}}}));
  Streets t;
  t.add(1, "primary", "High Street", "30"), t.add(2, "residential", "Mill Lane", "30"), t.add(3, "residential", "Back Lane", "30"), t.add(4, "residential", "Hill Road", "30"), t.add(5, "primary", "High Street", "30"), t.add(6, "residential", "Back Lane", "30");
  dm::Navigator nav(*core, t);
  std::string err;
  CHECK(nav.start(kStart, {51.508, -0.9996}, 90, &err));
  const Drive d = drive(nav);
  const Said* s = find(d, "Turn left, then turn right, then turn left onto Hill Road");
  if (!s) dmtest::fail(__FILE__, __LINE__, list(d));
}

TEST(brief_says_what_is_needed_and_no_more) {
  const auto core = streets();
  const Streets t = names();
  dm::Navigator nav(*core, t);
  nav.setBrief(true);
  std::string err;
  CHECK(nav.start(kStart, kEnd, 90, &err));
  const Drive d = drive(nav);
  SAME(d, {"Head east on High Street", "In 550 yards, turn left onto Mill Lane", "Turn left onto Mill Lane", "In 550 yards, turn right onto Back Lane", "Turn right onto Back Lane", "In 550 yards, your destination is ahead", "You have arrived"});
}

TEST(a_turn_that_is_known_gets_one_call) {
  const auto core = streets();
  const Streets t = names();
  dm::Navigator nav(*core, t);
  std::string err;
  CHECK(nav.start(kStart, kEnd, 90, &err));
  CHECK(nav.turnKey(1) != 0 && nav.turnKey(1) != nav.turnKey(2) && nav.turnKey(0) == 0);
  nav.setKnownTurns({nav.turnKey(1)});
  const Drive d = drive(nav);
  int about = 0;
  for (const auto& s : d.said) about += s.text.find("left") != std::string::npos || s.text.find("Mill Lane") != std::string::npos;
  CHECK_EQ(about, 1);
}

TEST(more_time_to_react_and_a_car_that_plays_it_late) {
  const auto core = streets();
  const Streets t = names();
  const auto callAt = [&](double more, double lead, double sound) {
    dm::Navigator nav(*core, t);
    nav.setMore(more), nav.setSpeech(lead, true), nav.setTurnSound(sound);
    std::string err;
    CHECK(nav.start(kStart, kEnd, 90, &err));
    const Drive d = drive(nav);
    const Said* s = find(d, "Turn left onto Mill Lane");
    return s ? s->toM : -1.0;
  };
  const double usual = callAt(1, 0, 0);
  CHECK(callAt(1.5, 0, 0) > usual + 25 && callAt(1, 1.5, 0) > usual + 12 && callAt(1, 0, 1.2) >= usual + 11);
}

TEST(what_is_closed_comes_before_what_is_slow) {
  const auto core = streets();
  const Streets t = names();
  dm::Navigator nav(*core, t);
  std::string err;
  CHECK(nav.start(kStart, kEnd, 90, &err));
  dm::RouteIncident queue, shut;
  queue.kind = dm::IncidentKind::Queue, queue.fromM = 700, queue.toM = 900, queue.delayS = 240;
  shut.kind = dm::IncidentKind::Closed, shut.fromM = 720, shut.toM = 800;
  nav.setIncidents({shut, queue});
  const Drive d = drive(nav);
  bool closed = false;
  for (const auto& s : d.said) {
    if (s.cue.kind == dm::Navigator::Alert::Closed) closed = true;
    if (s.cue.kind == dm::Navigator::Alert::Trouble) CHECK(closed);
    if (s.cue.kind == dm::Navigator::Alert::Closed || s.cue.kind == dm::Navigator::Alert::Trouble) CHECK_EQ(s.cue.step, -2);
  }
  CHECK(closed);
}

TEST(held_at_the_lights_it_is_said_once_more) {
  const auto core = streets();
  const Streets t = names();
  dm::Navigator nav(*core, t);
  std::string err;
  CHECK(nav.start(kStart, kEnd, 90, &err));
  const double turn = nav.guidance().steps[1].atM;
  const auto count = [](const Drive& d) { int n = 0; for (const auto& s : d.said) n += s.text == "Turn left onto Mill Lane"; return n; };
  CHECK_EQ(count(drive(nav, [](double) { return true; }, 40, turn - 45)), 2);
  dm::Navigator quick(*core, t);
  CHECK(quick.start(kStart, kEnd, 90, &err));
  CHECK_EQ(count(drive(quick, [](double) { return true; }, 6, turn - 45)), 1);  // a moment only: not forgotten yet
}

TEST(without_gps_it_says_what_is_next_and_not_that_it_is_here) {
  const auto core = streets();
  const Streets t = names();
  dm::Navigator nav(*core, t);
  std::string err;
  CHECK(nav.start(kStart, kEnd, 90, &err));
  const double turn = nav.guidance().steps[1].atM, from = (turn - 700) / 20.0;
  const Drive d = drive(nav, [&](double s) { return s < from || s > from + 40; });
  int blind = 0;
  for (const auto& s : d.said) blind += s.text.rfind("No GPS signal. Next, ", 0) == 0;
  CHECK_EQ(blind, 1);
  CHECK_EQ(d.reroutes, 0);
  CHECK(d.last.arrived);
}

TEST(a_stop_on_the_way) {
  const auto core = streets();
  const Streets t = names();
  dm::Navigator nav(*core, t);
  std::string err;
  CHECK(nav.start(kStart, kEnd, 90, &err));
  CHECK(nav.addStop({51.503, -1.000}, kStart, 90, &err));
  const Drive d = drive(nav);
  int stop = 0, there = 0;
  for (const auto& s : d.said) stop += s.text == "You have reached your stop", there += s.text == "You have arrived";
  CHECK(stop == 1 && there == 1);
  CHECK_EQ(d.last.stopsLeft, 0);
}

TEST(wrong_way_up_a_one_way_road) {
  // A one-way street east, half a mile, with a road for both ways leading to its end.
  const std::vector<dmtest::TinyNode> n = {{1, 51.500, -1.010}, {2, 51.500, -1.000}, {3, 51.505, -1.000}, {4, 51.500, -1.020}};
  const auto core = dm::RoutingCore::open(dmtest::tinyCore("/tmp/dm_test_oneway.dmcore", n, {{1, {1, 2}, true}, {2, {2, 3}}, {3, {4, 1}}}));
  const auto along = [&](std::vector<dm::LatLon> pts, double accuracy, double speed = 13.0) {
    dm::WrongWay w;
    const dm::RouteLine line(std::move(pts));
    double first = -1, t = 0;
    int said = 0;
    for (double at = 0; at < line.lengthM(); at += speed, t += 1) {
      dm::GpsEstimate e;
      e.t = t, e.valid = true, e.pos = line.pointAt(at), e.speedMps = speed, e.headingDeg = e.courseDeg = line.bearingAt(at), e.accuracyM = accuracy;
      if (w.update(*core, e) && first < 0) first = at;
      said += w.toSay(t);
    }
    return std::pair{first, said};
  };
  // Down from the north and right into it, against the arrow: the turn is at 556 m.
  const auto wrong = along({{51.505, -1.000}, {51.500, -1.000}, {51.500, -1.010}}, 5);
  CHECK(wrong.first > 556 + 45 && wrong.first < 556 + 160);
  CHECK(wrong.second >= 2 && wrong.second <= 5);  // at once, and now and then while it lasts
  CHECK(along({{51.500, -1.020}, {51.500, -1.000}, {51.505, -1.000}}, 5).first < 0);  // with the arrow
  CHECK(along({{51.505, -1.000}, {51.500, -1.000}, {51.500, -1.010}}, 25).first < 0);  // a poor GPS cannot tell
  CHECK(along({{51.505, -1.000}, {51.500, -1.000}, {51.500, -1.010}}, 5, 3.0).first < 0);  // somebody parking
}

// ---- the lanes round a roundabout

namespace {
dm::LaneHint lanes(std::vector<std::string> arrows, std::vector<bool> use) {
  dm::LaneHint h;
  h.arrows = std::move(arrows), h.use = std::move(use), h.follow.assign(h.arrows.size(), "");
  return h;
}
dm::LanePass at(double m, int ring, std::vector<bool> use) {
  dm::LanePass p;
  p.atM = m, p.ring = ring, p.lanes = lanes(std::vector<std::string>(use.size(), "none"), std::move(use));
  return p;
}
// In at 100 m by three lanes, past the way out at 130, out at 170.
dm::Guidance ring(std::vector<bool> in, std::vector<dm::LanePass> passes) {
  dm::Guidance g;
  dm::Step s;
  s.type = Maneuver::Roundabout, s.roundaboutExit = 2, s.atM = 100, s.leaveAtM = 170, s.roundaboutExitsAtM = {130, 170};
  s.lanes = lanes({"left", "through", "right"}, std::move(in));
  g.steps = {s}, g.passes = std::move(passes);
  return g;
}
}  // namespace

TEST(one_lane_all_the_way_round) {
  // The left lane leaves at the first way out; the middle one is then the left of two, and that one leaves at ours.
  dm::Guidance g = ring({false, true, false}, {at(130, 1, {false, true, true}), at(170, 2, {true, false})});
  dm::planRings(g);
  const dm::RingPlan& r = g.steps[0].ring;
  CHECK(r.known && r.leaveKnown);
  CHECK_EQ(r.inLane, 2);
  CHECK_EQ(r.outLane, 1);
  CHECK_EQ(r.most, 3);
}

TEST(the_lane_that_does_not_lead_out_gives_way_to_the_one_that_does) {
  // The arrows light the middle lane, but the paint takes only the right one out at ours.
  dm::Guidance g = ring({false, true, false}, {at(130, 1, {false, true, true}), at(170, 2, {false, true})});
  dm::planRings(g);
  CHECK(g.steps[0].ring.known);
  CHECK_EQ(g.steps[0].ring.inLane, 3);
  CHECK_EQ(g.steps[0].lanes.use, (std::vector<bool>{false, false, true}));
  // Two lit, of which one leads all the way: that one is the best.
  dm::Guidance two = ring({false, true, true}, {at(130, 1, {false, true, true}), at(170, 2, {true, false})});
  dm::planRings(two);
  CHECK_EQ(two.steps[0].lanes.best, (std::vector<bool>{false, true, false}));
}

TEST(no_plan_without_all_the_paint) {
  dm::Guidance gap = ring({false, true, false}, {at(170, 2, {true, false})});  // the way out that is passed is not painted on the map
  dm::planRings(gap);
  CHECK(!gap.steps[0].ring.known && gap.steps[0].ring.leaveKnown);
  dm::Guidance end = ring({false, true, false}, {at(130, 1, {false, true, true})});  // nor is ours
  dm::planRings(end);
  CHECK(!end.steps[0].ring.known && !end.steps[0].ring.leaveKnown);
  dm::Guidance other = ring({false, true, false}, {at(130, 1, {false, true}), at(170, 2, {true})});  // two lanes there, three here
  dm::planRings(other);
  CHECK(!other.steps[0].ring.known);
  dm::Guidance far = ring({false, true, false}, {at(130, 1, {false, true, true}), at(190, 2, {true, false})});  // beyond our way out: another roundabout's
  dm::planRings(far);
  CHECK(!far.steps[0].ring.known);
}

// What goes when a line is too long, in this order: the second name of a road, the road only passed through, and the road in the early call.
TEST(a_line_is_a_dozen_words) {
  const auto is = [](const char* line, const char* said) { CHECK_EQ(dm::shortLine(line), std::string(said)); };
  is("Turn right onto Hibel Road, the A537", "Turn right onto Hibel Road, the A537");
  is("At the roundabout, take the 2nd exit onto London Road, the A1114", "At the roundabout, take the 2nd exit onto London Road, the A1114");
  is("At the roundabout, take the 2nd exit onto Ring Road East, the A1114", "At the roundabout, take the 2nd exit onto the A1114");
  is("In 350 yards, at the lights, turn left onto West Town Lane, the A4174", "In 350 yards, at the lights, turn left onto West Town Lane");
  is("In half a mile, at the lights, turn left onto West Town Lane, the A4174", "In half a mile, at the lights, turn left");
  is("In half a mile, at the roundabout, take the 3rd exit onto Bath Road, the A3102. Use the right lane", "In half a mile, at the roundabout, take the 3rd exit. Use the right lane");
  is("Turn right onto Barrhead Road, the B762, then turn left onto Nether Auldhouse Road", "Turn right onto Barrhead Road, then turn left onto Nether Auldhouse Road");
  is("Turn right onto Barrhead Road, the B762, then turn left to stay on Nether Auldhouse Road", "Turn right, then turn left to stay on Nether Auldhouse Road");
  is("At the roundabout, take the 2nd exit onto London Road, the A1114, then at the next roundabout, take the 1st exit onto Westway", "At the roundabout, take the 2nd exit, then at the next roundabout, take the 1st exit");
  is("Go past the next left, then turn left onto Upper Mill Lane, then turn right onto Back Lane", "Go past the next left, then turn left, then turn right onto Back Lane");
  // North and south are two ways; the towns on a sign are one.
  is("In half a mile, use the left lane to take the exit towards the M1, the South", "In half a mile, use the left lane to take the exit towards the M1 South");
  is("In half a mile, use the left lane to take the exit towards the M61, Preston, not the one before it", "In half a mile, use the left lane to take the exit towards the M61, not the one before it");
  // A way off a fast road keeps its road, and the word about the one before it.
  is("In 1 mile, take the exit onto the A6, not the one before it", "In 1 mile, take the exit onto the A6, not the one before it");
  is("Take the exit towards the A303, Basingstoke, not the one before it, then at the roundabout, take the 1st exit onto the A303",
     "Take the exit towards the A303, not the one before it, then at the roundabout, take the 1st exit");
  CHECK_EQ(dm::wordsIn("  Turn left "), 2);
}

// A voice that speaks faster can begin later, and a slow one has to begin sooner.
TEST(the_pace_of_the_voice_moves_the_call) {
  const auto core = streets();
  const Streets t = names();
  const auto callAt = [&](double rate) {
    dm::Navigator nav(*core, t);
    nav.setVoiceSpeed(rate);
    std::string err;
    CHECK(nav.start(kStart, kEnd, 90, &err));
    const Drive d = drive(nav);
    const Said* s = find(d, "Turn left onto Mill Lane");
    return s ? s->toM : -1.0;
  };
  CHECK(callAt(8) > callAt(14) + 11);
  CHECK(callAt(20) <= callAt(14) && callAt(20) > 60);
}
