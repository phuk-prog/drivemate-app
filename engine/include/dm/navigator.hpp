#pragma once
// The navigator: follows the car along the route and says what to do, when.
//
// Each update takes the GPS filter's estimate and returns what the screen shows
// (next step, distance to it, the step after, road, speed limit, arrival time)
// and what the voice should say now. When the driver leaves the route it plans
// a new one at once, offline, from where the car is and the way it points,
// and carries on quietly (the screen shows "New route"; no extra voice).
//
// When it speaks, for each step (UK wording, yards and miles):
//  - on fast roads (motorways, 60-70 mph limits): at about 1 mile and 880 yards;
//  - elsewhere: about 25 s ahead ("In 300 yards, turn left onto ...");
//  - lanes with the first of these: "In 300 yards, use the left lane to turn left onto ...";
//  - then about 7 s before the junction (9 s where a slip road leaves a fast road) ("Turn left onto ..."), joined to the
//    step after it if that comes straight after ("..., then turn right").
// Never after the junction, and never two prompts on top of each other.

#include <algorithm>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <unordered_set>
#include <vector>

#include "dm/gps_filter.hpp"
#include "dm/guidance.hpp"
#include "dm/road_tracker.hpp"
#include "dm/route_matcher.hpp"
#include "dm/provider.hpp"
#include "dm/road_rules.hpp"
#include "dm/route_rail.hpp"
#include "dm/routing_core.hpp"
#include "dm/traffic.hpp"
#include "dm/way_tags.hpp"
#include "dm/wrong_way.hpp"

