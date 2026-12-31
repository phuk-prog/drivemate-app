#include "dm/navigator.hpp"
#include "dm/call_timing.hpp"
#include "dm/turn_count.hpp"
#include "dm/trip_time.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <set>
#include <utility>

#include "dm/uk_distance.hpp"

namespace dm {
namespace {

constexpr int kFar = 1, kHalf = 2, kPrepare = 4, kAct = 8, kLanes = 16, kNow = 32;

std::string lowerFirst(std::string s) {
  if (!s.empty()) s[0] = static_cast<char>(std::tolower(static_cast<unsigned char>(s[0])));
  return s;
}

// "turn right onto Hibel Road, the A537" said after another instruction: the name will do, the number comes in its turn.
std::string withoutNumber(const std::string& s) {
  const size_t p = s.rfind(", the ");
  if (p == std::string::npos || p + 7 >= s.size() || (s[p + 6] != 'A' && s[p + 6] != 'B') ||
      !std::isdigit(static_cast<unsigned char>(s[p + 7])) || s.find(' ', p + 6) != std::string::npos || s.find(" onto ") > p) return s;
  return s.substr(0, p);
}

// A turn in two words, for the last few yards.
const char* shortTurn(Maneuver m) {
  switch (m) {
    case Maneuver::Left: return "Turn left";
    case Maneuver::Right: return "Turn right";
    case Maneuver::SlightLeft: return "Bear left";
    case Maneuver::SlightRight: return "Bear right";
    case Maneuver::SharpLeft: return "Sharp left";
    case Maneuver::SharpRight: return "Sharp right";
    default: return nullptr;
  }
}

bool fastRoad(const RoadPiece& r) { return r.motorway || r.speedLimitMph >= 60; }

}  // namespace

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

std::optional<MissAsk> Navigator::missAsk(int k) const {
  if (!active_ || arrived_ || !line_ || k < 1 || k >= static_cast<int>(guidance_.steps.size())) return std::nullopt;
  const Step& st = guidance_.steps[static_cast<size_t>(k)];
  switch (st.type) {
    case Maneuver::Left: case Maneuver::Right: case Maneuver::SlightLeft: case Maneuver::SlightRight: case Maneuver::SharpLeft: case Maneuver::SharpRight:
    case Maneuver::KeepLeft: case Maneuver::KeepRight: case Maneuver::ExitLeft: case Maneuver::ExitRight: break;
    default: return std::nullopt;
  }
  const Step& last = guidance_.steps[static_cast<size_t>(k) - 1];
  const double before = std::max({0.0, st.atM - 25.0, (st.atM + std::max(last.atM, last.leaveAtM)) / 2});
  const size_t p = static_cast<size_t>(st.point);
  if (p + 1 >= route_.points.size() || route_.elapsedS.size() != route_.points.size() || st.atM - before < 4.0) return std::nullopt;
  MissAsk a;
  a.from = line_->pointAt(before);
  a.headingDeg = line_->bearingAt(before);
  // Where the road parts gently the first metres of the one are nearly the other's: those are left out.
  const bool gentle = st.type == Maneuver::KeepLeft || st.type == Maneuver::KeepRight || st.type == Maneuver::ExitLeft || st.type == Maneuver::ExitRight;
  const double skip = st.atM + (gentle ? 50.0 : 0.0);
  for (size_t i = p; i < route_.points.size() && (a.taken.size() < 2 || guidance_.pointAtM[i] < skip + 80.0); ++i)
    if (guidance_.pointAtM[i] >= skip) a.taken.push_back(route_.points[i]);
  if (a.taken.size() < 2) return std::nullopt;
  a.takenNode = route_.nodeIds.size() > p + 1 ? route_.nodeIds[p + 1] : 0;
  // As far as the next stop, or to the end.
  a.to = to_;
  double endM = line_->lengthM();
  for (size_t i = 0; i < stopAtM_.size() && i < stops_.size(); ++i)
    if (stopAtM_[i] > st.atM + 1.0) {
      a.to = stops_[i];
      endM = stopAtM_[i];
      break;
    }
  size_t end = route_.points.size() - 1;
  while (end > p && guidance_.pointAtM[end] > endM + 1.0) --end;
  a.restS = route_.elapsedS[end] - route_.elapsedS[p] + (st.atM - before) / 12.0;
  a.options = options_;
  a.options.wanted = 1;
  a.options.goal = RouteGoal::Quickest;
  a.live = live_;
  return a;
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

std::string Navigator::spoken(int k, bool withChain, double speed) const {
  const Step& s = guidance_.steps[k];
  std::string own = s.text;
  // Word for word what the step before it was, a moment ago: without a word more it sounds like the old one said twice.
  if (k > 1 && guidance_.steps[k - 1].text == s.text) {
    const Step& p = guidance_.steps[k - 1];
    const double since = s.atM - std::max(p.atM, p.leaveAtM);
    if (s.type == Maneuver::Roundabout && since < 800.0 && own.rfind("At the roundabout", 0) == 0) {
      own = "At the next roundabout" + own.substr(17);
    } else if (since > 30.0 && since < 200.0) {
      for (const char* move : {"Bear left", "Bear right", "Keep left", "Keep right", "Turn left", "Turn right"})
        if (own.rfind(move, 0) == 0) own.insert(std::string(move).size(), " again");
    }
  }
  // Only what is still to come when the words are out: once it is behind, the driver would wait for the next one.
  // "Go past this exit, then take the next one" has been said of the exit before it: once is enough.
  const bool pastSaid = s.type == Maneuver::ExitLeft && !s.openings.empty() && std::fabs(s.openings.back().atM - wentPastAtM_) < 1.0;
  // Lights or a landmark at the turn are better than a count: there is then no other road to take it for.
  std::string text = s.atLights ? "At the lights, " + lowerFirst(own) : !s.landmark.empty() && !cfg_.brief && s.landmarkAtM > nowM_ + 2.0 * speed &&
                             s.atM - nowM_ < (s.landmark == "petrol station" || s.landmark == "church" ? 300.0 : 550.0)
                         ? "After the " + s.landmark + ", " + lowerFirst(own) : pastSaid || s.type != Maneuver::ExitLeft ? own : withCount(s, own, nowM_, 2.0 * speed);
  if (withChain && k + 1 < static_cast<int>(guidance_.steps.size())) {
    const Step& n = guidance_.steps[k + 1];
    const double end = std::max(s.atM, s.leaveAtM);
    const double gap = n.atM - end;
    // "..., then turn right" when the next step comes within about 10 s.
    // The same instruction again (a junction split into two steps) is not a second move.
    if (gap < std::max(120.0, speed * 10.0) && n.type != Maneuver::Arrive && n.text == s.text) {
      // Said once; nothing to add. But two mini-roundabouts in a row are two.
      if (n.type == Maneuver::MiniRoundabout) text += ", then the same at the next mini-roundabout";
    } else if (gap < std::max(120.0, speed * 10.0) && n.type != Maneuver::Arrive) {
      // Two in a row: "then at the next roundabout".
      std::string next = lowerFirst(withoutNumber(withCount(n, n.text, end, 15.0)));
      if (n.type == Maneuver::Roundabout && s.type == Maneuver::Roundabout && next.rfind("at the roundabout", 0) == 0) next = "at the next roundabout" + next.substr(17);
      text += ", then " + next;
      // A short turn immediately followed by another on the same side can
      // fall between fixes. Include both while keeping the instruction short.
      if (k + 2 < static_cast<int>(guidance_.steps.size()) &&
          (n.type == Maneuver::Right || n.type == Maneuver::Left)) {
        const Step& next = guidance_.steps[k + 2];
        // Name the road too: "then turn right onto the A302", not a vague "then right again".
        if (next.type == n.type && next.atM - n.atM <= 30.0 && text.size() <= 90)
          text += ", then " + lowerFirst(withoutNumber(next.text));
      }
    } else if (gap < std::max(120.0, speed * 10.0) && n.type == Maneuver::Arrive) {
      text += ", then your destination is ahead";
    }
  }
  for (size_t at; (at = text.find(" & ")) != std::string::npos;) text.replace(at, 3, " and ");  // as it is said
  return text;
}

NavState Navigator::update(const GpsEstimate& raw) {
  NavState s = step(raw);
  for (const std::string& line : s.say) talkingUntilT_ = std::max(talkingUntilT_, raw.t) + 0.5 + static_cast<double>(line.size()) / 14.0;
  return s;
}

NavState Navigator::step(const GpsEstimate& raw) {
  GpsEstimate est = raw;
  NavState s;
  if (!active_ || !est.valid) return s;
  s.active = true;

  if (firstT_ < 0.0) firstT_ = lastRerouteTry_ = est.t;
  // Before all else, on the route or off it.
  {
    // Known to have slid to one side lately: then it cannot say which of two carriageways the car is on.
    GpsEstimate seen = raw;
    if (std::hypot(biasE_, biasN_) >= 6.0) seen.accuracyM = std::max(seen.accuracyM, 99.0);
    s.wrongWay = wrongWay_.update(core_, seen);
  }
  if (wrongWay_.toSay(est.t)) {
    lastAlertKind_ = Alert::WrongWay;
    s.say.push_back(lastAlert_ = WrongWay::kSaid);
    lastPromptT_ = est.t;
  }
  if (est.speedMps >= 3.0 && !est.coasting) headingT_ = est.t;
  if (!est.coasting && est.accuracyM <= 20.0) {
    if (++goodFixes_ >= 3) settled_ = true;
  } else {
    goodFixes_ = 0;
  }
  // Without GPS for long, the car may be in a queue well behind: wait at the next turn for the signal
  // to come back, rather than read out one turn after another.
  double hold = 1e18;
  if (est.coasting && matcher_->blindS() > cfg_.blindSureS) {
    const double at = matcher_->last().alongM;
    for (size_t k = 1; k < guidance_.steps.size(); ++k) {
      const Step& st = guidance_.steps[k];
      if (st.type == Maneuver::Continue || st.atM <= at) continue;
      hold = std::max(at, st.atM - 10.0);
      break;
    }
  }
  matcher_->holdAt(hold);
  // Less what the GPS has slid to one side by itself.
  if (!est.coasting && (biasE_ != 0.0 || biasN_ != 0.0))
    est.pos = destination(destination(est.pos, 90.0, -biasE_), 0.0, -biasN_);
  RouteMatch m = matcher_->update(est);
  if (m.leftRoute) why_ = m.why;
  else if (m.onRoute) why_ = "";
  // To one side of the route but still going its way: tall buildings and trees do that to GPS. The car has
  // only left if there is another road there for it to be on.
  // A car that has moved over has steered there; a drifting GPS moves over with the car still pointing
  // straight along the road. (The heading comes from Doppler, which walls hardly disturb.)
  if (m.coasting || !m.onRoute) {
    if (!m.leftRoute) steeredM_ = steeredVar_ = 0.0;
    if (m.coasting) beside_ = 45, drivenM_ = 1e9;  // what it did without GPS is not known
  } else if (est.speedMps >= 2.0 && steeredT_ > 0.0) {
    const double dt = std::clamp(est.t - steeredT_, 0.0, 3.0);
    const double course = std::isnan(est.courseDeg) ? est.headingDeg : est.courseDeg;
    // Against the way the road goes about here: in a bend, a few metres early or late is no steering.
    double d = std::remainder(course - line_->bearingAt(m.alongM), 360.0);
    for (const double x : {-20.0, -10.0, 10.0, 20.0}) {
      const double o = std::remainder(course - line_->bearingAt(std::clamp(m.alongM + x, 0.0, line_->lengthM())), 360.0);
      if (d * o <= 0.0 && std::fabs(d - o) < 60.0) d = 0.0;
      else if (std::fabs(o) < std::fabs(d)) d = o;
    }
    if (std::fabs(d) < 100.0) {
      const double keep = std::exp(-dt / 25.0), doubt = est.speedMps * dt * 0.045;  // a receiver's direction is good to 2 or 3 degrees
      steeredM_ = steeredM_ * keep + est.speedMps * dt * std::sin(d * 3.14159265358979 / 180.0);
      steeredVar_ = steeredVar_ * keep * keep + doubt * doubt;
    }
  }
  if (m.onRoute && !m.coasting && est.speedMps >= 2.0 && steeredT_ > 0.0 && m.headingDiffDeg < 25.0) {
    const double dt = std::clamp(est.t - steeredT_, 0.0, 3.0);
    const double way = line_->bearingAt(m.alongM);
    // To the right of the route, and how much of that no steering explains.
    const double right = m.offsetM * std::sin((bearingDeg(m.snapped, est.pos) - way) * 3.14159265358979 / 180.0);
    const double strange = right - steeredM_;
    const double keep = std::exp(-dt / 120.0);
    biasE_ *= keep;
    biasN_ *= keep;
    if (strange * right > 0.0) {
      const double step = std::clamp(0.2 * dt * std::copysign(std::min(std::fabs(strange), std::fabs(right)), right), -3.0 * dt, 3.0 * dt);
      biasE_ += step * std::cos(way * 3.14159265358979 / 180.0);
      biasN_ -= step * std::sin(way * 3.14159265358979 / 180.0);
    }
    const double size = std::hypot(biasE_, biasN_);
    if (size > cfg_.biasMaxM) biasE_ *= cfg_.biasMaxM / size, biasN_ *= cfg_.biasMaxM / size;
  } else if (m.coasting) {
    biasE_ = biasN_ = 0.0;
  }
  steeredT_ = est.t;
  // Put right by a lot, yet as it came it sits squarely on another road going the same way, and goes on doing
  // so: that is a car on that road (a service road beside the main one), not a slide.
  if (m.onRoute && !m.coasting && est.speedMps >= 3.0 && est.accuracyM <= 10.0 && std::hypot(biasE_, biasN_) >= 8.0) {
    RoutingCore::NearRoad q;
    const double beside = distanceM(raw.pos, m.snapped);
    const bool there = beside >= 14.0 && core_.nearestRoad(raw.pos, raw.headingDeg, 25.0, &q) && q.distanceM <= 6.0 &&
                       q.distanceM + 8.0 <= beside && !routeUsesWayNear(q.way, m.alongM);
    other_ = there ? other_ + 1 : std::max(0, other_ - 2);
    if (other_ >= 60) {
      other_ = 0;
      m.onRoute = false;
      m.leftRoute = true;
      m.sameWay = false;
      otherwise_ = true;
      why_ = "on another road for long";
    }
  } else if (est.speedMps >= 3.0) {
    other_ = 0;
  }
  // Nor does it get far off in one go. (After a time without GPS nobody knows what it did.)
  if (m.coasting) jumpedT_ = -1e9;
  else if (offsetWas_ >= 0.0 && m.offsetM - offsetWas_ > est.speedMps * std::clamp(est.t - drivenT_, 0.0, 3.0) + 25.0) jumpedT_ = est.t;
  offsetWas_ = m.coasting ? -1.0 : m.offsetM;
  offsetSlow_ += (m.offsetM < offsetSlow_ ? 1.0 : 0.2) * (m.offsetM - offsetSlow_);
  // Far out a GPS slides there and stays there; a car on another road gets further and further away.
  farS_ = !m.coasting && est.speedMps >= 3.0 && m.offsetM >= cfg_.farM && m.offsetM - offsetSlow_ > 4.0 ? farS_ + 1 : 0;
  const bool leaving = farS_ >= 8;
  // Nor can a car be further from the route than it has driven since it was on it.
  if (m.offsetM < 10.0) drivenM_ = 0.0;
  drivenM_ += est.speedMps * std::clamp(est.t - drivenT_, 0.0, 3.0);
  drivenT_ = est.t;
  if (m.leftRoute && !est.coasting && est.speedMps < 3.0 && m.offsetM < cfg_.besideM && drivenM_ < 1.5 * m.offsetM &&
      std::fabs(steeredM_) < 0.5 * m.offsetM) m = matcher_->stay();
  // A car that has turned off is on some road. If where the GPS puts it is on none going that way, it is
  // more likely the GPS (a corner cut by an error of 30 m looks just like a turn): look for a few fixes more.
  if (otherwise_) {
    otherwise_ = false;  // settled above
  } else if (m.leftRoute && !m.goingBack && !leaving && m.offsetM < (est.accuracyM <= 10.0 && m.headingDiffDeg > 60.0 ? 45.0 : 70.0)) {
    RoutingCore::NearRoad q;
    // Hardly moving: wait until it goes somewhere.
    const bool still = est.speedMps < 2.0;
    // It plainly steered there: no need to look for the road. Unless the route itself goes that way a little
    // before or after: then it may be taking the route's own corner, with the GPS ahead or behind.
    bool corner = false;
    for (double x = -80.0; x <= 130.0 && !corner; x += 10.0)
      corner = bearingDiffDeg(est.headingDeg, line_->bearingAt(std::clamp(m.alongM + x, 0.0, line_->lengthM()))) < 25.0;
    const bool turned = !corner && std::fabs(steeredM_) >= 0.7 * m.offsetM && m.headingDiffDeg > 35.0;
    const bool fits = !still && (turned || (core_.nearestRoad(raw.pos, raw.headingDeg, 35.0, &q) && q.distanceM < std::max(10.0, est.accuracyM) &&
                      q.distanceM + 6.0 <= m.offsetM));
    // At the route's own corner one fix on some road is not enough.
    fitted_ = fits ? fitted_ + 1 : 0;
    // Straight on past the corner, on another road, and much further than a good receiver is ever out: no need to wait.
    const bool wellPast = m.headingDiffDeg > 60.0 && m.offsetM >= std::max(22.0, 4.0 * est.accuracyM) && std::hypot(biasE_, biasN_) < 6.0;
    // The other way along, and not on its line: whatever road that is, it is not the route.
    against180_ = m.headingDiffDeg > 130.0 && est.speedMps >= 3.0 && m.offsetM >= 15.0 ? against180_ + 1 : 0;
    const bool sureOfIt = (fits && (turned || !corner || fitted_ >= 2 || wellPast)) || against180_ >= 3;
    nowhere_ = sureOfIt ? 0 : nowhere_ + 1;
    if (!sureOfIt && nowhere_ < (still ? 30 : corner ? 20 : 8)) m = matcher_->stay();
  } else if (m.offsetM < 10.0) {
    nowhere_ = fitted_ = against180_ = 0;
  }
  // Once the GPS has been put right by a good deal, a little apparent steering is no proof (bends met early or late).
  const bool slid = std::hypot(biasE_, biasN_) >= 12.0;
  // Nor is it one where the receiver gives no direction of its own: what is worked out from its places turns whenever they wander.
  // To the side that it is on: to the right is more than 0.
  const double aside = m.offsetM * std::sin((bearingDeg(m.snapped, est.pos) - line_->bearingAt(m.alongM)) * 3.14159265358979 / 180.0);
  const bool plainly = !slid && !std::isnan(raw.courseDeg) && std::fabs(steeredM_) >= 0.35 * m.offsetM && steeredM_ * aside > 0.0 &&
                       std::fabs(steeredM_) >= 2.0 * std::sqrt(steeredVar_);  // more than the wobble of the direction adds up to at this speed
  const bool steered = plainly || beside_ >= (std::isnan(raw.courseDeg) ? 20 : 45);
  if (m.leftRoute && m.sameWay && m.offsetM < cfg_.besideM) {
    RoutingCore::NearRoad q;
    const bool other = steered && core_.nearestRoad(est.pos, est.headingDeg, 30.0, &q) &&
                       q.distanceM < std::max(8.0, est.accuracyM) && q.distanceM + 8.0 <= m.offsetM && !routeUsesWayNear(q.way, m.alongM);
    if (!other && !leaving) m = matcher_->stay();
  }
  // Far to one side all at once, further than it can have driven, and still going the route's way: no car does that, a GPS does. Not for ever.
  if (m.leftRoute && m.sameWay && m.offsetM >= cfg_.besideM && est.t - jumpedT_ <= 30.0) m = matcher_->stay();
  // With the road network: a few metres off the route but right on another road
  // going the same way (a slip road running alongside) means the car is on that road.
  if (m.onRoute && !m.coasting && est.speedMps >= 5.0 && m.offsetM >= std::max(14.0, 2.0 * est.accuracyM)) {
    RoutingCore::NearRoad q;
    const bool other = core_.nearestRoad(est.pos, est.headingDeg, 30.0, &q) && q.distanceM <= 5.0 &&
                       q.distanceM + 8.0 <= m.offsetM && !routeUsesWayNear(q.way, m.alongM);
    beside_ = other ? beside_ + 1 : 0;
    otherRoad_ = other && steered ? otherRoad_ + 1 : 0;
  } else {
    otherRoad_ = 0;
    if (m.offsetM < 10.0) beside_ = 0;
  }
  // Known to have steered there, a few fixes do. After a time without GPS only its places speak, and those are off for many seconds on end.
  if (otherRoad_ >= (plainly ? 4 : 12)) {
    otherRoad_ = 0;
    m.onRoute = false;
    m.leftRoute = true;
    why_ = "on another road";
  }
  // All the roads around weighed against each other (road_tracker.hpp).
  const RoadTracker::Verdict which = tracker_.update(raw, m.alongM);
  // A car leaves a road by steering off it, and that shows in its direction, which walls and trees hardly disturb.
  bool wentThere = std::fabs(steeredM_) >= 0.85 * std::min(which.apartM, 60.0);
  // Nothing to go by: the receiver gives no direction of its own (what is worked out from its places lags in a corner), or it is known to
  // have slid off already.
  const bool blunt = std::isnan(raw.courseDeg) || std::hypot(biasE_, biasN_) >= 8.0 || est.t - firstT_ < 30.0;
  if (which.left && !wentThere && raw.speedMps >= 4.0) {
    // Or goes a way that the route goes nowhere near here (its own corner may be met a little early or late).
    const double course = std::isnan(raw.courseDeg) ? raw.headingDeg : raw.courseDeg;
    wentThere = true;
    for (double x = -60.0; x <= 60.0 && wentThere; x += 10.0)
      wentThere = bearingDiffDeg(course, line_->bearingAt(std::clamp(m.alongM + x, 0.0, line_->lengthM()))) > 30.0;
  }
  // Two roads that part at a small angle, as at an exit off a motorway: the roads weighed against each other say which one it is long before
  // the car is far from the route. A GPS that slides takes the place with it but not the direction, so some steering to that side is enough
  // to believe it, also where the slide that was put right is in truth this very parting.
  bool parted = false;
  if (which.odds > (raw.speedMps >= 15.0 ? 3.0 : 6.0) && which.apartM >= 8.0 && which.apartM < 200.0 && m.onRoute && !m.coasting && joined_ &&
      !std::isnan(raw.courseDeg) && raw.speedMps >= 8.0 && raw.accuracyM <= 10.0 && est.t - firstT_ >= 30.0) {
    const double way = line_->bearingAt(m.alongM);
    const double to = std::sin((bearingDeg(m.snapped, which.place) - way) * 3.14159265358979 / 180.0) < 0.0 ? -1.0 : 1.0;
    parted = steeredM_ * to >= std::max(0.45 * std::min(which.apartM, 60.0), 1.7 * std::sqrt(steeredVar_));
  }
  parted_ = parted ? parted_ + 1 : 0;
  // More likely on the other of the two than on ours, though not sure yet: nothing that is only true of ours is told as a fact, or a driver
  // who stays on the motorway is warned of the slip road's 30.
  forkDoubt_ = m.onRoute && !m.coasting && which.odds > 0.0 && which.apartM >= 5.0 && which.apartM < 200.0;
  const bool fork = parted_ >= 2;
  if ((which.left && wentThere && !blunt && m.onRoute && !m.coasting && joined_) || fork) {
    parted_ = 0;
    m.onRoute = false;
    m.leftRoute = true;
    why_ = "another road fits";
  }
  // Joined: on the route and going its way for a few fixes in a row.
  const bool goingItsWay = m.onRoute && !m.coasting && m.offsetM < 15.0 && (est.speedMps < 3.0 || m.headingDiffDeg < 45.0);
  onIt_ = goingItsWay ? onIt_ + 1 : 0;
  if (onIt_ >= 3) {
    joined_ = true;
    misses_ = 0;
  }
  // Told to turn round: a little further on is where it is done, and no reason to plan again. Not for long.
  const bool turning = turnChosen_ && turnRound_ && est.t - turnAskedT_ < 20.0 && distanceM(est.pos, route_.points.front()) < 80.0;
  if (!m.onRoute && !arrived_ && !turning) {
    s.offRoute = true;
    // Plan again at once if the car had joined this route and then left it. If it
    // never joined (it is on a road the map does not route, a car park, a track),
    // wait, longer each time, instead of planning every second.
    const double wait = std::min(cfg_.rerouteMaxWaitS, cfg_.rerouteRetryS * std::pow(2.0, std::max(0, misses_ - 1)));
    // The receiver has only just started and does not know yet: wait for it.
    const bool settling = !settled_ && est.t - firstT_ < 60.0;
    // New route after new route helps nobody: the car is somewhere the map does not know, or the driver has
    // a way of their own. After three in a minute, take longer over each.
    std::erase_if(rerouteT_, [&](double x) { return x < est.t - 60.0; });
    const bool enough = rerouteT_.size() >= 3 && est.t - lastRerouteTry_ < (rerouteT_.size() >= 4 ? 20.0 : 10.0);
    const bool due = !cfg_.autoReroute || settling || enough ? false : (m.leftRoute && joined_) || (est.t - lastRerouteTry_ >= wait);
    if (due) {
      if (!joined_) ++misses_;
      joined_ = false;
      onIt_ = 0;
      lastRerouteTry_ = est.t;
      // Slowing down does not turn the car: the direction it had still holds.
      const double heading = est.speedMps >= 3.0 || est.t - headingT_ < 60.0 ? est.headingDeg : std::nan("");
      biasE_ = biasN_ = 0.0;
      est = raw;
      // The GPS may be nearer to the old road than to the one the car is on.
      if (which.left || fork) est.pos = which.place;
      // Asked once: a driver who goes on is not told again at the next corner.
      const bool mayTurn = est.t - turnAskedT_ > 180.0 && est.speedMps >= 3.0;
      turnChosen_ = false;
      if (plan(est.pos, heading, nullptr, 60'000, est.speedMps, mayTurn)) {
        rerouteT_.push_back(est.t);
        // Chosen, not forced: the car's direction was sure enough to choose by, so say it at once.
        turnRoundT_ = turnChosen_ ? est.t - 5.0 : est.t;
        if (turnRound_) turnAskedT_ = est.t;
        ++reroutes_;
        s.rerouted = true;
        s.why = m.leftRoute && *why_ ? why_ : "not on it yet";
        s.offRoute = false;
        m = matcher_->update(est);
        // The next prompt may come at once, but not on top of the last one.
        lastPromptT_ += 1.5 - cfg_.minPromptGapS;
      }
    }
  }
  // A school street ahead that will be shut by the time the car gets there after all: another way, in good time.
  if (!route_.timed.empty() && m.onRoute && !m.coasting && !s.offRoute && !arrived_ && est.t - timedLookT_ >= 20.0) {
    timedLookT_ = est.t;
    if (shutAhead(m.alongM) && plan(est.pos, est.speedMps >= 3.0 ? est.headingDeg : std::nan(""), nullptr, 60'000, est.speedMps)) {
      ++reroutes_;
      s.rerouted = true;
      m = matcher_->update(est);
    }
  }
  // Against a route it has not joined: there was no way on, or it set off the wrong way.
  if (m.onRoute && !m.coasting && est.speedMps >= 2.0) {
    const double against = bearingDiffDeg(est.headingDeg, line_->bearingAt(m.alongM));
    against_ = (!joined_ || turnRound_) && against > 130.0 && m.offsetM < 20.0 ? against_ + 1 : 0;
    if (against_ >= 3 && !turnRound_) turnRound_ = true, turnRoundT_ = est.t - 4.0;
    if (against < 60.0) turnRound_ = false;
  }
  // (The direction lags in the turn that brought it here: be sure first.)
  s.turnRound = turnRound_ && !s.offRoute && !arrived_ && (against_ >= 2 || est.t - turnRoundT_ >= 4.0);
  s.match = m;
  // A difference counts once the car has gone along it: from before its middle to past its end.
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

  // The next step: the first not yet passed. A roundabout stays current until it is left.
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
  const bool newStep = s.stepIndex != stepNow_;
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

  // A junction on the way to that step where some lanes leave the road. Not once the step's own lanes matter more.
  s.laneRangeM = laneRangeM(s.road, s.road.speedLimitMph, est.speedMps, cfg_.more);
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

  if (est.speedMps > 1.0 || stoppedT_ < 0.0) stoppedT_ = est.t;
  const double stoppedFor = est.t - stoppedT_;
  // Standing by where it is, not by speed: some receivers give none, and then the position's wander looks like motion.
  if (anchorT_ < 0.0 || distanceM(est.pos, anchor_) > std::max(20.0, 2.0 * est.accuracyM)) anchor_ = est.pos, anchorT_ = est.t;
  const double standingFor = std::max(stoppedFor, est.t - anchorT_);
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
      return s;
    }
  }

  // Arrived: at the end of the route, or at the place asked for by another way in.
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
  if (arriveNow && est.speedMps > 2.0 && est.t - lastPromptT_ < cfg_.minPromptGapS) return s;
  if (arriveNow) {
    arrived_ = true;
    s.arrived = true;
    s.say.push_back(steps.back().text);
    lastPromptT_ = est.t;
    return s;
  }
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
  return s;
}

// An exit just before the one to take: people leave at the first they see once they have been told of an exit.
void Navigator::goPast(const GpsEstimate& est, NavState& s) {
  if (s.stepIndex < 0 || !s.say.empty() || est.coasting || est.speedMps < 8.0) return;
  const Step& st = guidance_.steps[static_cast<size_t>(s.stepIndex)];
  if (st.type != Maneuver::ExitLeft || !quiet(est.t) || est.t - notBeforeT_ < 15.0) return;
  for (size_t k = 0; k < st.openings.size(); ++k) {
    const double to = st.openings[k].atM - nowM_;
    if (to < est.speedMps * 3.0) continue;
    // Only the last of them: "the next one" is then ours.
    if (k + 1 != st.openings.size() || to > est.speedMps * 12.0 || std::fabs(st.openings[k].atM - wentPastAtM_) < 1.0) return;
    wentPastAtM_ = st.openings[k].atM;
    s.say.push_back("Go past this exit, then take the next one" + (st.junction.empty() ? std::string() : ", junction " + st.junction));
    lastPromptT_ = est.t + 1.0;  // three seconds of words
    return;
  }
}

// The left lane leaves the road at a junction that is otherwise nothing to do: said once, 8 to 15 s ahead.
void Navigator::passes(const GpsEstimate& est, NavState& s) {
  if (s.passIndex < 0 || !s.say.empty() || est.coasting) return;
  const LanePass& p = guidance_.passes[static_cast<size_t>(s.passIndex)];
  const double v = std::max(est.speedMps, 5.0);
  if (!p.say || std::fabs(p.atM - passSaidAtM_) < 1.0 || s.toPassM > (s.road.motorway ? 1000.0 : std::clamp(v * 15.0, 150.0, 500.0)) || s.toPassM < v * 5.0) return;
  // The turn itself is about to be said, or anything was a moment ago.
  if (!quiet(est.t) || (s.stepIndex >= 0 && s.toStepM < v * 14.0)) return;
  // Only the lanes that go on, not the one for the turn after: that comes with the turn.
  LaneHint any = p.stages.empty() ? p.lanes : p.stages[static_cast<size_t>(std::max(0, s.laneStage))].lanes;
  any.best.clear();
  const std::string advice = laneAdvice(any);
  if (advice.empty()) return;  // any lane will do so far
  passSaidAtM_ = p.atM;
  s.say.push_back("In " + spokenDistance(s.toPassM) + ", " + lowerFirst(advice) + (p.road.empty() ? " to go straight on" : " to stay on " + p.road));
  lastPromptT_ = est.t;
}

// A speed camera on the route: warned once, about 20 s ahead (150 to 650 m), and only
// when the prompt gap allows. A camera that is passed without a warning is marked done.
void Navigator::cameras(const GpsEstimate& est, NavState& s, double alongM) {
  if (!cfg_.warnCameras) return;
  const auto& cams = guidance_.camerasAtM;  // along the route, in order
  if (cameraSaid_.size() != cams.size()) cameraSaid_.assign(cams.size(), 0);
  const double reach = std::clamp(std::max(est.speedMps, 8.0) * (20.0 * cfg_.more + cfg_.speechLeadS), 150.0, 650.0 * std::max(1.0, cfg_.more));
  for (size_t i = 0; i < cams.size(); ++i) {
    if (cameraSaid_[i]) continue;
    const double d = cams[i] - alongM;
    if (d < 0.0) {
      cameraSaid_[i] = 1;
      continue;
    }
    if (d > reach) return;  // the rest are further on
    // After the line that is being said, unless the camera is close by then.
    if (est.t - lastPromptT_ < cfg_.minPromptGapS || (!quiet(est.t) && d > est.speedMps * 6.0)) return;
    cameraSaid_[i] = 1;
    // Others a few yards further on (one for each direction, or each side of the junction) are the same warning.
    for (size_t j = i + 1; j < cams.size() && cams[j] - cams[i] < 250.0; ++j) cameraSaid_[j] = 1;
    const auto& zones = guidance_.averageFromM;
    const bool average = std::any_of(zones.begin(), zones.end(), [&](double z) { return std::fabs(z - cams[i]) < 60.0; });
    lastAlertKind_ = Alert::Camera;
    s.say.push_back(lastAlert_ = average ? "Average speed cameras ahead" : "Speed camera ahead");
    lastPromptT_ = est.t;
    return;
  }
}

// A bend that is too tight for how fast the car is going, told in time to slow down gently. At a speed that suits it there is
// nothing to say, so a driver who knows the road hears nothing. It gives way to turns and to every other warning.
void Navigator::bends(const GpsEstimate& est, NavState& s, double alongM) {
  if (est.coasting || s.offRoute || s.turnRound || !s.match.onRoute) return;
  const double v = est.speedMps;
  for (const Bend& b : guidance_.bends) {
    const double d = b.atM - alongM;
    if (b.endM < alongM) continue;
    if (d > 400.0) return;
    if (b.kind == Bend::Moderate || v < 11.0) continue;  // (under 25 mph nothing needs saying)
    const double easy = b.easyMps();
    const bool shown = bendSaidAtM_ == b.atM;
    if (v < easy * (shown ? 1.0 : 1.25)) continue;
    // Four seconds to take it in, then braking as gently as for lights.
    if (!shown && d > v * 4.0 + (v * v - easy * easy) / (2 * 1.5)) return;
    if (s.stepIndex >= 0 && s.toStepM < std::max(d, 0.0)) return;  // the turn before it slows the car down
    s.bendKind = b.kind;
    s.bendRight = b.right();
    s.bendInM = std::max(0.0, d);
    if (shown) return;
    bendSaidAtM_ = b.atM;
    if (b.kind != Bend::Hairpin || !cfg_.sayBends || cfg_.brief || !s.say.empty() || est.t - lastPromptT_ < cfg_.minPromptGapS) return;
    if (d < v * 2.0 || (s.stepIndex >= 0 && s.toStepM < v * 12.0)) return;
    lastAlertKind_ = Alert::Bend;
    s.say.push_back(lastAlert_ = b.right() ? "Very sharp bend to the right" : "Very sharp bend to the left");
    lastPromptT_ = est.t;
    return;
  }
}

// Live trouble ahead: on the screen from 2 miles away on a fast road (1 mile elsewhere), and
// said once. It gives way to turns: nothing is said just before a junction or on top of another prompt.
void Navigator::trouble(const GpsEstimate& est, NavState& s, double alongM) {
  const bool fast = s.road.motorway || s.speedLimitMph >= 50;
  const double reach = (fast ? 2.0 : 1.0) * kMetresPerMile;
  for (const RouteIncident& i : incidents_) {
    const double d = i.fromM - alongM;
    if (d < 0.0) continue;  // in it, or past it
    if (d > reach) return;
    s.incident = i;
    s.incidentInM = d;
    const bool told = std::any_of(incidentsSaid_.begin(), incidentsSaid_.end(), [&](const RouteIncident& o) {
      return o.kind == i.kind && std::fabs(o.fromM - i.fromM) < 1500.0;  // the back of a queue moves
    });
    const double v = std::max(est.speedMps, 8.0);
    if (told || !s.say.empty() || !quiet(est.t - 1.0)) return;
    // Too close to be any use, or a turn is coming up first.
    if (d < v * 4.0 || (s.stepIndex >= 0 && guidance_.steps[s.stepIndex].type != Maneuver::Arrive && s.toStepM < v * 12.0)) return;
    incidentsSaid_.push_back(i);
    lastAlertKind_ = i.kind == IncidentKind::Closed ? Alert::Closed : Alert::Trouble;
    s.say.push_back(lastAlert_ = incidentSpoken(i, d));
    lastPromptT_ = est.t;
    return;
  }
}

// A lower speed limit 10 to 200 m ahead: announced once, with the prompt gap.
void Navigator::limits(const GpsEstimate& est, NavState& s, double alongM) {
  // Voice only the drops from 40 mph or more (fast to slow). Urban steps (30 to 20) stay on the screen.
  if (cfg_.brief) return;
  if (s.lowerLimitMph <= 0 || s.speedLimitMph < 40 || s.lowerLimitInM < 10.0) return;
  // A junction close before the change gets its own prompt first.
  // (Where the change comes first, and there is time to say both, it does not wait: it would be too late to slow gently.)
  const double v = std::max(est.speedMps, 5.0), callM = s.stepIndex >= 0 ? finalCallM(guidance_.steps[s.stepIndex], guidance_.steps[s.stepIndex].text, v, fastRoad(s.road) || v > 22.0, cfg_.speechLeadS + cfg_.soundS, cfg_.more) : 0.0;
  if (s.stepIndex >= 0 && guidance_.steps[s.stepIndex].type != Maneuver::Arrive && s.toStepM < s.lowerLimitInM + 50.0 &&
      (s.toStepM < s.lowerLimitInM || s.toStepM - callM < v * 4.0))
    return;
  double changeAt = alongM + s.lowerLimitInM;
  if (std::fabs(changeAt - limitWarnedAtM_) < 1.0) return;  // this change is already announced
  // Two signs close together (70, then 60, then 40): there is only time for one line, so it is the limit to be down to.
  int lower = s.lowerLimitMph;
  for (size_t i = static_cast<size_t>(pieceAt(alongM)) + 1; i < guidance_.pieces.size(); ++i) {
    const double at = guidance_.pointAtM[i];
    if (at < changeAt + 1.0) continue;
    const int next = guidance_.pieces[i].speedLimitMph;
    if (at > changeAt + v * 5.0 || next > lower || next <= 0) break;
    if (next < lower) lower = next, changeAt = at;
  }
  if (std::fabs(changeAt - limitWarnedAtM_) < 1.0) return;
  // Not on top of a long line that is still being spoken.
  const double talking = lastSpokenT_ == lastPromptT_ ? 2.5 + static_cast<double>(lastSpoken_.size()) / 14.0 : 0.0;  // and a breath after it
  if (est.t - lastPromptT_ < std::max(cfg_.minPromptGapS, talking)) return;
  limitWarnedAtM_ = changeAt;
  lastAlertKind_ = Alert::LowerLimit;
  s.say.push_back(lastAlert_ = "Speed limit " + std::to_string(lower) + " miles per hour ahead");
  lastPromptT_ = est.t;
}

void Navigator::prompts(const GpsEstimate& est, NavState& s) {
  const auto& steps = guidance_.steps;
  // A long way to go on this road: say so once after the last turn, so that silence is no worry.
  if (s.stepIndex != longStep_) longStep_ = s.stepIndex, longSaid_ = false;
  const bool known = s.stepIndex >= 0 && known_.count(turnKey(s.stepIndex)) > 0;
  if (!cfg_.brief && !known && !longSaid_ && departSaid_ && s.stepIndex >= 1 && s.toStepM > 5.0 * kMetresPerMile && est.speedMps > 8.0 && !est.coasting &&
      est.t - lastPromptT_ > 8.0 && s.match.alongM - std::max(steps[s.stepIndex - 1].atM, steps[s.stepIndex - 1].leaveAtM) > 150.0) {
    longSaid_ = true;
    const std::string road = !s.road.ref.empty() ? "the " + s.road.ref : s.road.name;
    s.say.push_back("Continue" + (road.empty() ? std::string() : " on " + road) + " for " + spokenDistance(s.toStepM));
    lastPromptT_ = est.t;
    return;
  }
  if (!departSaid_) {
    departSaid_ = true;
    // Say the start only if the first instruction is a while away.
    if (s.stepIndex < 0 || s.toStepM > 400.0) {
      s.say.push_back(steps.front().text);
      lastPromptT_ = est.t;
    } else if (s.stepIndex >= 1 && s.toStepM <= 50.0 && steps[s.stepIndex].type != Maneuver::Arrive) {
      // The first real manoeuvre is at the start (a route that begins at a junction):
      // say that, not "Head ...", and do not repeat it at the junction.
      said_[s.stepIndex] |= kFar | kHalf | kPrepare | kAct;
      s.say.push_back(lastSpoken_ = spoken(s.stepIndex, true, std::max(est.speedMps, 5.0)));
      lastSpokenStep_ = s.stepIndex, lastSpokenAtM_ = steps[s.stepIndex].atM, lastSpokenAct_ = false;
      lastSpokenPlace_ = route_.points[static_cast<size_t>(steps[s.stepIndex].point)];
      lastSpokenT_ = lastPromptT_ = est.t;
    }
  }
  // A new route made while the car waits at the very corner where it begins: its first turn is at the bonnet, and by the
  // GPS maybe behind it. Say it all the same.
  if (reroutes_ > 0 && est.t - lastRerouteTry_ < 4.0 && est.speedMps < 3.0 && steps.size() > 2 && steps[1].atM <= 12.0 && steps[1].type != Maneuver::Continue &&
      s.match.alongM < steps[1].atM + 8.0 && !(said_[1] & kAct) && est.t - lastPromptT_ >= 1.5) {
    said_[1] |= kFar | kHalf | kPrepare | kAct;
    lastSpoken_ = spoken(1, true, 5.0);
    lastSpokenStep_ = 1;
    lastSpokenAtM_ = steps[1].atM;
    lastSpokenT_ = lastPromptT_ = est.t;
    s.say.push_back(lastSpoken_);
    return;
  }
  if (s.stepIndex < 0) return;
  const int k = s.stepIndex;
  const Step& st = steps[k];
  const double d = s.toStepM;
  // A straight-on or "Stay on" step with the same wording as the last one said, a short
  // way back: the driver is still on that road and has heard it. Do not say it again.
  if (st.type == Maneuver::Continue && d > 5.0 && st.text == lastSpoken_ && st.atM - lastSpokenAtM_ < 400.0) {
    said_[k] |= kFar | kHalf | kPrepare | kAct;
    // But not the step that comes straight after it: that would have been said along with this one.
    if (k + 1 < static_cast<int>(steps.size()) && steps[k + 1].type != Maneuver::Arrive && !(said_[k + 1] & kAct) &&
        steps[k + 1].atM - st.atM <= 40.0) {
      const double to = steps[k + 1].atM - s.match.alongM, v = std::max(est.speedMps, 5.0);
      if (to <= std::clamp(v * 7.0, 40.0, 300.0) && est.t - lastPromptT_ >= (to <= v * 2.0 ? 1.5 : cfg_.minPromptGapS)) {
        said_[k + 1] |= kFar | kHalf | kPrepare | kAct;
        lastSpoken_ = spoken(k + 1, true, v);
        lastSpokenStep_ = k + 1;
        lastSpokenAtM_ = steps[k + 1].atM;
        lastPromptT_ = est.t;
        s.say.push_back(lastSpoken_);
      }
    }
    return;
  }
  // Ways out behind the car for certain, and those it may have passed already: a receiver puts it some metres ahead or back, and "the next exit"
  // a moment too soon is the wrong one.
  const auto exitsBehind = [&](double by) { return static_cast<int>(std::count_if(st.roundaboutExitsAtM.begin(), st.roundaboutExitsAtM.end(), [&](double at) { return at < st.leaveAtM - 1.0 && s.match.alongM > at + by; })); };
  const double unsureM = std::clamp(4.0 + 1.0 * est.accuracyM, 7.0, 25.0);
  // On a roundabout, past the last way out before ours: this is the one. With the lanes to leave by where they are known and the car may be in
  // another; a lane that was right from the way in needs no word. A small roundabout is over before it could be said.
  if (st.type == Maneuver::Roundabout && d <= 0.0 && st.roundaboutExit >= 2 && exitsBehind(unsureM) == st.roundaboutExit - 1 && !(said_[k] & kNow) && !est.coasting && !known) {
    const double left = st.leaveAtM - s.match.alongM - 0.7 * unsureM, pace = std::max(est.speedMps, 4.0);  // it may be that much further on
    const bool move = st.ring.leaveKnown && !st.ring.known;
    std::string now = "Take the next exit";
    if (move)
      if (const std::string lanes = laneAdvice(st.ring.leaveLanes); !lanes.empty()) now = lanes + " to take the next exit";
    if (left < pace * (cfg_.speechLeadS + sayingS(now) + 1.0) && move) now = "Take the next exit";
    if (st.leaveAtM - st.atM >= 90.0 && !cfg_.brief && est.t >= talkingUntilT_ + 1.0 && left >= pace * (cfg_.speechLeadS + sayingS(now) + 1.0)) {
      said_[k] |= kNow | kAct | kPrepare | kHalf | kFar;
      lastSpoken_ = now, lastSpokenAct_ = false, lastSpokenStep_ = k;
      lastSpokenT_ = lastPromptT_ = est.t;
      s.say.push_back(now);
      return;
    }
  }
  // Held at the lights for a while after the last call: by the time they change it is half forgotten, and at a roundabout it is a number.
  // Said once more as the car sets off, twice at most for one turn.
  if (againStep_ != k) againStep_ = k, agains_ = 0;
  if (est.speedMps < 1.0) stoodS_ += std::clamp(est.t - promptsT_, 0.0, 3.0);
  promptsT_ = est.t;
  if (est.speedMps > 2.0 && stoodS_ > 0.0) {
    const double stood = stoodS_;
    stoodS_ = 0.0;
    const bool ring = st.type == Maneuver::Roundabout && st.roundaboutExit > 0;
    if (stood >= 12.0 && !cfg_.brief && !est.coasting && agains_ < 2 && (said_[k] & (kAct | kPrepare)) && k == lastSpokenStep_ && est.t - lastSpokenT_ > 15.0 && quiet(est.t) &&
        st.type != Maneuver::Arrive && st.type != Maneuver::Continue && st.type != Maneuver::Join && (d <= 250.0 || ring) && (ring || d >= 12.0)) {
      std::string again;
      if (d > 5.0) again = spoken(k, false, std::max(est.speedMps, 5.0));
      else if (st.leaveAtM - s.match.alongM > std::max(est.speedMps, 4.0) * (cfg_.speechLeadS + 3.0) + unsureM) {
        // Counted from here only where it is sure which are behind; else by its road, which is right from anywhere.
        const int behind = exitsBehind(unsureM), left = st.roundaboutExit - behind;
        const std::string onto = st.text.find(" onto ") == std::string::npos ? "" : st.text.substr(st.text.find(" onto "));
        if (behind != exitsBehind(-unsureM)) again = onto.empty() ? "" : "Take the exit" + onto;
        else again = left == 1 ? "Take the next exit" : left > 1 ? "Take the " + ordinal(left) + " exit from here" : "";
        if (left == 1 && !again.empty()) said_[k] |= kNow;
      }
      if (!again.empty()) {
        ++agains_;
        if (d <= 100.0) said_[k] |= kFar | kHalf | kPrepare | kAct;
        lastSpoken_ = again;
        lastSpokenAct_ = false;
        lastSpokenT_ = lastPromptT_ = est.t;
        s.say.push_back(again);
        return;
      }
    }
  }
  // On a roundabout whose instruction was never heard (a late GPS fix, prompts
  // close together): say the exit while there is still time.
  if (d <= 5.0 && st.type == Maneuver::Roundabout && !(said_[k] & kAct) && st.roundaboutExit > 0 &&
      s.roundaboutExitsPassed < st.roundaboutExit && est.t - lastPromptT_ >= 1.5) {
    said_[k] |= kFar | kHalf | kPrepare | kAct;
    s.say.push_back("Take the " + ordinal(st.roundaboutExit) + " exit");
    lastPromptT_ = est.t;
    return;
  }
  // At or past the junction: too late to speak. Unless the car waits at it with a route only just made.
  if (d <= 5.0 && st.type != Maneuver::Arrive && !(d > 0.5 && est.speedMps < 2.0 && !(said_[k] & kAct) && reroutes_ > 0 && est.t - lastRerouteTry_ < 8.0)) return;
  const double v = std::max(est.speedMps, 5.0);
  const bool fast = fastRoad(s.road) || est.speedMps > 22.0;
  int& said = said_[k];
  // Not while the screen shows the lanes of a junction before this one: they are said once that is behind.
  std::string lanes = !est.coasting && d <= s.laneRangeM && s.passIndex < 0 && s.laneStage >= 0
                                ? laneAdvice(k != s.stepIndex || st.stages.empty() ? st.lanes : st.stages[static_cast<size_t>(s.laneStage)].lanes) : "";
  // The lane that leads all the way to the way out, as the paint is at every one that is passed.
  if (!lanes.empty() && st.ring.known && st.roundaboutExit >= 2) lanes += " and stay in lane";
  const bool gapOk = quiet(est.t);
  const bool unsure = st.type != Maneuver::Arrive && est.coasting && matcher_->blindS() > cfg_.blindSayS;
  // In town, once more at the corner itself, where one street follows another: "Turn left". Only when the call before it
  // has been said to its end, and that was for this turn.
  const auto wayOffBefore = [&] {  // another street first: "turn left" would mean that one
    for (const auto& [i, exits] : route_.exits) {
      const double m = i >= 0 && i < static_cast<int>(guidance_.pointAtM.size()) ? guidance_.pointAtM[static_cast<size_t>(i)] : -1.0;
      if (!exits.empty() && m > s.match.alongM - 8.0 && m < st.atM - 3.0) return true;  // (or only just passed)
    }
    return false;
  };
  // Another turn straight after: two short calls on top of each other would be muddled.
  const bool alone = static_cast<size_t>(k) + 1 >= steps.size() || steps[k + 1].type == Maneuver::Arrive || steps[k + 1].atM - st.atM > 80.0;
  if (!cfg_.brief && !known && alone && (said & kAct) && !(said & kNow) && k == lastSpokenStep_ && shortTurn(st.type) && !est.coasting && !fast && s.speedLimitMph <= 40 &&
      est.speedMps > 2.0 && d >= 12.0 && d <= cfg_.remindM + v * 0.7 && !wayOffBefore()) {
    // (Too soon after the last words: in a moment, while there is still room.)
    if (est.t - lastPromptT_ >= std::max(4.0, 1.0 + static_cast<double>(lastSpoken_.size()) / 14.0)) {
      said |= kNow;
      lastSpokenAct_ = false;  // a reminder has no sound before it
      s.say.push_back(shortTurn(st.type));
      lastPromptT_ = est.t;
    }
    return;
  }
  auto speak = [&](int level, std::string text) {
    lastSpokenAct_ = false;
    // No GPS for a while: where the car is, is a guess. Say what comes next, not that it is here.
    if (unsure) text = "No GPS signal. Next, " + lowerFirst(spoken(k, true, std::max(est.speedMps, 5.0)));
    if (unsure) level = kAct;
    const int before = said;
    said |= level;
    // Saying an earlier level would now be stale: count them as said.
    if (level >= kPrepare) said |= kFar | kHalf;
    if (level == kAct) said |= kPrepare;
    // The same instruction just said (a junction split into two steps): do not repeat it.
    if (level == kAct && k == lastSpokenStep_ + 1 && k >= 1 &&
        steps[k].atM - std::max(steps[k - 1].atM, steps[k - 1].leaveAtM) <= 30.0) {
      // The same instruction just said, or said as the "then" part of the last prompt
      // ("Turn right, then take the sharp left" and then "Take the sharp left" a second later).
      if (text == lastSpoken_) return;
      const size_t then = lastSpoken_.rfind(", then ");
      if (then != std::string::npos) {
        const std::string tail = lastSpoken_.substr(then + 7), now = withoutNumber(text);
        if (tail.size() == now.size() &&
            std::equal(tail.begin(), tail.end(), now.begin(),
                       [](char a, char b) { return std::tolower((unsigned char)a) == std::tolower((unsigned char)b); })) {
          // Heard a moment ago. In a queue that moment gets long: then it is said again before the turn.
          if (est.t - lastSpokenT_ < 10.0 && d > est.speedMps * 3.0) said = before;
          if (est.t - lastSpokenT_ < 10.0) return;
        } else if (const size_t more = text.find(", then "); more != std::string::npos && est.t - lastSpokenT_ < 10.0) {
          // Heard a moment ago, and now there is another turn behind it: only that one is new.
          const std::string first = withoutNumber(text.substr(0, more));
          if (tail.size() == first.size() && std::equal(tail.begin(), tail.end(), first.begin(), [](char a, char b) { return std::tolower((unsigned char)a) == std::tolower((unsigned char)b); }))
            text = "Then " + text.substr(more + 7);
        }
      }
    }
    // A new route that starts with the turn just announced: the driver has heard it.
    const LatLon place = route_.points[static_cast<size_t>(steps[k].point)];
    if (level == kAct && text == lastSpoken_ && est.t - lastSpokenT_ < 20.0 && distanceM(place, lastSpokenPlace_) < 40.0) return;
    lastSpokenT_ = est.t;
    if (text.find(", not the one before it") != std::string::npos) notBeforeT_ = est.t;
    lastSpokenPlace_ = place;
    s.say.push_back(text);
    lastSpoken_ = text;
    lastSpokenStep_ = k;
    lastSpokenAtM_ = steps[k].atM;
    lastSpokenAct_ = level == kAct && !unsure;
    lastPromptT_ = est.t;
  };

  if (st.type == Maneuver::Arrive) {
    const double prepare = std::clamp(v * 25.0, 150.0, 800.0);
    if (!(said & kPrepare) && d <= prepare && d >= 60.0 && gapOk) {
      const std::string side = st.destinationSideKnown ? (st.destinationOnLeft ? " on the left" : " on the right") : "";
      speak(kPrepare, "In " + spokenDistance(d) + ", your destination is" + (side.empty() ? " ahead" : side));
    }
    return;
  }

  // The last call: its last word is out with room to brake gently, or to change lanes, at the pace of the car and the road.
  const double lateS = cfg_.speechLeadS + cfg_.soundS;  // a car that plays the voice late, and the sound before it
  const double callV = std::max({v, 7.0, 0.55 * s.speedLimitMph * 0.44704});
  std::string call = spoken(k, true, v);
  // (With the lanes, when they have not been said: more words take longer.)
  const bool lanesToo = !lanes.empty() && !(said & kLanes) && call == spoken(k, false, v);
  double act = finalCallM(st, lanesToo ? withLanes(call, lanes) : call, callV, fast, lateS, cfg_.more);
  const double sayS = std::min(9.0, 3.0 + static_cast<double>(call.size()) / kLettersPerS);
  // Another road to the same side comes first: "turn left" now would mean that one. (Lights or a landmark at the turn tell it apart.)
  if (const Before b = roadsBefore(st, nowM_); b.count > 0 && !unsure && st.countable && st.type != Maneuver::ExitLeft && call.rfind("At the ", 0) != 0 && call.rfind("After ", 0) != 0) {
    const std::string side = st.type == Maneuver::Left || st.type == Maneuver::SharpLeft || st.type == Maneuver::SlightLeft ? "left" : "right";
    const std::string past = b.count == 2 ? "Go past the next two " + side + "s, then " : "Go past the next " + side + ", then ";
    const PastCall what = pastCall(b, d, finalCallM(st, past + call, callV, fast, lateS, cfg_.more), v, lateS, (said & (kFar | kHalf | kPrepare)) != 0);
    switch (what) {
      case PastCall::Plain: break;
      case PastCall::Wait: act = 0.0, waitedStep_ = k; break;
      case PastCall::GoPast:
        // With another turn straight after, the name of the first road is one thing too many.
        if (const size_t then = call.find(", then "); then != std::string::npos)
          for (const char* word : {" onto ", " to stay on "})
            if (const size_t at = call.find(word); at < then) {
              call.erase(at, then - at);
              break;
            }
        call = past + lowerFirst(call), act = d;
        break;
      case PastCall::NotThis: call = "Not this " + side + ", the next one", act = d; break;
      case PastCall::Distance: call = "In " + spokenDistance(std::max(10.0, d - v * lateS)) + ", " + lowerFirst(call), act = d; break;
    }
  } else if (waitedStep_ == k && b.count == 0 && shortTurn(st.type) && d < v * (lateS + sayingS(call) + 3.0)) {
    // The other road is just behind the car, and there is no time for the name: that was in the early call.
    const size_t then = call.find(", then ");
    const std::string after = then == std::string::npos ? "" : call.substr(then);  // a turn straight after this one has no other call
    call = (st.type == Maneuver::Left ? "Take the next left" : st.type == Maneuver::Right ? "Take the next right" : shortTurn(st.type)) + after;
  }
  // A junction prompt waits for the gap after the last prompt, unless the junction is
  // so close that waiting would leave too little time to say it.
  const bool urgent = d <= v * 2.0 && est.t - lastPromptT_ >= 1.5;
  // The line before it is said to its end first, as long as this one can still be said in time.
  const bool lastCall = est.t - lastPromptT_ >= cfg_.minPromptGapS && d <= v * (sayS + 1.0);
  if (!(said & kAct) && d <= act && (gapOk || urgent || lastCall)) {  // avoid a late lane change on a very short approach
    // Told already as the second half of the line that is still being said ("..., then turn left"): not on top of it. After it, if there is time.
    // The same for "In 150 yards, ..." of this very turn.
    if (est.t < talkingUntilT_ && (lastSpokenStep_ == k || (lastSpokenStep_ == k - 1 && lastSpoken_.find(", then ") != std::string::npos))) return;
    // "In 300 yards, join the M60" was all there is to know: the slip road leads nowhere else.
    if (st.type == Maneuver::Join && (said & (kPrepare | kHalf)) && lastSpokenStep_ == k && est.t - lastSpokenT_ < 15.0) {
      said |= kFar | kHalf | kPrepare | kAct;
      return;
    }
    std::string action = call;
    // Too near to say all of it before the turn (straight after a roundabout, or a long line before it): the turn alone, which is out in time.
    if (!unsure && shortTurn(st.type) && d / v < lateS + sayingS(call) + 1.5 && roadsBefore(st, nowM_).count == 0 && !wayOffBefore()) {
      const size_t then = call.find(", then ");
      call = shortTurn(st.type) + (then == std::string::npos || d / v < lateS + 3.0 ? std::string() : call.substr(then));
      action = call;
    }
    // A lower limit near this junction is said with it (once), not in a separate prompt on top of it: so look a little
    // further than for one alone, as this line takes some seconds to say.
    double lowerInM = 0.0;
    const int lower = s.speedLimitMph >= 40 ? lowerLimitAhead(guidance_, static_cast<size_t>(pieceAt(s.match.alongM)), s.match.alongM, lowerInM, 200.0 + v * 5.0) : 0;
    // Only with time to say it all before the turn. Without, the turn alone: the limit is on the screen, and is said by itself when it can be.
    const bool time = 3.0 + static_cast<double>(action.size() + 40) / kLettersPerS <= d / std::max(1.0, v);
    if (time && !cfg_.brief && lower > 0 && lowerInM >= 10.0 && std::fabs(s.match.alongM + lowerInM - limitWarnedAtM_) >= 1.0) {
      action += ". Speed limit " + std::to_string(lower) + " miles per hour ahead";
      limitWarnedAtM_ = s.match.alongM + lowerInM;
    }
    if (!lanes.empty() && !(said & kLanes) && d >= v * 5.0 && action == spoken(k, false, v))
      speak(kAct, withLanes(action, lanes));
    else
      speak(kAct, action);
    return;
  }
  // A lower limit is a few seconds away and not said yet: that is told first. The turn is half a mile off or more, and can wait.
  const bool limitFirst = fast && !cfg_.brief && s.lowerLimitMph > 0 && s.speedLimitMph >= 40 && s.lowerLimitInM >= 10.0 &&
                          std::fabs(s.match.alongM + s.lowerLimitInM - limitWarnedAtM_) >= 1.0 && d >= 450.0 && d > s.lowerLimitInM + 250.0;
  if (limitFirst) return;
  // A turn the driver has made time and again: the call at the turn is enough.
  if (known) return;
  if (signedAhead(s.road)) {
    if (!cfg_.brief && !(said & kFar) && d <= 1800.0 && d >= 1300.0 && gapOk) {
      speak(kFar, "In " + spokenDistance(d) + ", " + lowerFirst(spoken(k, false, v)));
      return;
    }
    if (!(said & kHalf) && d <= 850.0 && d >= std::max(act * 1.4, 450.0) && gapOk) {
      said |= lanes.empty() ? 0 : kLanes;
      speak(kHalf, "In " + spokenDistance(d) + ", " + lowerFirst(withLanes(spoken(k, false, v), lanes)));
      said |= kPrepare;
      return;
    }
    // Joined too near the next one for the half-mile call: there is still one before the call at the turn itself.
    const double callS = 1.8 + static_cast<double>(spoken(k, false, v).size() + 12) / 14.0;
    if (!(said & (kPrepare | kHalf)) && d <= 500.0 && d >= act * 1.3 && d - act >= (v + 3.0) * callS && gapOk)
      speak(kPrepare, "In " + spokenDistance(d) + ", " + lowerFirst(spoken(k, false, v)));
    return;
  }
  // Every other road: by time, so a country lane driven at 30 is not told of its turn a minute before.
  // Only with time to say it all before the call at the turn itself is due: so a long line starts sooner.
  // A car held up at a crossing is soon as fast as the road again, and by then it would be too late: so by the road's pace.
  const double pace = paceMps(s.road, s.speedLimitMph, v);
  if (act <= 0.0) act = finalCallM(st, call, callV, fast, lateS, cfg_.more);  // (it waits for another road to be passed)
  const std::string plain = spoken(k, false, v);
  const auto takesS = [&](bool withThem) { return 1.8 + static_cast<double>(plain.size() + 12 + (withThem ? 24 : 0)) / 14.0; };
  const double prepare = std::clamp(std::max(earlyCallM(pace, fast, cfg_.more), act + (pace + 3.0) * takesS(!lanes.empty()) + pace * 3.0), 150.0, 900.0 * std::max(1.0, cfg_.more)) + v * cfg_.speechLeadS;
  if (!(said & kPrepare) && d <= prepare && d >= act * 1.6 && gapOk) {
    // No time for the lanes as well: they come with the turn itself, and are on the screen.
    const bool withThem = !lanes.empty() && d - act >= (v + 3.0) * takesS(true);
    if (withThem || d - act >= (v + 3.0) * takesS(false)) {
      said |= withThem ? kLanes : 0;
      speak(kPrepare, "In " + spokenDistance(d) + ", " + lowerFirst(withThem ? withLanes(plain, lanes) : plain));
    }
  }
}

}  // namespace dm
