// What is said, and when.
#include "navigator_parts.hpp"

namespace dm {

using namespace nav;

// "Go straight on onto Mill Lane", said to somebody on Mill Lane: straight on is enough.
std::string Navigator::straightOnTheSame(const Step& s, std::string words) const {
  const size_t at = words.find(" go straight on onto ");
  if (at == std::string::npos) return words;
  const RoadPiece &from = guidance_.pieces[static_cast<size_t>(pieceAt(s.atM - 5.0))], &to = guidance_.pieces[static_cast<size_t>(pieceAt(std::max(s.atM, s.leaveAtM) + 15.0))];
  if (from.name.empty() ? !from.ref.empty() && from.ref == to.ref : from.name == to.name) words.erase(at + 15);
  return words;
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
  own = straightOnTheSame(s, std::move(own));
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
      std::string next = lowerFirst(withoutNumber(withCount(n, straightOnTheSame(n, n.text), end, 15.0)));
      if (n.type == Maneuver::Roundabout && s.type == Maneuver::Roundabout && next.rfind("at the roundabout", 0) == 0) next = "at the next roundabout" + next.substr(17);
      text += ", then " + next;
      // Three within a few car's lengths: there is no moment for another call. All of them at once then, and only the last with its road, as
      // that is the one to end up on: "Turn right, then bear right, then keep left onto Sion Hill".
      if (k + 2 < static_cast<int>(guidance_.steps.size()) && gap <= 40.0) {
        const Step& third = guidance_.steps[k + 2];
        if (third.type != Maneuver::Arrive && third.type != Maneuver::Continue && third.type != Maneuver::Join && third.text != n.text && third.atM - std::max(n.atM, n.leaveAtM) <= 40.0) {
          const std::string all = withoutRoad(text.substr(0, text.size() - next.size() - 7)) + ", then " + withoutRoad(next) + ", then " + lowerFirst(withoutNumber(third.text));
          return shortLine(asSaid(all));
        }
      }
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
  return shortLine(asSaid(std::move(text)));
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
  const double v = std::max(est.speedMps, 5.0), callM = s.stepIndex >= 0 ? finalCallM(guidance_.steps[s.stepIndex], guidance_.steps[s.stepIndex].text, v, fastRoad(s.road) || v > 22.0, cfg_.speechLeadS + cfg_.soundS, cfg_.more, cfg_.lettersPerS) + leadM(guidance_.steps[s.stepIndex], v) : 0.0;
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
  const double talking = lastSpokenT_ == lastPromptT_ ? 2.5 + static_cast<double>(lastSpoken_.size()) / cfg_.lettersPerS : 0.0;  // and a breath after it
  if (est.t - lastPromptT_ < std::max(cfg_.minPromptGapS, talking)) return;
  limitWarnedAtM_ = changeAt;
  lastAlertKind_ = Alert::LowerLimit;
  s.say.push_back(lastAlert_ = "Speed limit " + std::to_string(lower) + " ahead");
  lastPromptT_ = est.t;
}

// A long way to go on this road: say so once after the last turn, so that silence is no worry.
bool Navigator::goingOnFor(const GpsEstimate& est, NavState& s) {
  const auto& steps = guidance_.steps;
  if (s.stepIndex != longStep_) longStep_ = s.stepIndex, longSaid_ = false;
  const bool known = s.stepIndex >= 0 && known_.count(turnKey(s.stepIndex)) > 0;
  if (!cfg_.brief && !known && !longSaid_ && departSaid_ && s.stepIndex >= 1 && s.toStepM > 5.0 * kMetresPerMile && est.speedMps > 8.0 && !est.coasting &&
      est.t - lastPromptT_ > 8.0 && s.match.alongM - std::max(steps[s.stepIndex - 1].atM, steps[s.stepIndex - 1].leaveAtM) > 150.0) {
    longSaid_ = true;
    const std::string road = !s.road.ref.empty() ? "the " + s.road.ref : s.road.name;
    s.say.push_back("Continue" + (road.empty() ? std::string() : " on " + road) + " for " + spokenDistance(s.toStepM));
    lastPromptT_ = est.t;
    return true;
  }
  return false;
}

void Navigator::setOff(const GpsEstimate& est, NavState& s) {
  const auto& steps = guidance_.steps;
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
}

// A new route made while the car waits at the very corner where it begins: its first turn is at the bonnet, and by the
// GPS maybe behind it. Say it all the same.
bool Navigator::turnAtTheStart(const GpsEstimate& est, NavState& s) {
  const auto& steps = guidance_.steps;
  if (reroutes_ > 0 && est.t - lastRerouteTry_ < 4.0 && est.speedMps < 3.0 && steps.size() > 2 && steps[1].atM <= 12.0 && steps[1].type != Maneuver::Continue &&
      s.match.alongM < steps[1].atM + 8.0 && !(said_[1] & kAct) && est.t - lastPromptT_ >= 1.5) {
    said_[1] |= kFar | kHalf | kPrepare | kAct;
    lastSpoken_ = spoken(1, true, 5.0);
    lastSpokenStep_ = 1;
    lastSpokenAtM_ = steps[1].atM;
    lastSpokenT_ = lastPromptT_ = est.t;
    s.say.push_back(lastSpoken_);
    return true;
  }
  return false;
}

// A straight-on or "Stay on" step with the same wording as the last one said, a short
// way back: the driver is still on that road and has heard it. Do not say it again.
bool Navigator::sameRoadAgain(Call& c) {
  const GpsEstimate& est = c.est;
  NavState& s = c.s;
  const Step& st = c.st;
  const int k = c.k;
  const double d = c.d;
  const auto& steps = guidance_.steps;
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
    return true;
  }
  return false;
}