namespace dm {

struct NavState {
  bool active = false;
  RouteMatch match;
  int stepIndex = -1;          // the next step (into Guidance::steps), -1 when none
  double toStepM = 0.0;        // distance to it along the route
  double toReadyM = 0.0;       // to where the driver has to be ready for it, as on the signs: where the lane for a way off opens (readyAtM)
  int thenIndex = -1;          // the step after it: only when the next step is near and this one follows soon after
  double thenGapM = 0.0;       // from the next step to the one after it
  double laneRangeM = 0.0;     // lanes are shown from this far away
  int passIndex = -1;          // a junction to go straight through before the next step, near enough to show its lanes
  int laneStage = 0;           // which of the stages of that junction, or of the next step, is on the road here; -1: none yet
  int roadsBefore = 0;         // other roads to the same side that come before that step's turn, once it is near: "2nd left"
  bool roadsBeforeSure = true;  // ...everybody would count them
  double toPassM = 0.0;        // (into Guidance::passes); -1 when there is none
  int roundaboutExitsPassed = 0;  // on a roundabout: exits already passed
  RoadPiece road;              // the road the car is on
  int speedLimitMph = 0;
  bool forkDoubt = false;  // the car is more likely on the other of two roads that part here: nothing about ours is sure
  int lowerLimitMph = 0;
  double lowerLimitInM = 0;
  double nextCameraM = -1;     // to the nearest speed camera ahead (within 2 km), or -1
  int camerasAhead = 0;        // speed cameras ahead within 2 km
  double nextSignalM = -1;     // to the nearest traffic lights ahead (within 1 km), or -1
  int signalsAhead = 0;        // traffic lights ahead within 1 km
  double nextHumpM = -1;       // to the nearest speed hump or bump ahead (within 500 m), or -1
  int humpsAhead = 0;          // humps and bumps ahead within 500 m
  // The nearest of each kind ahead, within 800 m; `atM` is how far it is from the car.
  std::vector<Roadside::Passed> spots;
  // The next bend that is too tight for the speed the car is going (within 400 m); kind 0 when there is none.
  int bendKind = 0;            // Bend::Kind
  bool bendRight = false;
  double bendInM = -1;
  // Live trouble ahead on the route (online), near enough to matter now; kind None when there is none.
  RouteIncident incident;
  double incidentInM = -1;     // to where the driver meets it
  double sectionMph = 0;
  bool sectionActive = false;
  double sectionLeftM = 0;       // to the end of the section
  int sectionLimitMph = 0;       // 0: unknown, or it changes on the way
  bool sectionWhole = false;     // measured from the section's start, not from somewhere in it
  bool sectionWaiting = false;   // no signal: no figure for now
  int stopsLeft = 0;           // stops still to be made
  double toStopM = -1.0, toStopS = -1.0;  // to the next of them, or -1
  double remainingM = 0.0;
  double remainingS = 0.0;     // without the live delay
  double liveDelayS = -1.0;    // live traffic still ahead on the route; -1 when it is not known
  bool offRoute = false;
  bool rerouted = false;       // true on the update that switched to a new route
  bool arrived = false;
  bool wrongWay = false;       // along a one-way road against its traffic, as far as can be told
  const char* why = "";        // with a new route: what showed that the car had left the old one (for the log and the tests)
  double quietS = 0.0;         // until there is something to do: a turn, or lanes to mind
  int64_t turnMade = 0;        // on the update that left a turn behind: which (Navigator::turnKey)
  bool turnRound = false;      // the route goes the other way: no way on (a dead end), or going on costs minutes
  std::vector<std::string> say;  // speak these now, in order
};

struct NavigatorConfig {
  bool autoReroute = true;      // a new route by itself after a wrong turn
  double rerouteRetryS = 8.0;   // first wait before planning again if the car has not joined the new route
  double rerouteMaxWaitS = 30.0;  // the wait doubles up to this
  double arriveWithinM = 30.0;  // arrived when this close to the end of the route
  double reactS = 4.0;          // a new route's first turn must be this far off for a driver to hear of it and take it
  double blindArriveM = 150.0;  // ...and how far it may have come like that and still be told that it is there
  double blindSureS = 30.0;     // without GPS, how long the car's place along the route is still trusted
  double blindSayS = 12.0;      // ... and from when a direction says that it is a guess
  double biasMaxM = 80.0;       // the most a GPS is taken to slide
  double parkedS = 45.0;        // standing this long near the end...
  double parkedAtLightsS = 120.0;  // ...with traffic lights just ahead it may only be waiting
  double parkedWithinM = 130.0; // ...is having parked there
  double farM = 45.0;           // from here on it matters whether it is still getting further
  double besideM = 75.0;        // this far to one side with no other road there is the GPS, not the car
  double minPromptGapS = 3.0;   // between an early prompt and the one before it
  double turnRoundSavesS = 180.0;  // after a wrong turn, turning round must save this much to be suggested
  double speechLeadS = 0.0;     // the car plays the voice this much late: everything is said this much sooner
  double soundS = 0.0;          // the sound before the last call for a turn: the words start this much later
  double more = 1.0;            // the driver's time to react: above 1 everything comes sooner, below it later (call_timing.hpp)
  double lettersPerS = 14.0;    // how fast the phone's voice speaks: measured by the app, kLettersPerS until then
  bool sayBends = true;         // hairpins and the like, aloud; they are on the screen anyway
  // Only what has to be heard: the call to prepare and the call at the turn, cameras, closed roads and queues. Not the first call a
  // mile off when another comes, "Continue for nine miles", the reminder at the corner, lower limits or bends: those are on the screen.
  bool brief = false;
  bool warnCameras = true;      // speed cameras ahead, on the screen and aloud
  double remindM = 23.0;        // in town, a turn is said once more this far before it (25 yards)
};

class Navigator {
 public:
  Navigator(const RoutingCore& core, const TagSource& tags, RouteOptions options = {}, NavigatorConfig cfg = {});

