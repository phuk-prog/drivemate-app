// A provider's speed limits and lanes over ours, what differs, and the driver's answers.
#include "check.hpp"
#include "dm/provider.hpp"

namespace {

using dm::Difference;
using dm::LatLon;

const LatLon kStart{53.40, -2.20};

// 3 km east in 100 m pieces: Mill Lane to 1 km, then Hyde Road; a right turn at 2 km.
struct Drive {
  dm::Route route;
  dm::Guidance g;
  explicit Drive(bool back = false) {
    for (int i = 0; i <= 30; ++i) {
      route.points.push_back(dm::destination(kStart, 90, (back ? 30 - i : i) * 100.0));
      g.pointAtM.push_back(i * 100.0);
      if (i == 30) break;
      const bool mill = back ? i >= 20 : i < 10;
      route.ways.push_back(mill ? 1 : 2);
      dm::RoadPiece p;
      p.name = mill ? "Mill Lane" : "Hyde Road";
      p.speedLimitMph = 30;
      g.pieces.push_back(p);
    }
    dm::Step depart, turn, arrive;
    depart.type = dm::Maneuver::Depart;
    turn.type = dm::Maneuver::Right;
    turn.atM = 2000;
    turn.lanes = dm::lanesFor("left|through|right", 1);
    arrive.type = dm::Maneuver::Arrive;
    arrive.atM = 3000;
    g.steps = {depart, turn, arrive};
  }
};

}  // namespace

TEST(provider_limits_become_uk_limits) {
  // As TomTom rounds them, and as whole miles an hour in km/h.
  for (auto [kmh, mph] : {std::pair{32.0, 20}, {48.0, 30}, {48.3, 30}, {50.0, 30}, {64.0, 40}, {80.0, 50}, {81.0, 50}, {96.0, 60}, {97.0, 60},
                          {112.0, 70}, {113.0, 70}, {8.0, 5}, {16.0, 10}, {24.0, 15}, {0.0, 0}, {-1.0, 0}, {60.0, 0}, {130.0, 0}, {255.0, 0}})
    CHECK_EQ(dm::ukLimitMph(kmh), mph);
  CHECK_EQ(dm::laneArrow("SLIGHT_RIGHT"), std::string("slight_right"));
  CHECK_EQ(dm::laneArrow("STRAIGHT"), std::string("through"));
  CHECK_EQ(dm::laneArrow("SOMETHING_NEW"), std::string(""));
}

TEST(a_different_limit_is_shown_and_noted_without_the_providers_figure) {
  Drive d;
  // The same to 1 km, then 40 from 1,000 m; our map says 30 all the way. A change 50 m early is not a difference.
  const auto out = dm::useProvider(d.route, d.g, {{0, 1000, 30}, {1000, 1700, 40}, {1700, 1800, 20}, {1800, 3000, 30}}, {});
  CHECK_EQ(out.size(), static_cast<size_t>(1));
  CHECK_EQ(d.g.pieces[12].speedLimitMph, 40);
  CHECK_EQ(d.g.pieces[17].speedLimitMph, 20);
  CHECK_EQ(d.g.pieces[5].speedLimitMph, 30);
  if (out.empty()) return;
  CHECK_EQ(out[0].road, std::string("Hyde Road"));
  CHECK_EQ(out[0].mapMph, 30);
  CHECK_EQ(out[0].way, static_cast<int64_t>(2));
  CHECK_EQ(out[0].rank, 0);
  CHECK_NEAR(out[0].fromM, 1020, 1);
  CHECK_NEAR(out[0].toM, 1680, 1);
  CHECK_NEAR(out[0].headingDeg, 90, 1);
  CHECK(out[0].points.size() >= 6);
}

TEST(a_road_with_no_limit_on_the_map_is_filled_in) {
  Drive d;
  for (int i = 0; i < 10; ++i) d.g.pieces[static_cast<size_t>(i)].speedLimitMph = 0;
  const auto out = dm::useProvider(d.route, d.g, {{0, 1000, 20}}, {});
  for (const auto& x : out) CHECK(x.theirMph == 20);
  CHECK_EQ(d.g.pieces[3].speedLimitMph, 20);
  CHECK_EQ(d.g.pieces[20].speedLimitMph, 30);  // no news: ours stays
  CHECK_EQ(out.size(), static_cast<size_t>(1));
  if (!out.empty()) CHECK_EQ(out[0].rank, 2);
}