// Ways out behind the car for certain, and those it may have passed already: a receiver puts it some metres ahead or back, and "the next exit"
// a moment too soon is the wrong one.
int Navigator::exitsBehind(const Call& c, double by) const {
  const Step& st = c.st;
  return static_cast<int>(std::count_if(st.roundaboutExitsAtM.begin(), st.roundaboutExitsAtM.end(), [&](double at) { return at < st.leaveAtM - 1.0 && c.s.match.alongM > at + by; }));
}

// On a roundabout, past the last way out before ours: this is the one. With the lanes to leave by where they are known and the car may be in
// another; a lane that was right from the way in needs no word. A small roundabout is over before it could be said.
bool Navigator::nextExitIsOurs(Call& c) {
  const GpsEstimate& est = c.est;
  NavState& s = c.s;
  const Step& st = c.st;
  const int k = c.k;
  const double d = c.d;
  const bool known = c.known;
  const double unsureM = c.unsureM;
  if (st.type == Maneuver::Roundabout && d <= 0.0 && st.roundaboutExit >= 2 && exitsBehind(c, unsureM) == st.roundaboutExit - 1 && !(said_[k] & kNow) && !est.coasting && !known) {
    const double left = st.leaveAtM - s.match.alongM - 0.7 * unsureM, pace = std::max(est.speedMps, 4.0);  // it may be that much further on
    const bool move = st.ring.leaveKnown && !st.ring.known;
    std::string now = "Take the next exit";
    if (move)
      if (const std::string lanes = laneAdvice(st.ring.leaveLanes); !lanes.empty()) now = lanes + " to take the next exit";
    if (left < pace * (cfg_.speechLeadS + sayingS(now, cfg_.lettersPerS) + 1.0) && move) now = "Take the next exit";
    if (st.leaveAtM - st.atM >= 90.0 && !cfg_.brief && est.t >= talkingUntilT_ + 1.0 && left >= pace * (cfg_.speechLeadS + sayingS(now, cfg_.lettersPerS) + 1.0)) {
      said_[k] |= kNow | kAct | kPrepare | kHalf | kFar;
      lastSpoken_ = now, lastSpokenAct_ = false, lastSpokenStep_ = k;
      lastSpokenT_ = lastPromptT_ = est.t;
      s.say.push_back(now);
      return true;
    }
  }
  return false;
}

// Held at the lights for a while after the last call: by the time they change it is half forgotten, and at a roundabout it is a number.
// Said once more as the car sets off, twice at most for one turn.
bool Navigator::afterAWait(Call& c) {
  const GpsEstimate& est = c.est;
  NavState& s = c.s;
  const Step& st = c.st;
  const int k = c.k;
  const double d = c.d;
  const double unsureM = c.unsureM;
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
        const int behind = exitsBehind(c, unsureM), left = st.roundaboutExit - behind;
        const std::string onto = st.text.find(" onto ") == std::string::npos ? "" : st.text.substr(st.text.find(" onto "));
        if (behind != exitsBehind(c, -unsureM)) again = onto.empty() ? "" : "Take the exit" + onto;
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
        return true;
      }
    }
  }
  return false;
}