  // Plans from `from` (pointing `headingDeg`, or NaN) to `to`. Returns false with
  // the reason if there is no route.
  bool start(LatLon from, LatLon to, double headingDeg, std::string* error);
  // Starts on a route already planned (the one the driver picked in the preview).
  void startWith(Route route, LatLon to);
  // Adds a stop on the way, before the others: the route becomes the car to the first stop, on to the next, and so to the
  // destination, and stays so on reroutes until each is made. Plans from `from` (the car's place now).
  bool addStop(LatLon stop, LatLon from, double headingDeg, std::string* error);
  // All the stops still to be made, in this order. When there is no way through them the old ones stay.
  bool setStops(std::vector<LatLon> stops, LatLon from, double headingDeg, std::string* error);
  const std::vector<LatLon>& stops() const { return stops_; }
  void clearStop() { stops_.clear(); }
  // Optional direction-specific section selected before driving.
  void setSection(LatLon from, LatLon to) { saved_.from = from; saved_.to = to; }
  // Avoid settings for this and later plans (reroutes).
  void setOptions(const RouteOptions& o) { options_ = o; legs_.clear(); }
  // Where motorway junction numbers come from (the map packs); may be null. Not owned.
  void setJunctions(const JunctionSource* j) { junctions_ = j; }
  void setRoadside(const Roadside* r) { roadside_ = r; }
  void setSpeech(double leadS, bool sayBends) { cfg_.speechLeadS = leadS; cfg_.sayBends = sayBends; }
  void setTurnSound(double seconds) { cfg_.soundS = seconds; }
  void setBrief(bool on) { cfg_.brief = on; }
  void setMore(double more) { cfg_.more = more; }
  void setVoiceSpeed(double lettersPerS) { cfg_.lettersPerS = std::clamp(lettersPerS, 8.0, 30.0); }
  // Turns the driver has made so often that the call at the turn is enough for them; see NavState::turnMade.
  void setKnownTurns(std::unordered_set<int64_t> keys) { known_ = std::move(keys); }
  // A turn by the roads it goes from and to, the same on every route; 0 for what is no turn. Fits in a double.
  int64_t turnKey(int step) const;
  // What a line of the last update's `say` is about, so that it can be dropped when it no longer holds: a direction is for one step of
  // one route, and is worth nothing once the car is past `untilM` along it. A warning (camera, bend, limit, trouble) is step -2; anything
  // else is a notice (step -1). `kind` says which warning it is, so that nobody has to tell it from its words.
  enum class Alert { None = 0, Camera = 1, LowerLimit = 2, Bend = 3, Trouble = 4, Closed = 5, WrongWay = 6 };
  struct Cue {
    int route = 0;        // counts up with every new route
    int step = -1;
    double untilM = -1.0;
    Alert kind = Alert::None;
    bool last = false;  // the last full call before the turn: the one a sound goes before
  };
  Cue cueOf(const std::string& said) const;
  // Off: after a wrong turn the car stays off the route until replan() is called or it comes back by itself.
  void setAutoReroute(bool on) { cfg_.autoReroute = on; }
  void setCameraWarnings(bool on) { cfg_.warnCameras = on; }
  // What the arrival time allows for (trip_time.hpp).
  void setConditions(const TripConditions& c);
  // The time now (UTC seconds): with it, roads that are shut at set times are used when they are open. Without, never.
  void setClock(std::function<int64_t()> clock) { clock_ = std::move(clock); }
  // Live trouble on the current route (layIncidents); replaces the last list. A new route drops it.
  void setIncidents(std::vector<RouteIncident> list) { incidents_ = std::move(list); }
  // Live delays on the current route (layDelays); none: not known. A new route drops them.
  void setDelays(std::optional<RouteDelays> d) { delays_ = std::move(d); }
  // The cameras and queues still to come on the whole drive, for the line at the screen's edge. `gap`: as for routeRail.
  Rail rail(double alongM, double gap) const {
    return line_ ? routeRail(line_->lengthM(), alongM, guidance_.camerasAtM, delays_ ? &*delays_ : nullptr, gap) : Rail{};
  }
  // Live trouble to go round when a new route is planned (reroutes, stops, replan).
  void setLive(std::shared_ptr<const LiveRoads> live) {
    if (live != live_) legs_.clear();
    live_ = std::move(live);
  }
  // What is driven: its legal speeds, from the next route on. (Its limits come with setLive.)
  void setVehicle(const Vehicle& v) { vehicle_ = v; }
  // The driver took the faster way offered: plans again from the car, with the live trouble.
  bool replan(LatLon from, double headingDeg);
  // What the driver has said about the roads; for this and later routes.
  void setAnswers(std::vector<Answer> a) { answers_ = std::move(a); }
  // The driver, on the spot: the limit on this road is `mph` (0: not known). Used at once, and on later routes. Returns the stretch, with
  // what was shown there before; nothing when the car is not on the route.
  std::optional<Difference> correctLimit(int mph);
  // A provider's limits and lanes for the current route, shown in place of the map's.
  // What can be seen beside the road (setLandmarks in guidance.hpp), for the current route.
  void setLandmarks(const std::vector<Landmark>& all, const std::vector<std::string>& words) { dm::setLandmarks(route_, guidance_, all, words); }
  void setProvider(const std::vector<LimitStretch>& limits, const std::vector<LaneStretch>& lanes);
  // Where our map said something else, only on roads this drive has gone along.
  // What else it says: only compared, never shown in place of the map's. Call it after setProvider.
  void compareRoads(const std::vector<FactStretch>& facts, bool toll, bool unpaved, bool numbers);
  // Those still to come on this route.
  const std::vector<Difference>& differencesAhead() const { return ahead_; }
  const std::vector<Difference>& differences() const { return passed_; }

