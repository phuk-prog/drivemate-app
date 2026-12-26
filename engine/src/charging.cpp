#include "dm/charging.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <limits>

namespace dm {
namespace {

constexpr double kKeepBack = 0.12;
constexpr double kNearM = 4000.0;      // off the road there
constexpr double kStopS = 300.0;       // finding it, plugging in, paying
constexpr double kMostShare = 0.80;    // above this every car charges slowly
constexpr double kLeastKw = 20.0;      // slower ones are for overnight
constexpr int kMostStops = 8;
constexpr int kLook = 60;              // chargers weighed

double powerOf(const Charger& c, const BatteryOf& b) {
  double kw = 0;
  for (int k = 0; k < 3; ++k)
    if (b.plug < 0 || b.plug == k) kw = std::max(kw, c.kw[k]);
  return std::min(kw, b.mostKw);
}

// Over a whole charge a car takes some three quarters of its best.
double chargeS(double share, double kw, const BatteryOf& b) { return std::max(0.0, share) * b.kwh / (0.75 * kw) * 3600.0; }

// What each metre takes, against what the driver's own range says: 1 on a flat road at 45 mph.
double usualPerMetre(const EnergyModel& m) { return m.perMetre(20.0); }

}  // namespace

std::vector<Charger> parseChargers(const std::string& text) {
  std::vector<Charger> out;
  size_t from = 0;
  while (from < text.size()) {
    size_t end = text.find('\n', from);
    if (end == std::string::npos) end = text.size();
    std::string line = text.substr(from, end - from);
    from = end + 1;
    if (line.empty() || line[0] == '#') continue;
    std::vector<std::string> f(1);
    for (const char ch : line)
      if (ch == '\t') f.emplace_back();
      else if (ch != '\r') f.back() += ch;
    if (f.size() < 10) continue;
    const auto num = [&](size_t i) { return std::strtod(f[i].c_str(), nullptr); };
    Charger c;
    c.pos = {num(0), num(1)};
    if (!(std::fabs(c.pos.lat) > 1) || std::fabs(c.pos.lat) > 90 || std::fabs(c.pos.lon) > 180) continue;
    c.name = f[2], c.network = f[3];
    for (int k = 0; k < 3; ++k) c.kw[k] = num(4 + static_cast<size_t>(k));
    c.cars = static_cast<int>(num(7));
    c.seen = f[8], c.hours = f[9];
    out.push_back(std::move(c));
  }
  return out;
}

double shareFor(const Route& r, const BatteryOf& b, const EnergyModel& model, const Terrain* terrain) {
  if (b.fullM <= 0 || r.points.size() < 2) return 0;
  const auto high = [&](LatLon p) {
    const double h = terrain ? terrain->heightM(p) : 0.0;
    return std::isnan(h) ? 0.0 : h;
  };
  double joules = 0, metres = 0, seconds = 0, up = high(r.points.front());
  for (size_t i = 1; i < r.points.size(); ++i) {
    metres += distanceM(r.points[i - 1], r.points[i]);
    seconds += r.elapsedS[i] - r.elapsedS[i - 1];
    if (metres < 200 && i + 1 < r.points.size()) continue;
    const double h = high(r.points[i]);
    joules += model.joules(metres, metres / std::max(0.5, seconds), h - up);
    up = h, metres = seconds = 0;
  }
  // Never less than nine tenths of what the distance alone would take: downhill and slowly is no reason to run it empty.
  const double plain = r.metres / b.fullM;
  return std::max(0.9 * plain, joules / (usualPerMetre(model) * b.fullM)) / (1 - kKeepBack);
}

ChargePlan planCharging(const RoutingCore& core, LatLon from, LatLon to, const RouteOptions& options, const std::vector<Charger>& chargers, const BatteryOf& b, const Terrain* terrain) {
  ChargePlan plan;
  const EnergyModel model = EnergyModel::of({}, true);
  RouteOptions o = options;
  o.wanted = 1;
  o.goal = RouteGoal::Quickest;
  const Route direct = core.routes(from, to, o).front();
  const double whole = shareFor(direct, b, model, terrain);
  plan.driveS = direct.seconds;
  if (b.nowShare - whole >= b.reserveShare) {
    plan.state = ChargePlan::NotNeeded;
    plan.endShare = b.nowShare - whole;
    return plan;
  }

  // Chargers beside the way, each with how far along it is.
  struct Stop {
    int charger;
    double alongM, offM, kw;
  };
  std::vector<double> at(direct.points.size(), 0.0);
  double s = 90, w = 180, n = -90, e = -180;
  for (size_t i = 0; i < at.size(); ++i) {
    const LatLon p = direct.points[i];
    if (i) at[i] = at[i - 1] + distanceM(direct.points[i - 1], p);
    s = std::min(s, p.lat), n = std::max(n, p.lat), w = std::min(w, p.lon), e = std::max(e, p.lon);
  }
  const double total = at.back();
  std::vector<Stop> near;
  for (size_t c = 0; c < chargers.size(); ++c) {
    const LatLon p = chargers[c].pos;
    if (p.lat < s - 0.05 || p.lat > n + 0.05 || p.lon < w - 0.08 || p.lon > e + 0.08) continue;
    const double kw = powerOf(chargers[c], b);
    if (kw < kLeastKw) continue;
    double best = 1e9, along = 0;
    for (size_t i = 0; i < at.size(); ++i) {
      if (std::fabs(direct.points[i].lat - p.lat) > 0.045) continue;
      const double d = distanceM(direct.points[i], p);
      if (d < best) best = d, along = at[i];
    }
    if (best <= kNearM) near.push_back({static_cast<int>(c), along, best, kw});
  }
  // The best few of each stretch: strong, close to the road, with more than one plug, and looked at lately.
  const auto worth = [&](const Stop& x) {
    const Charger& c = chargers[static_cast<size_t>(x.charger)];
    return x.kw - x.offM / 60.0 + 8.0 * std::min(c.cars, 8) + (c.seen >= "2025" ? 10.0 : 0.0) + (c.hours == "24/7" ? 5.0 : 0.0);
  };
  const double stretch = std::max(5000.0, total / (kLook / 3.0));
  std::sort(near.begin(), near.end(), [&](const Stop& x, const Stop& y) {
    const auto a = static_cast<int>(x.alongM / stretch), c = static_cast<int>(y.alongM / stretch);
    return a != c ? a < c : worth(x) > worth(y);
  });
  std::vector<Stop> few;
  int in = 0, stretchNow = -1;
  for (const Stop& x : near) {
    const int k = static_cast<int>(x.alongM / stretch);
    in = k == stretchNow ? in + 1 : 1;
    stretchNow = k;
    if (in <= 3) few.push_back(x);
  }
  std::sort(few.begin(), few.end(), [](const Stop& x, const Stop& y) { return x.alongM < y.alongM; });

  // First by the share of the way, then along the real roads: a stop that turns out too far is left out, and it is worked out again.
  std::vector<char> out(few.size(), 0);
  for (int attempt = 0; attempt < 6; ++attempt) {
    // The least time to stand at each charger with 5% steps of battery. State: just arrived there with so much.
    constexpr int kSteps = 20;
    const int m = static_cast<int>(few.size());
    struct Label {
      double seconds = std::numeric_limits<double>::max();
      int before = -1, had = 0, left = 0;  // the stop before, what it was reached and left with
      int stops = 0;
    };
    std::vector<std::vector<Label>> best(static_cast<size_t>(m) + 1, std::vector<Label>(kSteps + 1));
    const int reserve = static_cast<int>(std::ceil(b.reserveShare * kSteps - 1e-9));
    const auto needs = [&](double fromM, double offFrom, double toM, double offTo) { return whole * (std::max(0.0, toM - fromM) + 1.4 * (offFrom + offTo)) / total; };
    const auto detourS = [&](double off) { return 2 * 1.4 * off / 13.0; };
    for (int k = 0; k <= m; ++k) {
      if (k < m && out[static_cast<size_t>(k)]) continue;
      const double left = b.nowShare - needs(0, 0, k < m ? few[static_cast<size_t>(k)].alongM : total, k < m ? few[static_cast<size_t>(k)].offM : 0);
      const int step = static_cast<int>(std::floor(left * kSteps + 1e-9));
      if (step < reserve) continue;
      Label& l = best[static_cast<size_t>(k)][static_cast<size_t>(std::min(step, kSteps))];
      l = {k < m ? detourS(few[static_cast<size_t>(k)].offM) : 0, -1, 0, 0, 0};
    }
    for (int i = 0; i < m; ++i) {
      if (out[static_cast<size_t>(i)]) continue;
      const Stop& a = few[static_cast<size_t>(i)];
      for (int had = 0; had <= kSteps; ++had) {
        const Label from = best[static_cast<size_t>(i)][static_cast<size_t>(had)];
        if (from.seconds == std::numeric_limits<double>::max() || from.stops >= kMostStops) continue;
        for (int full = had + 1; full <= static_cast<int>(kMostShare * kSteps); ++full) {
          const double charged = from.seconds + kStopS + chargeS(static_cast<double>(full - had) / kSteps, a.kw, b);
          for (int k = i + 1; k <= m; ++k) {
            if (k < m && (out[static_cast<size_t>(k)] || few[static_cast<size_t>(k)].alongM < a.alongM + 3000)) continue;
            const double toM = k < m ? few[static_cast<size_t>(k)].alongM : total, off = k < m ? few[static_cast<size_t>(k)].offM : 0;
            const int step = static_cast<int>(std::floor((static_cast<double>(full) / kSteps - needs(a.alongM, a.offM, toM, off)) * kSteps + 1e-9));
            if (step < reserve) {
              if (toM > a.alongM + total * kMostShare / std::max(whole, 1e-6)) break;
              continue;
            }
            Label& l = best[static_cast<size_t>(k)][static_cast<size_t>(std::min(step, kSteps))];
            const double t = charged + detourS(off);
            if (t < l.seconds) l = {t, i, had, full, from.stops + 1};
          }
        }
      }
    }
    int step = -1;
    double least = std::numeric_limits<double>::max();
    for (int k = reserve; k <= kSteps; ++k)
      if (best[static_cast<size_t>(m)][static_cast<size_t>(k)].seconds < least) least = best[static_cast<size_t>(m)][static_cast<size_t>(k)].seconds, step = k;
    if (step < 0) return plan;
    std::vector<int> chain;
    for (int k = m, h = step; best[static_cast<size_t>(k)][static_cast<size_t>(h)].before >= 0;) {
      const Label l = best[static_cast<size_t>(k)][static_cast<size_t>(h)];
      chain.insert(chain.begin(), l.before);
      k = l.before, h = l.had;
    }

    // Along the roads: what each part really takes, and so how much to charge for it.
    std::vector<double> takes;
    double drive = 0;
    LatLon here = from;
    bool good = true;
    for (size_t k = 0; k <= chain.size() && good; ++k) {
      const LatLon next = k < chain.size() ? chargers[static_cast<size_t>(few[static_cast<size_t>(chain[k])].charger)].pos : to;
      try {
        RouteOptions part = o;
        if (k) part.headingDeg = std::nan(""), part.departUtcS = 0;
        const Route r = core.routes(here, next, part).front();
        if (r.closed || r.endShortM > 400) good = false;  // no road to it that a car may use
        takes.push_back(shareFor(r, b, model, terrain));
        drive += r.seconds;
      } catch (const RoutingError&) {
        good = false;
      }
      if (!good) {
        out[static_cast<size_t>(chain[std::min(k, chain.size() - 1)])] = 1;
        break;
      }
      here = next;
    }
    if (!good) continue;
    double have = b.nowShare;
    plan.stops.clear();
    plan.chargeS = 0;
    for (size_t k = 0; k < chain.size(); ++k) {
      have -= takes[k];
      if (have < b.reserveShare - 0.03) {
        out[static_cast<size_t>(chain[k])] = 1;  // further than it looked
        good = false;
        break;
      }
      const Stop& x = few[static_cast<size_t>(chain[k])];
      const double upTo = std::max(have, std::min(1.0, takes[k + 1] + b.reserveShare + 0.03));
      if (upTo > kMostShare + 0.1) {
        out[static_cast<size_t>(chain[k])] = 1;
        good = false;
        break;
      }
      ChargeStop stop;
      stop.charger = x.charger;
      stop.arriveShare = have;
      stop.leaveShare = upTo;
      stop.minutes = chargeS(upTo - have, x.kw, b) / 60;
      const LatLon p = chargers[static_cast<size_t>(x.charger)].pos;
      double spare = 6000;
      for (const Stop& y : near) {
        const double d = distanceM(p, chargers[static_cast<size_t>(y.charger)].pos);
        if (y.charger != x.charger && d > 60 && d < spare) spare = d, stop.spare = y.charger;
      }
      plan.stops.push_back(stop);
      plan.chargeS += kStopS + stop.minutes * 60;
      have = upTo;
    }
    if (!good) continue;
    plan.state = ChargePlan::Planned;
    plan.driveS = drive;
    plan.endShare = have - takes.back();
    return plan;
  }
  plan.stops.clear();
  return plan;
}

}  // namespace dm