// On a roundabout whose instruction was never heard (a late GPS fix, prompts
// close together): say the exit while there is still time.
bool Navigator::exitNotHeard(Call& c) {
  const GpsEstimate& est = c.est;
  NavState& s = c.s;
  const Step& st = c.st;
  const int k = c.k;
  const double d = c.d;
  if (d <= 5.0 && st.type == Maneuver::Roundabout && !(said_[k] & kAct) && st.roundaboutExit > 0 &&
      s.roundaboutExitsPassed < st.roundaboutExit && est.t - lastPromptT_ >= 1.5) {
    said_[k] |= kFar | kHalf | kPrepare | kAct;
    s.say.push_back("Take the " + ordinal(st.roundaboutExit) + " exit");
    lastPromptT_ = est.t;
    return true;
  }
  return false;
}

// Another street comes first: "turn left" would mean that one.
bool Navigator::wayOffBefore(const Step& st) const {
  for (const auto& [i, exits] : route_.exits) {
    const double m = i >= 0 && i < static_cast<int>(guidance_.pointAtM.size()) ? guidance_.pointAtM[static_cast<size_t>(i)] : -1.0;
    if (!exits.empty() && m > nowM_ - 8.0 && m < st.atM - 3.0) return true;  // (or only just passed)
  }
  return false;
}

// In town, once more at the corner itself, where one street follows another: "Turn left". Only when the call before it
// has been said to its end, and that was for this turn.
// Another turn straight after: two short calls on top of each other would be muddled.
bool Navigator::atTheCorner(Call& c) {
  const GpsEstimate& est = c.est;
  NavState& s = c.s;
  const Step& st = c.st;
  const int k = c.k;
  const double d = c.d;
  const double v = c.v;
  const bool known = c.known;
  const bool fast = c.fast;
  int& said = said_[c.k];
  const auto& steps = guidance_.steps;
  const bool alone = static_cast<size_t>(k) + 1 >= steps.size() || steps[k + 1].type == Maneuver::Arrive || steps[k + 1].atM - st.atM > 80.0;
  if (!cfg_.brief && !known && alone && (said & kAct) && !(said & kNow) && k == lastSpokenStep_ && shortTurn(st.type) && !est.coasting && !fast && s.speedLimitMph <= 40 &&
      est.speedMps > 2.0 && d >= 12.0 && d <= cfg_.remindM + v * 0.7 && !wayOffBefore(st)) {
    // (Not while the full call is still in the driver's ear: in a moment, while there is still room.)
    if (est.t - lastPromptT_ >= 4.0 && est.t >= talkingUntilT_ + 2.5) {
      said |= kNow;
      lastSpokenAct_ = false;  // a reminder has no sound before it
      s.say.push_back(shortTurn(st.type));
      lastPromptT_ = est.t;
    }
    return true;
  }
  return false;
}

// What is said, and once only: the step's levels that this covers, and what the driver has heard a moment ago.
void Navigator::speak(Call& c, int level, std::string text) {
  const GpsEstimate& est = c.est;
  const int k = c.k;
  const double d = c.d;
  const bool unsure = c.unsure;
  const auto& steps = guidance_.steps;
  int& said = said_[k];
  lastSpokenAct_ = false;
  // No GPS for a while: where the car is, is a guess. Say what comes next, not that it is here.
  if (unsure) text = "No GPS signal. Next, " + lowerFirst(spoken(k, true, std::max(est.speedMps, 5.0)));
  if (unsure) level = kAct;
  text = shortLine(text);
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
    if (text == lastSpoken_) {
      // (Without a road the words are the same for another turn: that is a second one.)
      const char* bare = shortTurn(steps[k].type);
      if (!bare || text != bare) return;
      text += " again";
    }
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
  c.s.say.push_back(text);
  lastSpoken_ = text;
  lastSpokenStep_ = k;
  lastSpokenAtM_ = steps[k].atM;
  lastSpokenAct_ = level == kAct && !unsure;
  lastPromptT_ = est.t;
}