TEST(provider_lanes_come_first_and_only_real_differences_count) {
  Drive d;
  // The same markings, with a slighter arrow: shown, not a difference.
  auto out = dm::useProvider(d.route, d.g, {}, {{1900, 1990, {{"left", "through", "slight_right"}, {false, false, true}}}});
  CHECK(out.empty());
  CHECK_EQ(d.g.steps[1].lanes.arrows.back(), std::string("slight_right"));
  // Two lanes, not three.
  Drive e;
  out = dm::useProvider(e.route, e.g, {}, {{1900, 1995, {{"through", "right"}, {false, true}}}});
  CHECK_EQ(out.size(), static_cast<size_t>(1));
  CHECK_EQ(e.g.steps[1].lanes.arrows.size(), static_cast<size_t>(2));
  if (!out.empty()) {
    CHECK(out[0].kind == Difference::Kind::Lanes);
    CHECK_EQ(out[0].mapLanes, std::string("left|through|right"));
  }
  // An unmarked lane, no lane to choose, or lanes from another junction: ours stay.
  Drive f;
  out = dm::useProvider(f.route, f.g, {}, {{1900, 1995, {{"", "right"}, {false, true}}}, {1900, 1996, {{"right", "right"}, {true, true}}},
                                           {900, 1000, {{"through", "right"}, {false, true}}}});
  CHECK(out.empty());
  CHECK_EQ(f.g.steps[1].lanes.arrows.size(), static_cast<size_t>(3));
}

// The map and the live lanes do not agree about a way off: never a lane that does not lead there, and the lanes that both know first.
TEST(a_way_off_is_from_the_outside_whoever_says_it) {
  const auto with = [](std::vector<std::string> arrows, std::vector<bool> use) {
    Drive d;
    d.g.steps[1].type = dm::Maneuver::ExitLeft;
    d.g.steps[1].lanes = {{"slight_left", "through", "through"}, {true, false, false}, {"slight_left", "", ""}};
    dm::useProvider(d.route, d.g, {}, {{1900, 1995, {std::move(arrows), std::move(use)}}});
    return d.g.steps[1].lanes;
  };
  // Only the 2nd lane, which the 1st one is not: not about this way off. Ours stay.
  CHECK(with({"through", "slight_left", "through"}, {false, true, false}).arrows.front() == "slight_left");
  // Two lanes there, one here: both are drawn, and the one that is sure is the one to be in.
  const auto two = with({"slight_left", "slight_left;through", "through"}, {true, true, false});
  CHECK(two.use == std::vector<bool>({true, true, false}));
  CHECK(two.best == std::vector<bool>({true, false, false}));
  // The same number: nothing to choose.
  CHECK(with({"left", "through", "through"}, {true, false, false}).best.empty());
  // A bus lane outside it is nobody's.
  CHECK(with({"bus", "slight_left", "through"}, {false, true, false}).use == std::vector<bool>({false, true, false}));
}

TEST(the_drivers_answer_beats_both_maps_and_is_not_asked_again) {
  Drive first;
  const auto out = dm::useProvider(first.route, first.g, {{1000, 1700, 40}}, {{1900, 1995, {{"through", "right"}, {false, true}}}});
  CHECK_EQ(out.size(), static_cast<size_t>(2));
  if (out.size() != 2) return;
  const std::vector<dm::Answer> said = {{Difference::Kind::Limit, out[0].points, true, 50, ""},
                                        {Difference::Kind::Lanes, out[1].points, false, 0, "left;through|right|right"}};
  Drive again;
  dm::useAnswers(again.route, again.g, said);
  CHECK(dm::useProvider(again.route, again.g, {{1050, 1650, 40}}, {{1900, 1995, {{"through", "right"}, {false, true}}}}).empty());
  CHECK_EQ(again.g.pieces[13].speedLimitMph, 50);
  CHECK_EQ(again.g.pieces[18].speedLimitMph, 30);
  CHECK_EQ(again.g.steps[1].lanes.arrows.size(), static_cast<size_t>(3));
  CHECK(again.g.steps[1].lanes.use == (std::vector<bool>{false, true, true}));
  // Coming back along the road: the limit counts, the lanes do not.
  Drive back(true);
  dm::useAnswers(back.route, back.g, said);
  CHECK_EQ(back.g.pieces[15].speedLimitMph, 50);
  CHECK(!back.g.steps[1].lanesAnswered);
}
