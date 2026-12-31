// The drive: the route, where the car is along it, the next step and what is ahead.
#include "navigator_parts.hpp"

#include <set>

namespace dm {

using namespace nav;

Navigator::Navigator(const RoutingCore& core, const TagSource& tags, RouteOptions options, NavigatorConfig cfg)
    : core_(core), tags_(tags), options_(options), cfg_(cfg) {}

Navigator::Cue Navigator::cueOf(const std::string& said) const {
  Cue c;
  c.route = routeNo_;
  if (!said.empty() && said == lastAlert_) {
    c.step = -2;
    c.kind = lastAlertKind_;
    return c;
  }
  if (said == lastSpoken_ && lastSpokenStep_ >= 0 && lastSpokenStep_ < static_cast<int>(guidance_.steps.size())) {
    c.step = lastSpokenStep_;
    // On a roundabout the exit is still to come after its start.
    const Step& st = guidance_.steps[static_cast<size_t>(c.step)];
    c.untilM = std::max(st.atM, st.leaveAtM) + 5.0;
    c.last = lastSpokenAct_;
  }
  return c;
}

// The way from one stop to the next (or to the end): as it was planned before, when it was. `kept` gets those that are in use now.
Route Navigator::legBetween(LatLon from, LatLon to, const RouteOptions& o, std::vector<Leg>& kept) {
  const auto same = [](LatLon a, LatLon b) { return a.lat == b.lat && a.lon == b.lon; };
  for (const Leg& l : legs_)
    if (same(l.from, from) && same(l.to, to)) {
      kept.push_back(l);
      return l.route;
    }
  kept.push_back({from, to, core_.routes(from, to, o).front()});
  return kept.back().route;
}

int64_t Navigator::turnKey(int k) const {
  if (k < 1 || k >= static_cast<int>(guidance_.steps.size()) || route_.ways.empty()) return 0;
  const Step& st = guidance_.steps[static_cast<size_t>(k)];
  if (st.type == Maneuver::Arrive || st.type == Maneuver::Depart || st.point < 1) return 0;
  // Round a roundabout to the road it is left by.
  size_t out = static_cast<size_t>(st.point);
  while (st.leaveAtM > st.atM && out + 1 < route_.ways.size() && guidance_.pointAtM[out] < st.leaveAtM - 0.5) ++out;
  if (out >= route_.ways.size()) return 0;
  uint64_t h = 1469598103934665603ULL;
  for (const int64_t w : {route_.ways[static_cast<size_t>(st.point) - 1], route_.ways[out]}) h = (h ^ static_cast<uint64_t>(w)) * 1099511628211ULL, h ^= h >> 29;
  return static_cast<int64_t>(h & ((1ULL << 52) - 1)) | 1;  // (fits in a double, and is never 0)
}

bool Navigator::replan(LatLon from, double headingDeg) {
  if (!active_ || arrived_) return false;
  return plan(from, headingDeg, nullptr, 400'000);
}

// After a mistake, the way back by turning round, where that saves minutes and the road is one to do it on: a street with
// two-way traffic, 40 mph or less, no main road, no lights close by. A sign against it is not on the map there: "where it
// is safe" leaves the place to the driver.
std::optional<Route> Navigator::turningRound(LatLon from, const RouteOptions& o, const Route& on) const {
  if (!std::isfinite(o.headingDeg)) return std::nullopt;
  const Tags* here = on.ways.empty() ? nullptr : tags_.way(on.ways.front());
  if (!here) return std::nullopt;
  static const std::set<std::string> kStreets{"residential", "unclassified", "living_street", "tertiary", "secondary"};
  if (!kStreets.count(here->get("highway")) || !here->get("junction").empty()) return std::nullopt;
  if (const std::string& way = here->get("oneway"); !way.empty() && way != "no") return std::nullopt;
  RouteOptions either = o;
  either.headingDeg = std::nan("");
  Route back = core_.routes(from, to_, either).front();
  if (back.points.size() < 2 || back.ways.front() != on.ways.front()) return std::nullopt;
  const RouteLine line(back.points);
  if (bearingDiffDeg(o.headingDeg, line.bearingAt(std::min(3.0, line.lengthM() / 2))) <= 120.0) return std::nullopt;
  if (on.seconds + on.liveDelayS - (back.seconds + back.liveDelayS) < cfg_.turnRoundSavesS || back.closed) return std::nullopt;
  const Guidance g = buildGuidance(on, tags_, to_, junctions_, roadside_);
  if (g.pieces.empty() || g.pieces.front().dual || g.pieces.front().speedLimitMph > 40) return std::nullopt;
  if (!g.signalsAtM.empty() && g.signalsAtM.front() < 60.0) return std::nullopt;
  return back;
}

bool Navigator::plan(LatLon from, double headingDeg, std::string* error, int liveEffort, double speedMps, bool mayTurn) {
  RouteOptions o = options_;
  o.headingDeg = headingDeg;
  o.wanted = 1;
  o.live = live_;
  o.departUtcS = clock_ ? clock_() : 0;
  o.liveEffort = liveEffort;  // a reroute must be quick: a longer look comes with the next live check
  const std::vector<LatLon> wanted = stops_;
  try {
    // A stop the car has reached is done.
    std::vector<LatLon> stops = stops_;
    if (!stops.empty() && distanceM(from, stops.front()) < 50.0) stops.erase(stops.begin());
    if (!stops.empty()) {
      // Car to the first stop, on to the next, and so to the destination, as one route.
      Route whole;
      std::vector<double> atM;
      std::vector<LatLon> ends;
      std::vector<Leg> kept;
      LatLon at = from;
      double done = 0.0;
      bool first = true;
      for (const LatLon& stop : stops) {
        const Route leg = first ? core_.routes(at, stop, o).front() : legBetween(at, stop, o, kept);
        first = false;
        done += RouteLine(leg.points).lengthM();
        atM.push_back(done);
        ends.push_back(leg.points.back());
        whole = joinRoutes(whole, leg);
        at = stop;
        o.departUtcS = 0;  // how long the driver stays there is not known
        o.headingDeg = std::nan("");  // it may leave a stop either way
        o.liveEffort = std::min(o.liveEffort, 60'000);
      }
      const Route last = legBetween(at, to_, o, kept);
      legs_ = std::move(kept);
      use(joinRoutes(whole, last));
      stopAtM_ = std::move(atM);
      stopEnd_ = std::move(ends);
      stops_ = std::move(stops);
    } else {
      stops_.clear();
      stopAtM_.clear();
      stopEnd_.clear();
      Route on = core_.routes(from, to_, o).front();
      if (std::optional<Route> back = mayTurn ? turningRound(from, o, on) : std::nullopt) {
        use(std::move(*back));
        turnChosen_ = true;
      } else {
        use(std::move(on));
        if (speedMps >= 3.0) pastFirstTurn(from, o, speedMps);
      }
    }
    // By the time the drive really takes, not the plain driving time: open then too, or not used.
    if (o.departUtcS > 0 && shutAhead(0.0)) {
      const auto clock = std::exchange(clock_, nullptr);
      stops_ = wanted;
      const bool done = plan(from, headingDeg, error, liveEffort, speedMps, mayTurn);
      clock_ = clock;
      return done;
    }
    turnRound_ = std::isfinite(headingDeg) && bearingDiffDeg(headingDeg, line_->bearingAt(std::min(3.0, line_->lengthM() / 2))) > 120.0;
  } catch (const RoutingError& e) {
    if (error) *error = e.what();
    return false;
  }
  return true;
}

// A new route whose first turn is a second or two off is no use: the driver hears of it going past. Go on by
// that turn instead, if the road goes on, and plan from there.
bool Navigator::pastFirstTurn(LatLon from, const RouteOptions& o, double speedMps) {
  if (guidance_.steps.size() < 2) return false;
  const Step st = guidance_.steps[1];
  if (st.type == Maneuver::Arrive || st.type == Maneuver::Continue || st.type == Maneuver::Roundabout || st.type == Maneuver::UTurn ||
      st.atM > std::max(12.0, speedMps * cfg_.reactS) || st.point < 1) return false;
  const auto there = route_.exits.find(st.point);
  if (there == route_.exits.end()) return false;
  const size_t j = static_cast<size_t>(st.point);
  size_t before = j - 1;
  while (before > 0 && distanceM(route_.points[before], route_.points[j]) < 5.0) --before;
  const double in = j > 0 && distanceM(route_.points[before], route_.points[j]) >= 1.0 ? bearingDeg(route_.points[before], route_.points[j]) : o.headingDeg;
  const RouteExit* on = nullptr;
  for (const RouteExit& x : there->second)
    if (!x.accessOnly && bearingDiffDeg(x.bearingDeg, in) < 45.0 && (!on || bearingDiffDeg(x.bearingDeg, in) < bearingDiffDeg(on->bearingDeg, in))) on = &x;
  if (!on) return false;
  try {
    const LatLon past = destination(route_.points[j], on->bearingDeg, 25.0);
    RouteOptions a = o;
    a.live = nullptr;
    const Route first = core_.routes(from, past, a).front();
    // Straight there, on that road.
    if (first.metres > st.atM + 45.0 || first.ways.empty() || first.ways.back() != on->way) return false;
    RouteOptions b = o;
    b.headingDeg = on->bearingDeg;
    const Route rest = core_.routes(first.points.back(), to_, b).front();
    if (rest.points.size() < 2 || distanceM(rest.points.front(), first.points.back()) > 2.0 ||
        bearingDiffDeg(bearingDeg(rest.points[0], rest.points[1]), on->bearingDeg) > 60.0) return false;
    // Not at any price: miles to the next way off, or none.
    if (first.seconds + rest.seconds > route_.seconds + 240.0) return false;
    use(joinRoutes(first, rest));
    return true;
  } catch (const RoutingError&) {
    return false;
  }
}

// Whether a road on the way that is open only at times may be shut when the car gets there.
bool Navigator::shutAhead(double alongM) const {
  if (route_.timed.empty()) return false;
  if (!clock_) return true;
  const auto it = std::upper_bound(guidance_.pointAtM.begin(), guidance_.pointAtM.end(), alongM);
  const int from = std::clamp(static_cast<int>(it - guidance_.pointAtM.begin()) - 1, 0, static_cast<int>(guidance_.pointAtM.size()) - 1);
  return !core_.timedOpen(route_, etaElapsedS_, from, clock_(), delays_ ? std::max(0.0, delays_->aheadS(alongM, line_->lengthM())) : 0.0);
}

void Navigator::use(Route r) {
  ++routeNo_;
  Guidance g = buildGuidance(r, tags_, to_, junctions_, roadside_);
  countTurns(core_, tags_, r, g);
  useAnswers(r, g, answers_);
  useVehicle(r, g, vehicle_);
  etaElapsedS_ = driveTiming(r, g, conditions_);
  section_ = {};
  saved_.match(r, g);
  route_ = std::move(r);
  guidance_ = std::move(g);
  const double blind = matcher_ && matcher_->last().coasting ? matcher_->last().t - matcher_->blindS() : -1.0;
  matcher_.reset();
  line_ = std::make_unique<RouteLine>(route_.points);
  matcher_ = std::make_unique<RouteMatcher>(*line_);
  if (blind >= 0.0) matcher_->startBlind(blind);
  tracker_.useRoute(line_.get());
  matcher_->setTiming(guidance_.pointAtM, etaElapsedS_);
  said_.assign(guidance_.steps.size(), 0);
  cameraSaid_.assign(guidance_.camerasAtM.size(), 0);
  bendSaidAtM_ = -1e9;
  limitWarnedAtM_ = -1.0;
  passSaidAtM_ = wentPastAtM_ = -1e9;
  longStep_ = stepNow_ = passNow_ = -1;
  lanesUp_ = false;
  incidents_.clear();  // they were placed along the old route
  incidentsSaid_.clear();
  delays_.reset();
  ahead_.clear();
  lastAlongM_ = 0;
  steeredM_ = steeredT_ = steeredVar_ = 0.0;
  offsetWas_ = -1.0;
  drivenM_ = 1e9;  // it may start off it
  beside_ = parted_ = nowhere_ = other_ = 0;
  forkDoubt_ = false;
  againStep_ = -1, agains_ = 0, stoodS_ = 0.0;
  otherwise_ = false;
  turnRound_ = false;
  against_ = 0;
  // Places on the old route mean nothing on this one; the words last said still do.
  lastSpokenStep_ = -1;
  lastSpokenAtM_ = -1e9;
}

std::optional<Difference> Navigator::correctLimit(int mph) {
  if (!active_ || !matcher_ || route_.points.size() < 2 || !matcher_->last().onRoute) return std::nullopt;
  const Difference d = limitStretch(route_, guidance_, matcher_->last().alongM);
  Answer a;
  a.points = d.points;
  a.bothWays = !d.oneWay;
  a.mph = mph;
  answers_.push_back(a);
  // By the pieces themselves: a line laid back onto the route could miss the ends.
  for (size_t i = 0; i < guidance_.pieces.size(); ++i) {
    const double mid = (guidance_.pointAtM[i] + guidance_.pointAtM[i + 1]) / 2;
    if (mid < d.fromM || mid > d.toM) continue;
    guidance_.pieces[i].speedLimitMph = mph;
    guidance_.pieces[i].answered = true;
  }
  etaElapsedS_ = driveTiming(route_, guidance_, conditions_);
  matcher_->setTiming(guidance_.pointAtM, etaElapsedS_);
  return d;
}

void Navigator::setProvider(const std::vector<LimitStretch>& limits, const std::vector<LaneStretch>& lanes) {
  if (route_.points.empty()) return;
  ahead_ = useProvider(route_, guidance_, limits, lanes);
  etaElapsedS_ = driveTiming(route_, guidance_, conditions_);
  matcher_->setTiming(guidance_.pointAtM, etaElapsedS_);
}

void Navigator::compareRoads(const std::vector<FactStretch>& facts, bool toll, bool unpaved, bool numbers) {
  if (route_.points.empty()) return;
  for (Difference& d : roadDifferences(route_, guidance_, core_, facts, toll, unpaved, numbers)) ahead_.push_back(std::move(d));
  std::sort(ahead_.begin(), ahead_.end(), [](const Difference& a, const Difference& b) { return a.toM < b.toM; });
}

void Navigator::startWith(Route route, LatLon to) {
  to_ = to;
  arrived_ = false;
  departSaid_ = false;
  reroutes_ = 0;
  joined_ = false;  // it may set off from a car park
  misses_ = 0;
  stops_.clear();
  stoodAt_.reset();
  stopAtM_.clear();
  stopEnd_.clear();
  firstT_ = -1.0;
  use(std::move(route));
  active_ = true;
}

bool Navigator::addStop(LatLon stop, LatLon from, double headingDeg, std::string* error) {
  std::vector<LatLon> all = stops_;
  all.insert(all.begin(), stop);
  return setStops(std::move(all), from, headingDeg, error);
}

bool Navigator::setStops(std::vector<LatLon> stops, LatLon from, double headingDeg, std::string* error) {
  if (!active_) {
    if (error) *error = "not driving";
    return false;
  }
  std::swap(stops_, stops);
  if (!plan(from, headingDeg, error)) {
    stops_ = std::move(stops);  // keep the old route if a stop cannot be reached
    return false;
  }
  return true;
}

bool Navigator::start(LatLon from, LatLon to, double headingDeg, std::string* error) {
  to_ = to;
  stops_.clear();
  arrived_ = false;
  stoodAt_.reset();
  departSaid_ = false;
  reroutes_ = 0;
  joined_ = false;
  misses_ = 0;
  firstT_ = -1.0;
  active_ = plan(from, headingDeg, error);
  return active_;
}

int Navigator::pieceAt(double alongM) const {
  const auto& d = guidance_.pointAtM;
  const auto it = std::upper_bound(d.begin(), d.end(), alongM);
  int i = static_cast<int>(it - d.begin()) - 1;
  return std::clamp(i, 0, static_cast<int>(guidance_.pieces.size()) - 1);
}

void Navigator::setConditions(const TripConditions& c) {
  if (c == conditions_) return;
  conditions_ = c;
  if (route_.points.empty()) return;
  // The time given is now, and the car is some way along: at the start of the route it was earlier.
  TripConditions atStart = c;
  if (c.minute >= 0.0 && matcher_) atStart.minute = std::fmod(c.minute - elapsedAt(matcher_->last().alongM) / 60.0 + 7 * 1440.0, 7 * 1440.0);
  etaElapsedS_ = driveTiming(route_, guidance_, atStart);
  matcher_->setTiming(guidance_.pointAtM, etaElapsedS_);
}

double Navigator::elapsedAt(double alongM) const {
  const int i = pieceAt(alongM);
  const auto& d = guidance_.pointAtM;
  const double len = d[i + 1] - d[i];
  const double f = len > 0 ? std::clamp((alongM - d[i]) / len, 0.0, 1.0) : 0.0;
  return etaElapsedS_[i] + f * (etaElapsedS_[i + 1] - etaElapsedS_[i]);
}

bool Navigator::routeUsesWayNear(int64_t way, double alongM) const {
  const int from = pieceAt(alongM - 300.0), to = pieceAt(alongM + 300.0);
  for (int i = from; i <= to; ++i)
    if (route_.ways[i] == way) return true;
  return false;
}

NavState Navigator::update(const GpsEstimate& raw) {
  NavState s = step(raw);
  for (const std::string& line : s.say) talkingUntilT_ = std::max(talkingUntilT_, raw.t) + 0.5 + static_cast<double>(line.size()) / cfg_.lettersPerS;
  return s;
}

NavState Navigator::step(const GpsEstimate& raw) {
  Now now{raw, raw, {}, {}, {}};
  if (!active_ || !raw.valid) return now.s;
  now.s.active = true;
  // Is the car on the route?
  wrongWay(now);
  waitForSignal(now);
  steering(now);
  onAnotherRoad(now);
  howFarOff(now);
  turnedOff(now);
  besideTheRoute(now);
  whichRoad(now);
  joinedIt(now);
  newRoute(now);
  stillTheWay(now);
  passDifferences(now);
  // Where that is, and what comes next.
  roadHere(now);
  whatIsAhead(now);
  nextStep(now);
  whichLanes(now);
  // What to say.
  if (atStop(now)) return now.s;
  if (atEnd(now)) return now.s;
  talk(now);
  return std::move(now.s);
}

// A difference counts once the car has gone along it: from before its middle to past its end.
void Navigator::passDifferences(Now& now) {
  const RouteMatch& m = now.m;
  if (m.onRoute && !m.coasting) {
    std::erase_if(ahead_, [&](const Difference& d) {
      if (m.alongM < d.toM) return false;
      const bool drove = lastAlongM_ > (d.fromM + d.toM) / 2 && m.alongM - d.toM < 200.0;
      const bool known = std::any_of(passed_.begin(), passed_.end(), [&](const Difference& o) {
        return o.kind == d.kind && o.way == d.way && distanceM(o.points.back(), d.points.back()) < 100.0;
      });
      if (drove && !known) passed_.push_back(d);
      return true;
    });
    lastAlongM_ = m.alongM;
  }
}

// The road, its limit, the average speed and what is left of the way.
void Navigator::roadHere(Now& now) {
  const GpsEstimate& est = now.est;
  NavState& s = now.s;
  const RouteMatch& m = now.m;
  const double along = m.alongM;
  // The GPS wobbles back a few metres at the sign: the limit does not go back with it.
  if (along > roadAlongM_ || roadAlongM_ - along > 15.0) roadAlongM_ = along;
  const int piece = pieceAt(roadAlongM_);
  s.road = guidance_.pieces[piece];
  s.forkDoubt = forkDoubt_;
  s.speedLimitMph = m.onRoute && !m.coasting && !s.offRoute && !forkDoubt_ ? s.road.speedLimitMph : 0;
  if (s.speedLimitMph > 0) {
    s.lowerLimitMph = lowerLimitAhead(guidance_, piece, along, s.lowerLimitInM, lowerLimitReachM(est.speedMps, cfg_.speechLeadS, cfg_.more));
  }
  {
    SectionSpan z;
    if (saved_.start >= 0 && saved_.contains(along)) z = {saved_.start, saved_.end, steadyLimitMph(guidance_, saved_.start, saved_.end)};
    else z = sectionAt(guidance_, along);
    s.sectionMph = section_.sample(z.start >= 0 && !s.offRoute && !s.rerouted && (m.onRoute || m.coasting), along, est.t, m.onRoute && !m.coasting, z.start);
    s.sectionActive = section_.active;
    if (s.sectionActive) {
      s.sectionLeftM = std::max(0.0, z.end - along);
      s.sectionLimitMph = z.limitMph;
      s.sectionWhole = section_.whole;
      s.sectionWaiting = section_.waiting;
    }
  }
  s.remainingM = std::max(0.0, line_->lengthM() - along);
  s.remainingS = std::max(0.0, etaElapsedS_.back() - elapsedAt(along));
  if (delays_) s.liveDelayS = delays_->aheadS(along, line_->lengthM());
}

// Cameras, humps, lights and everything else to look out for.
void Navigator::whatIsAhead(Now& now) {
  NavState& s = now.s;
  const RouteMatch& m = now.m;
  const double along = m.alongM;
  for (double c : guidance_.camerasAtM) {
    const double d = c - along;
    if (d < 0.0) continue;
    if (d > 2000.0 || !cfg_.warnCameras) break;
    if (s.nextCameraM < 0.0) s.nextCameraM = d;
    ++s.camerasAhead;
  }
  for (double g : guidance_.humpsAtM) {
    const double d = g - along;
    if (d < 0.0) continue;
    if (d > 500.0) break;
    if (s.nextHumpM < 0.0) s.nextHumpM = d;
    ++s.humpsAhead;
  }
  {
    const auto& all = guidance_.spots;
    uint32_t seen = 0;
    for (auto it = std::lower_bound(all.begin(), all.end(), along, [](const Roadside::Passed& p, double m) { return p.atM < m; }); it != all.end() && it->atM - along <= 800.0; ++it) {
      if (seen >> it->kind & 1) continue;
      seen |= 1u << it->kind;
      s.spots.push_back(*it);
      s.spots.back().atM -= along;
    }
  }
  for (double g : guidance_.signalsAtM) {
    const double d = g - along;
    if (d < 0.0) continue;
    if (d > 1000.0) break;
    if (s.nextSignalM < 0.0) s.nextSignalM = d;
    ++s.signalsAhead;
  }
}

// The next step: the first not yet passed. A roundabout stays current until it is left.
void Navigator::nextStep(Now& now) {
  const GpsEstimate& est = now.est;
  NavState& s = now.s;
  const RouteMatch& m = now.m;
  const double along = m.alongM;
  const auto& steps = guidance_.steps;
  s.stepIndex = -1;
  for (int k = 1; k < static_cast<int>(steps.size()); ++k) {
    const double done = std::max(steps[k].atM, steps[k].leaveAtM) + 5.0;
    if (along < done || steps[k].type == Maneuver::Arrive) {
      s.stepIndex = k;
      break;
    }
  }
  // A turn that is done stays done: the GPS wobbling back a few metres must not bring its card up again.
  if (stepNow_ > s.stepIndex && s.stepIndex >= 0 && stepNow_ < static_cast<int>(steps.size())) {
    const Step& done = steps[stepNow_ - 1];
    if (along > std::max(done.atM, done.leaveAtM) - 40.0) s.stepIndex = stepNow_;
  }
  const bool newStep = now.newStep = s.stepIndex != stepNow_;
  if (newStep && stepNow_ >= 1 && s.stepIndex == stepNow_ + 1 && m.onRoute && !m.coasting && !s.offRoute) s.turnMade = turnKey(stepNow_);
  stepNow_ = s.stepIndex;
  if (s.stepIndex >= 0) {
    // Until there is something to do: the next step, or lanes to mind before it.
    double next = steps[s.stepIndex].atM;
    for (const LanePass& p : guidance_.passes)
      if (p.say && p.atM > along) {
        next = std::min(next, p.atM);
        break;
      }
    s.quietS = std::max(0.0, elapsedAt(next) - elapsedAt(along));
  }
  if (s.stepIndex >= 0) {
    const Step& st = steps[s.stepIndex];
    // At the turn is at the turn, though the GPS may wobble back a few metres.
    if (newStep) atStep_ = false;
    s.toStepM = atStep_ && st.atM - along < 15.0 ? 0.0 : std::max(0.0, st.atM - along);
    atStep_ = s.toStepM <= 0.0;
    s.toReadyM = atStep_ ? 0.0 : std::max(0.0, readyAtM(st) - along);
    if (st.type == Maneuver::Roundabout)
      for (double x : st.roundaboutExitsAtM) s.roundaboutExitsPassed += along > x ? 1 : 0;
    // "Then" only when it helps: the next step is close and the one after follows
    // within about 12 s of it (a driver plans two moves, not a list).
    if (s.stepIndex + 1 < static_cast<int>(steps.size())) {
      const double v = std::max(est.speedMps, 8.0);
      const double gap = steps[s.stepIndex + 1].atM - std::max(st.atM, st.leaveAtM);
      const double near = std::clamp(v * 20.0, 250.0, 1200.0);
      if (gap < std::max(150.0, v * 12.0) && s.toStepM < near) {
        s.thenIndex = s.stepIndex + 1;
        s.thenGapM = std::max(0.0, gap);
      }
    }
  }
}

// A junction on the way to that step where some lanes leave the road. Not once the step's own lanes matter more.
void Navigator::whichLanes(Now& now) {
  const GpsEstimate& est = now.est;
  NavState& s = now.s;
  const bool newStep = now.newStep;
  const double along = now.m.alongM;
  const auto& steps = guidance_.steps;
  s.laneRangeM = laneRangeM(s.road, s.road.speedLimitMph, est.speedMps, cfg_.more);
  if (s.stepIndex >= 0 && s.toReadyM > 0.0) s.laneRangeM += s.toStepM - s.toReadyM;  // for a way off: from where its lane opens
  if (s.stepIndex >= 0) {
    const Before b = roadsBefore(steps[s.stepIndex], along);
    if (beforeStep_ != s.stepIndex) beforeStep_ = s.stepIndex, beforeLeast_ = b.count;
    beforeLeast_ = std::min(beforeLeast_, b.count);  // the GPS wobbling back does not bring one back
    if (s.toStepM <= earlyCallM(paceMps(s.road, s.road.speedLimitMph, est.speedMps), fastRoad(s.road), cfg_.more) && steps[s.stepIndex].type != Maneuver::ExitLeft) s.roadsBefore = beforeLeast_, s.roadsBeforeSure = b.sure;
  }
  // Lanes that are up stay up (slowing down shortens the range), and a card is not shown for a moment only to
  // be replaced by them.
  if (newStep) lanesUp_ = false;
  // (Also when the lanes of a junction on the way have just gone: the next ones, not the card for a moment.)
  const bool changed = newStep || (passNow_ >= 0 && passNow_ < static_cast<int>(guidance_.passes.size()) && guidance_.passes[passNow_].atM <= along) || (atStep_ && lanesUp_);
  const double soon = changed || lanesUp_ ? 1.3 : 1.0, moment = changed ? est.speedMps * 3.0 : 0.0;  // what would come within three seconds comes at once
  if (s.stepIndex >= 0 && !steps[s.stepIndex].lanes.use.empty() && (lanesUp_ || s.toStepM <= soon * s.laneRangeM + moment)) {
    lanesUp_ = true;
    s.laneRangeM = std::max(s.laneRangeM, s.toStepM + 1.0);
  }
  for (int k = 0; k < static_cast<int>(guidance_.passes.size()); ++k) {
    const double to = guidance_.passes[k].atM - along;
    if (to <= 0.0) continue;
    const bool stepNear = s.stepIndex >= 0 && s.toStepM - to < 150.0 && s.toStepM <= s.laneRangeM && !steps[s.stepIndex].lanes.use.empty();
    // They take the place of the next turn on the screen, so only when they are the next thing to know.
    // Its lanes have not begun: nor does a later one's show yet.
    if (along + moment < guidance_.passes[k].fromM && passNow_ != k) break;
    // On the roundabout its own lanes are all there is to know.
    if (guidance_.passes[k].ring > 0) {
      s.passIndex = k, s.toPassM = to;
      break;
    }
    // Someone has to move over: as early as for a turn.
    const double share = guidance_.passes[k].say && s.road.motorway ? 1.0 : 0.5;
    if ((to <= share * laneRangeM(s.road, s.road.speedLimitMph, est.speedMps, cfg_.more) * (changed ? 1.3 : 1.0) + moment || passNow_ == k) && (s.stepIndex < 0 || to < s.toStepM) && !stepNear) s.passIndex = k, s.toPassM = to;
    break;
  }
  passNow_ = s.passIndex;
  const std::vector<LaneStage>* stages = s.passIndex >= 0 ? &guidance_.passes[s.passIndex].stages : s.stepIndex >= 0 ? &steps[s.stepIndex].stages : nullptr;
  if (stages && !stages->empty()) {
    s.laneStage = -1;
    for (const LaneStage& x : *stages) s.laneStage += x.fromM <= along;
  }
}

// A stop on the way. True: it has just been said, and that is enough for now.
bool Navigator::atStop(Now& now) {
  const GpsEstimate& est = now.est;
  NavState& s = now.s;
  const RouteMatch& m = now.m;
  const double along = m.alongM;
  if (est.speedMps > 1.0 || stoppedT_ < 0.0) stoppedT_ = est.t;
  const double stoppedFor = now.stoppedFor = est.t - stoppedT_;
  // Standing by where it is, not by speed: some receivers give none, and then the position's wander looks like motion.
  if (anchorT_ < 0.0 || distanceM(est.pos, anchor_) > std::max(20.0, 2.0 * est.accuracyM)) anchor_ = est.pos, anchorT_ = est.t;
  const double standingFor = now.standingFor = std::max(stoppedFor, est.t - anchorT_);
  // The stop on the way: reached when the car stands beside it, or has gone by it. Later routes leave it out.
  // Beside it: the place asked for, or where the road to it ends (round a services car park the two can be far apart).
  const double stopM = !stops_.empty() && stopAtM_.size() == stops_.size() ? stopAtM_.front() : -1.0;
  const double toStop = stops_.empty() ? 1e9 : std::min(distanceM(est.pos, stops_.front()), stopM >= 0.0 ? distanceM(est.pos, stopEnd_.front()) : 1e9);
  if (!stops_.empty() && !m.coasting &&
      ((stoppedFor >= 5.0 && toStop < 70.0) ||
       (standingFor >= cfg_.parkedS && toStop < cfg_.parkedWithinM) ||
       (m.onRoute && stopM >= 0.0 && ((stoppedFor >= 5.0 && std::fabs(along - stopM) < 60.0) || along > stopM + 30.0)))) {
    stops_.erase(stops_.begin());
    if (stopM >= 0.0) stopAtM_.erase(stopAtM_.begin()), stopEnd_.erase(stopEnd_.begin());  // at once: a wrong turn in the next seconds must not lead back to it
    sayStop_ = est.t;
    stoodAt_ = est.pos;
  }
  if (stoodAt_ && distanceM(est.pos, *stoodAt_) > 60.0) stoodAt_.reset();
  s.stopsLeft = static_cast<int>(stops_.size());
  if (!stopAtM_.empty() && stopAtM_.size() == stops_.size() && stopAtM_.front() >= along) {
    s.toStopM = stopAtM_.front() - along;
    s.toStopS = std::max(0.0, elapsedAt(stopAtM_.front()) - elapsedAt(along));
  }
  if (sayStop_ >= 0.0 && est.t - lastPromptT_ >= cfg_.minPromptGapS) {
    const bool fresh = est.t - sayStop_ < 20.0;
    sayStop_ = -1.0;
    if (fresh) {
      s.say.push_back("You have reached your stop");
      lastPromptT_ = est.t;
      return true;
    }
  }
  return false;
}

// Arrived: at the end of the route, or at the place asked for by another way in.
bool Navigator::atEnd(Now& now) {
  const GpsEstimate& est = now.est;
  NavState& s = now.s;
  const RouteMatch& m = now.m;
  const double stoppedFor = now.stoppedFor;
  const double standingFor = now.standingFor;
  const auto& steps = guidance_.steps;
  const bool atEnd = m.onRoute && s.remainingM <= cfg_.arriveWithinM;
  // Passing close to the destination on another carriageway must not silence
  // the remaining turns. Allow a different entrance only at the end of the drive.
  const bool finalApproach = s.stepIndex >= 0 && steps[s.stepIndex].type == Maneuver::Arrive;
  const double toPlace = distanceM(est.pos, to_);
  // Parked: beside the place or the end of the road to it, as near as this receiver can tell.
  const bool parked = !m.coasting && stoppedFor >= 8.0 &&
                      std::min(toPlace, distanceM(est.pos, route_.points.back())) <= std::clamp(2.5 * est.accuracyM, 20.0, 40.0);
  // Or in the street close by, for long enough that it is no queue: people park where they can.
  // (Not while still at the stop on the way: that may be a street from the end.)
  const bool parkedNear = !m.coasting && !stoodAt_ && est.speedMps < 2.0 && standingFor >= (s.nextSignalM >= 0.0 && s.nextSignalM < 80.0 ? cfg_.parkedAtLightsS : cfg_.parkedS) &&
                          stops_.empty() && (s.remainingM <= cfg_.parkedWithinM || toPlace <= cfg_.parkedWithinM * 0.8);
  const bool alternateEntrance = parked || parkedNear || (!m.coasting && est.speedMps <= 9.0 && toPlace <= 20.0 &&
                                            s.remainingM < 200.0 && (stoppedFor >= 3.0 || !m.onRoute));
  const bool atPlace = alternateEntrance ||
                       (finalApproach && s.remainingM < 200.0 && toPlace <= cfg_.arriveWithinM + 10.0 &&
                        (s.remainingM < 60.0 || stoppedFor >= 3.0));
  // Without GPS the guess is out by a share of the way since: the driver slows for the end, or for a light.
  const bool sure = !m.coasting || (matcher_->blindS() <= cfg_.blindSureS && matcher_->blindS() * est.speedMps <= cfg_.blindArriveM);
  // The first places after a long time without GPS are still half a guess.
  if (m.coasting && matcher_->blindS() > 10.0) lastBlindT_ = est.t;
  const bool regained = m.coasting || est.t - lastBlindT_ >= 4.0;
  const bool arriveNow = !arrived_ && sure && regained && ((atEnd && (finalApproach || s.remainingM <= 5.0)) || atPlace);
  // Still moving and a prompt was just said (e.g. "Bear right, then your destination is ahead"): hold the
  // arrival for the prompt gap, so the two are not spoken on top of each other. A stopped car, or a
  // drive that ends, is announced at once, so the arrival is never lost. (Arrival is still said.)
  if (arriveNow && est.speedMps > 2.0 && est.t - lastPromptT_ < cfg_.minPromptGapS) return true;
  if (arriveNow) {
    arrived_ = true;
    s.arrived = true;
    s.say.push_back(steps.back().text);
    lastPromptT_ = est.t;
    return true;
  }
  return false;
}

// What is said now.
void Navigator::talk(Now& now) {
  const GpsEstimate& est = now.est;
  NavState& s = now.s;
  const RouteMatch& m = now.m;
  const double along = m.alongM;
  s.arrived = arrived_;
  if (!arrived_ && m.onRoute) {
    if (turnRound_) {
      // Its turns are told from the other side: they would send the driver the wrong way.
      if (s.turnRound && est.t - turnRoundSaidT_ > 30.0) {
        s.say.push_back("Turn round where it is safe");
        turnRoundSaidT_ = lastPromptT_ = est.t;
      }
      s.passIndex = -1;
    } else {
      nowM_ = s.match.alongM;
      goPast(est, s);
      prompts(est, s);
      passes(est, s);
    }
    // The most dangerous first (the app's data/Danger.kt has the same order): what is said keeps the others waiting.
    trouble(est, s, along);
    bends(est, s, along);
    cameras(est, s, along);
    limits(est, s, along);
  }
}

}  // namespace dm