void Navigator::arriving(Call& c) {
  const Step& st = c.st;
  const double d = c.d;
  const double v = c.v;
  const bool gapOk = c.gapOk;
  int& said = said_[c.k];
  const double prepare = std::clamp(v * 25.0, 150.0, 800.0);
  if (!(said & kPrepare) && d <= prepare && d >= 60.0 && gapOk) {
    const std::string side = st.destinationSideKnown ? (st.destinationOnLeft ? " on the left" : " on the right") : "";
    speak(c, kPrepare, "In " + spokenDistance(d) + ", your destination is" + (side.empty() ? " ahead" : side));
  }
}

// The last call: its last word is out with room to brake gently, or to change lanes, at the pace of the car and the road.
bool Navigator::lastCall(Call& c) {
  const GpsEstimate& est = c.est;
  NavState& s = c.s;
  const Step& st = c.st;
  const int k = c.k;
  const double d = c.d;
  const double v = c.v;
  const bool fast = c.fast;
  const bool gapOk = c.gapOk;
  const bool unsure = c.unsure;
  int& said = said_[c.k];
  const std::string& lanes = c.lanes;
  std::string& call = c.call;
  double& act = c.act;
  const double lateS = cfg_.speechLeadS + cfg_.soundS;  // a car that plays the voice late, and the sound before it
  const double callV = c.callV = std::max({v, 7.0, 0.55 * s.speedLimitMph * kMpsPerMph});
  call = spoken(k, true, v);
  // (With the lanes, when they have not been said: more words take longer.)
  const bool lanesToo = !lanes.empty() && !(said & kLanes) && call == spoken(k, false, v);
  act = finalCallM(st, lanesToo ? withLanes(call, lanes) : call, callV, fast, lateS, cfg_.more, cfg_.lettersPerS) + c.leadM;
  const double sayS = std::min(9.0, 3.0 + static_cast<double>(call.size()) / cfg_.lettersPerS);
  // Another road to the same side comes first: "turn left" now would mean that one. (Lights or a landmark at the turn tell it apart.)
  if (const Before b = roadsBefore(st, nowM_); b.count > 0 && !unsure && st.countable && st.type != Maneuver::ExitLeft && call.rfind("At the ", 0) != 0 && call.rfind("After ", 0) != 0) {
    const std::string side = st.type == Maneuver::Left || st.type == Maneuver::SharpLeft || st.type == Maneuver::SlightLeft ? "left" : "right";
    const std::string past = b.count == 2 ? "Go past the next two " + side + "s, then " : "Go past the next " + side + ", then ";
    const PastCall what = pastCall(b, d, finalCallM(st, past + call, callV, fast, lateS, cfg_.more, cfg_.lettersPerS), v, lateS, (said & (kFar | kHalf | kPrepare)) != 0);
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
  } else if (waitedStep_ == k && b.count == 0 && shortTurn(st.type) && d < v * (lateS + sayingS(call, cfg_.lettersPerS) + 3.0)) {
    // The other road is just behind the car, and there is no time for the name: that was in the early call.
    const size_t then = call.find(", then ");
    const std::string after = then == std::string::npos ? "" : call.substr(then);  // a turn straight after this one has no other call
    call = (st.type == Maneuver::Left ? "Take the next left" : st.type == Maneuver::Right ? "Take the next right" : shortTurn(st.type)) + after;
  }
  // A junction prompt waits for the gap after the last prompt, unless the junction is
  // so close that waiting would leave too little time to say it.
  const bool urgent = d <= v * 2.0 && est.t - lastPromptT_ >= 1.5;
  // The line before it is said to its end first, as long as this one can still be said in time.
  const bool lastCall = est.t - lastPromptT_ >= cfg_.minPromptGapS && d <= c.leadM + v * (sayS + 1.0);
  if (!(said & kAct) && d <= act && (gapOk || urgent || lastCall)) {  // avoid a late lane change on a very short approach
    // Told already as the second half of the line that is still being said ("..., then turn left"): not on top of it. After it, if there is time.
    // The same for "In 150 yards, ..." of this very turn.
    if (est.t < talkingUntilT_ && (lastSpokenStep_ == k || (lastSpokenStep_ == k - 1 && lastSpoken_.find(", then ") != std::string::npos))) return true;
    // "In 300 yards, join the M60" was all there is to know: the slip road leads nowhere else.
    if (st.type == Maneuver::Join && (said & (kPrepare | kHalf)) && lastSpokenStep_ == k && est.t - lastSpokenT_ < 15.0) {
      said |= kFar | kHalf | kPrepare | kAct;
      return true;
    }
    std::string action = call;
    // Too near to say all of it before the turn (straight after a roundabout, or a long line before it): the turn alone, which is out in time.
    if (!unsure && shortTurn(st.type) && d / v < lateS + sayingS(call, cfg_.lettersPerS) + 1.5 && roadsBefore(st, nowM_).count == 0 && !wayOffBefore(st)) {
      const size_t then = call.find(", then ");
      call = shortTurn(st.type) + (then == std::string::npos || d / v < lateS + 3.0 ? std::string() : call.substr(then));
      action = call;
    }
    // A lower limit near this junction is said with it (once), not in a separate prompt on top of it: so look a little
    // further than for one alone, as this line takes some seconds to say.
    double lowerInM = 0.0;
    const int lower = s.speedLimitMph >= 40 ? lowerLimitAhead(guidance_, static_cast<size_t>(pieceAt(s.match.alongM)), s.match.alongM, lowerInM, 200.0 + v * 5.0) : 0;
    // Only with time to say it all before the turn, and in one short line. Without, the turn alone: the limit is on the screen, and is said by itself when it can be.
    const bool time = (c.leadM > 0.0 ? 4.5 : 3.0) + static_cast<double>(action.size() + 24) / cfg_.lettersPerS <= (d - c.leadM) / std::max(1.0, v) && wordsIn(action) + 4 <= kWordsInALine;
    if (time && !cfg_.brief && lower > 0 && lowerInM >= 10.0 && std::fabs(s.match.alongM + lowerInM - limitWarnedAtM_) >= 1.0) {
      action += ". Speed limit " + std::to_string(lower) + " ahead";
      limitWarnedAtM_ = s.match.alongM + lowerInM;
    }
    if (!lanes.empty() && !(said & kLanes) && d >= v * 5.0 && action == spoken(k, false, v))
      speak(c, kAct, withLanes(action, lanes));
    else
      speak(c, kAct, action);
    return true;
  }
  return false;
}