  // One GPS estimate (about once a second, and between fixes from the filter's prediction).
  NavState update(const GpsEstimate& est);

  bool active() const { return active_; }
  const Route& route() const { return route_; }
  const Guidance& guidance() const { return guidance_; }
  int reroutes() const { return reroutes_; }

 private:
  NavState step(const GpsEstimate& raw);
  // One look at the drive, as it goes through the parts of step().
  struct Now {
    const GpsEstimate& raw;  // as the receiver gave it
    GpsEstimate est;         // less what it is known to be out by
    NavState s;
    RouteMatch m;
    RoadTracker::Verdict which;  // the roads around weighed against each other
    bool leaving = false;        // further and further from the route
    bool fork = false;           // on the other road of two that part here
    bool newStep = false;        // the step before it has just been done
    double stoppedFor = 0.0, standingFor = 0.0;  // seconds: by speed, and by place
  };
  // In this order. The first eleven are in navigator_follow.cpp.
  void wrongWay(Now& now);
  void waitForSignal(Now& now);
  void steering(Now& now);
  void onAnotherRoad(Now& now);
  void howFarOff(Now& now);
  void turnedOff(Now& now);
  void besideTheRoute(Now& now);
  void whichRoad(Now& now);
  void joinedIt(Now& now);
  void newRoute(Now& now);
  void stillTheWay(Now& now);
  void passDifferences(Now& now);
  void roadHere(Now& now);
  void whatIsAhead(Now& now);
  void nextStep(Now& now);
  void whichLanes(Now& now);
  bool atStop(Now& now);
  bool atEnd(Now& now);
  void talk(Now& now);
  // The next step, as it goes through the parts of prompts() (navigator_say.cpp). Those that give a bool: true, and there is no more to say.
  struct Call {
    const GpsEstimate& est;
    NavState& s;
    const Step& st;
    const int k;           // its number
    const double d;        // metres to it
    const double v;        // speed, at least 5 m/s
    const double unsureM;  // how far out its place along the route may be
    const double shownM;   // it is counted to so far before it: the lane for a way off opens there (readyAtM)
    const double leadM;    // and is said so much sooner for it
    bool known = false;    // a turn made time and again
    bool fast = false;
    bool gapOk = false;    // quiet for long enough
    bool unsure = false;   // no GPS for a while
    std::string lanes = {};  // the words for them, where they are to be said
    std::string call = {};   // the last call
    double act = 0.0, callV = 0.0;  // where that is due, and the speed it is timed for
  };
  bool goingOnFor(const GpsEstimate& est, NavState& s);
  void setOff(const GpsEstimate& est, NavState& s);
  bool turnAtTheStart(const GpsEstimate& est, NavState& s);
  bool sameRoadAgain(Call& c);
  bool nextExitIsOurs(Call& c);
  bool afterAWait(Call& c);
  bool exitNotHeard(Call& c);
  bool atTheCorner(Call& c);
  void arriving(Call& c);
  bool lastCall(Call& c);
  void early(Call& c);
  void speak(Call& c, int level, std::string text);
  int exitsBehind(const Call& c, double by) const;
  bool wayOffBefore(const Step& st) const;
  // Until about when the last line is being said. What is no hurry waits for it.
  double talkingUntilT_ = -1e9;
  bool quiet(double t) const { return t >= talkingUntilT_ && t - lastPromptT_ >= cfg_.minPromptGapS; }
  bool plan(LatLon from, double headingDeg, std::string* error, int liveEffort = 60'000, double speedMps = 0.0, bool mayTurn = false);
  std::optional<Route> turningRound(LatLon from, const RouteOptions& o, const Route& on) const;
  void use(Route r);
  struct Leg {
    LatLon from, to;
    Route route;
  };
  Route legBetween(LatLon from, LatLon to, const RouteOptions& o, std::vector<Leg>& kept);
  bool pastFirstTurn(LatLon from, const RouteOptions& o, double speedMps);
  bool shutAhead(double alongM) const;
  void prompts(const GpsEstimate& est, NavState& s);
  void cameras(const GpsEstimate& est, NavState& s, double alongM);
  void limits(const GpsEstimate& est, NavState& s, double alongM);
  void passes(const GpsEstimate& est, NavState& s);
  void goPast(const GpsEstimate& est, NavState& s);
  void bends(const GpsEstimate& est, NavState& s, double alongM);
  void trouble(const GpsEstimate& est, NavState& s, double alongM);
  double nowM_ = 0.0;  // where the car is along the route, for spoken()
  std::string straightOnTheSame(const Step& s, std::string words) const;
  std::string spoken(int stepIndex, bool withChain, double speed) const;
  int pieceAt(double alongM) const;
  double elapsedAt(double alongM) const;
  bool routeUsesWayNear(int64_t way, double alongM) const;

  const RoutingCore& core_;
  const TagSource& tags_;
  const JunctionSource* junctions_ = nullptr;
  const Roadside* roadside_ = nullptr;
  TripConditions conditions_;
  std::function<int64_t()> clock_;
  double timedLookT_ = -1e9;  // when the times of the roads ahead were last looked at
  RouteOptions options_;
  std::shared_ptr<const LiveRoads> live_;
  std::optional<RouteDelays> delays_;
  NavigatorConfig cfg_;
  std::unordered_set<int64_t> known_;
  LatLon to_;
  Vehicle vehicle_;
  std::vector<LatLon> stops_;  // still to be made, the next one first
  // The ways from stop to stop, and on to the end. A wrong turn changes only the way to the first of them, so these are kept until the
  // choices or the live trouble change.
  std::vector<Leg> legs_;
  SavedSection saved_;
  SectionAverage section_;
  Route route_;
  std::vector<double> etaElapsedS_;
  Guidance guidance_;
  std::unique_ptr<RouteLine> line_;
  std::unique_ptr<RouteMatcher> matcher_;
  RoadTracker tracker_{core_};
  WrongWay wrongWay_;
  double notBeforeT_ = -1e9;   // when "not the one before it" was said
  double wentPastAtM_ = -1e9;  // the last exit that was said to be the wrong one
  bool active_ = false;
  bool arrived_ = false;
  const char* why_ = "";
  double steeredVar_ = 0.0;  // how far steeredM_ can be out, squared
  double offsetSlow_ = 0.0;  // how far off it was some seconds ago
  int farS_ = 0;
  double offsetWas_ = -1.0, jumpedT_ = -1e9;  // how far off it was one place ago, and when that last rose by more than a car can go
  double lastBlindT_ = -1e9;  // when it last went by guessing, after a while of that
  bool departSaid_ = false;
  int reroutes_ = 0;
  int routeNo_ = 0;  // routes used so far on this drive, stops and all
  int otherRoad_ = 0;  // fixes in a row that fit another road better than the route
  double steeredM_ = 0.0;  // how far the car has steered to one side of the route lately (metres, right is positive)
  double steeredT_ = 0.0;
  double biasE_ = 0.0, biasN_ = 0.0;  // how far the GPS has slid off without the car steering (metres)
  std::vector<double> rerouteT_;      // new routes in the last minute
  std::vector<double> stopAtM_;       // where each is along the route
  double firstT_ = -1.0;    // the first estimate of this drive
  int goodFixes_ = 0;
  bool settled_ = false;    // the receiver has known where it is
  LatLon anchor_;           // where the car has been standing, and since when
  double anchorT_ = -1.0;
  std::vector<LatLon> stopEnd_;  // where the road to each ends
  double headingT_ = -1e9;           // when the car last moved fast enough to be sure of its direction
  bool turnRound_ = false;           // the route starts against the way the car points
  int against_ = 0;                  // fixes in a row going against a route it has not joined yet
  double turnRoundT_ = -1e9, turnRoundSaidT_ = -1e9, turnAskedT_ = -1e9;
  bool turnChosen_ = false;          // the last plan turns round to save time, though there is a way on
  double roadAlongM_ = -1e9;  // where the road and its limit are looked up
  bool atStep_ = false;  // the turn itself has been reached
  int stepNow_ = -1, passNow_ = -1;  // what the screen shows
  bool lanesUp_ = false;             // the lanes for that step are up
  int longStep_ = -1;           // "Continue on the M4 for 29 miles": for this step, said or not
  bool longSaid_ = false;
  double passSaidAtM_ = -1e9;  // the last junction whose lanes were said
  double sayStop_ = -1.0;   // a stop was reached then, not yet said
  std::optional<LatLon> stoodAt_;  // the stop on the way that the car has not left yet
  double stoppedT_ = -1.0;  // when the car last moved
  double drivenM_ = 1e9, drivenT_ = 0.0;  // driven since last on the line
  int other_ = 0;      // fixes in a row where the GPS as it is, not as put right, is on another road
  bool otherwise_ = false;
  int fitted_ = 0;
  int against180_ = 0;  // fixes in a row going the other way beside the route
  int nowhere_ = 0;    // fixes in a row that looked off the route but on no road at all
  int beside_ = 0;     // fixes in a row that fit another road, steered there or not
  bool forkDoubt_ = false;  // two roads part here, and the other one is the likelier by now
  double stoodS_ = 0.0, promptsT_ = 0.0;  // standing since the last call, for saying it again
  int againStep_ = -1, agains_ = 0;
  int parted_ = 0;     // fixes in a row that show the car on the other of two roads that part at a small angle
  bool joined_ = true;   // the car has been on the current route since it was planned
  int misses_ = 0;       // reroutes in a row without the car joining the new route
  int onIt_ = 0;         // fixes in a row on the route, going its way
  double lastRerouteTry_ = -1e9;
  double lastPromptT_ = -1e9;
  std::string lastAlert_;   // the last warning said (see Cue)
  Alert lastAlertKind_ = Alert::None;
  std::string lastSpoken_;  // the last instruction said, to avoid repeating it
  double lastSpokenT_ = -1e9;
  LatLon lastSpokenPlace_;  // the junction it was for
  int lastSpokenStep_ = -1;
  bool lastSpokenAct_ = false;  // it was the call at the turn
  int waitedStep_ = -1;  // its last call waited until another road was passed
  int beforeStep_ = -1, beforeLeast_ = 0;  // roads still to pass before that step's turn: only ever fewer
  double lastSpokenAtM_ = -1e9;  // route metres of the last instruction said
  std::vector<int> said_;  // per step: bit 0 far (1 mile), 1 near 880 yards, 2 prepare, 3 act
  std::vector<char> cameraSaid_;  // per speed camera on the route: warned, or passed
  double bendSaidAtM_ = -1e9;
  std::vector<RouteIncident> incidents_, incidentsSaid_;
  std::vector<Answer> answers_;
  std::vector<Difference> ahead_, passed_;
  double lastAlongM_ = 0;
  double limitWarnedAtM_ = -1.0;  // along the route, where the last lower limit was announced
};

}  // namespace dm
