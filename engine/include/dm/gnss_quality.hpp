#pragma once
// How far a GPS fix can be trusted, from the satellites' raw signals: on phones that hear them on two bands (L1 and L5).
// A signal that came by way of a wall gives itself away: the chip may say so, or the two bands, which left the satellite
// together, stop agreeing about how long they took. This never moves a position. It only gives the filter a number,
// between kTrustMost and kTrustLeast, to multiply the phone's own accuracy by.
// Weak signals or the lack of L5 are no proof by themselves. With one band, or no raw signals, the number is 1: as without this.

#include <map>
#include <utility>
#include <vector>

namespace dm {

/** One satellite's signal on one band, once a second. */
struct GnssSignal {
  int system = 0;     // GPS, Galileo, ... : any number that keeps them apart
  int satellite = 0;
  double carrierHz = 0.0;    // NaN: not told, so the main band (L1)
  double cn0DbHz = 0.0;      // strength
  bool used = false;         // part of the phone's fix
  int multipath = 0;         // the chip's own word: 0 does not say, 1 reflected, 2 not reflected
  double sentNs = 0.0;       // when it left the satellite, by the satellite's clock; NaN: not known
  double sentSigmaNs = 0.0;  // about how far off that is
};

/** How hard the chip is asked to work for its raw signals. */
enum class GnssTracking { Off = 0, Normal = 1, Full = 2 };

struct GnssPower {
  bool driving = false;
  int heat = 0;          // 0 cool to 3 too hot
  bool saving = false;   // battery saver
  int batteryPct = -1;   // -1: not known
  bool charging = false;
};

class GnssQuality {
 public:
  static constexpr double kTrustMost = 0.85;
  static constexpr double kTrustLeast = 2.0;

  /** All signals of one moment. */
  void signals(double t, const std::vector<GnssSignal>& all);

  /** What to multiply the phone's accuracy by for a fix at [t]. 1 with nothing recent to go by. */
  double scale(double t) const;

  /** Whether the raw signals are worth their power now, and whether to ask for all of them all the time. */
  GnssTracking tracking(double t, const GnssPower& p);

  /** Signals came long enough to know that this phone's say nothing about reflections. */
  bool useless() const { return !told_ && epochs_ >= 120; }

 private:
  struct Pair {
    double f1 = 0.0, f5 = 0.0;
    double usualM = 0.0;  // how far apart the bands usually are: the air and the phone add a steady part
    double t = 0.0;
    int n = 0;
  };
  std::map<std::pair<int, int>, Pair> pairs_;
  double scale_ = 1.0;
  double t_ = -1e9;
  double troubledT_ = -1e9;
  int epochs_ = 0;
  double uselessT_ = -1.0;
  int clearInRow_ = 0;
  bool told_ = false;  // two bands, and something in them to judge by
  bool two_ = false;
  bool low_ = false;
};

}  // namespace dm