// The calls before the last one.
// A lower limit is a few seconds away and not said yet: that is told first. The turn is half a mile off or more, and can wait.
void Navigator::early(Call& c) {
  NavState& s = c.s;
  const Step& st = c.st;
  const int k = c.k;
  // Counted as on the signs beside the road: to where the lane for a way off opens.
  const double d = c.d - c.shownM;
  const double v = c.v;
  const bool known = c.known;
  const bool fast = c.fast;
  const bool gapOk = c.gapOk;
  int& said = said_[c.k];
  const std::string& lanes = c.lanes;
  double act = c.act > 0.0 ? c.act - c.shownM : c.act;
  const std::string& call = c.call;
  const double lateS = cfg_.speechLeadS + cfg_.soundS, callV = c.callV;
  const bool limitFirst = fast && !cfg_.brief && s.lowerLimitMph > 0 && s.speedLimitMph >= 40 && s.lowerLimitInM >= 10.0 &&
                          std::fabs(s.match.alongM + s.lowerLimitInM - limitWarnedAtM_) >= 1.0 && d >= 450.0 && d > s.lowerLimitInM + 250.0;
  if (limitFirst) return;
  // A turn the driver has made time and again: the call at the turn is enough.
  if (known) return;
  if (signedAhead(s.road)) {
    if (!cfg_.brief && !(said & kFar) && d <= 1800.0 && d >= 1300.0 && gapOk) {
      speak(c, kFar, "In " + spokenDistance(d) + ", " + lowerFirst(spoken(k, false, v)));
      return;
    }
    if (!(said & kHalf) && d <= 850.0 && d >= std::max(act * 1.4, 450.0) && gapOk) {
      said |= lanes.empty() ? 0 : kLanes;
      speak(c, kHalf, "In " + spokenDistance(d) + ", " + lowerFirst(withLanes(spoken(k, false, v), lanes)));
      said |= kPrepare;
      return;
    }
    // Joined too near the next one for the half-mile call: there is still one before the call at the turn itself.
    const double callS = 1.8 + static_cast<double>(spoken(k, false, v).size() + 12) / cfg_.lettersPerS;
    if (!(said & (kPrepare | kHalf)) && d <= 500.0 && d >= act * 1.3 && d - act >= (v + 3.0) * callS && gapOk)
      speak(c, kPrepare, "In " + spokenDistance(d) + ", " + lowerFirst(spoken(k, false, v)));
    return;
  }
  // Every other road: by time, so a country lane driven at 30 is not told of its turn a minute before.
  // Only with time to say it all before the call at the turn itself is due: so a long line starts sooner.
  // A car held up at a crossing is soon as fast as the road again, and by then it would be too late: so by the road's pace.
  const double pace = paceMps(s.road, s.speedLimitMph, v);
  if (act <= 0.0) act = finalCallM(st, call, callV, fast, lateS, cfg_.more, cfg_.lettersPerS) + c.leadM - c.shownM;  // (it waits for another road to be passed)
  const std::string plain = spoken(k, false, v);
  const auto takesS = [&](bool withThem) { return 1.8 + static_cast<double>(plain.size() + 12 + (withThem ? 24 : 0)) / cfg_.lettersPerS; };
  const double prepare = std::clamp(std::max(earlyCallM(pace, fast, cfg_.more), act + (pace + 3.0) * takesS(!lanes.empty()) + pace * 3.0), 150.0, 900.0 * std::max(1.0, cfg_.more)) + v * cfg_.speechLeadS;
  if (!(said & kPrepare) && d <= prepare && d >= act * 1.6 && gapOk) {
    // No time for the lanes as well: they come with the turn itself, and are on the screen.
    const bool withThem = !lanes.empty() && d - act >= (v + 3.0) * takesS(true);
    if (withThem || d - act >= (v + 3.0) * takesS(false)) {
      said |= withThem ? kLanes : 0;
      speak(c, kPrepare, "In " + spokenDistance(d) + ", " + lowerFirst(withThem ? withLanes(plain, lanes) : plain));
    }
  }
}

void Navigator::prompts(const GpsEstimate& est, NavState& s) {
  if (goingOnFor(est, s)) return;
  setOff(est, s);
  if (turnAtTheStart(est, s)) return;
  if (s.stepIndex < 0) return;
  const int k = s.stepIndex;
  const Step& st = guidance_.steps[k];
  const double v = std::max(est.speedMps, 5.0);
  Call c{est, s, st, k, s.toStepM, v, std::clamp(4.0 + 1.0 * est.accuracyM, 7.0, 25.0), st.atM - readyAtM(st), leadM(st, v)};
  // A turn the driver has made time and again.
  c.known = known_.count(turnKey(k)) > 0;
  if (sameRoadAgain(c) || nextExitIsOurs(c) || afterAWait(c) || exitNotHeard(c)) return;
  // At or past the junction: too late to speak. Unless the car waits at it with a route only just made.
  if (c.d <= 5.0 && st.type != Maneuver::Arrive && !(c.d > 0.5 && est.speedMps < 2.0 && !(said_[k] & kAct) && reroutes_ > 0 && est.t - lastRerouteTry_ < 8.0)) return;
  c.fast = fastRoad(s.road) || est.speedMps > 22.0;
  // Not while the screen shows the lanes of a junction before this one: they are said once that is behind.
  c.lanes = !est.coasting && c.d <= s.laneRangeM && s.passIndex < 0 && s.laneStage >= 0
                                ? laneAdvice(k != s.stepIndex || st.stages.empty() ? st.lanes : st.stages[static_cast<size_t>(s.laneStage)].lanes) : "";
  // The lane that leads all the way to the way out, as the paint is at every one that is passed.
  if (!c.lanes.empty() && st.ring.known && st.roundaboutExit >= 2) c.lanes += " and stay in lane";
  c.gapOk = quiet(est.t);
  c.unsure = st.type != Maneuver::Arrive && est.coasting && matcher_->blindS() > cfg_.blindSayS;
  if (atTheCorner(c)) return;
  if (st.type == Maneuver::Arrive) return arriving(c);
  if (lastCall(c)) return;
  early(c);
}

}  // namespace dm
