#pragma once
// GPS filter: turns raw phone fixes into a smooth position, speed and
// heading. A constant-velocity Kalman filter in a local flat frame (metres).
// Rejects jumps it cannot believe, and keeps predicting through gaps such as
// tunnels so the app always has a position.

#include <array>
#include <cmath>
#include <limits>

#include "dm/geo.hpp"
#include "dm/gnss_quality.hpp"
#include "dm/motion_sensors.hpp"

namespace dm {

inline constexpr double kNoValue = std::numeric_limits<double>::quiet_NaN();

struct GpsFix {
  double t = 0.0;            // seconds
  LatLon pos;
  double accuracyM = 10.0;   // phone's horizontal accuracy (68% radius)
  double speedMps = kNoValue;
  double bearingDeg = kNoValue;
};

// How much the position is worth, for everything that shows it or acts on it.
enum class TrackState {
  Acquiring,   // the first fixes: not yet to be leaned on
  Tracked,     // fixes come and are believed
  Estimated,   // none for a moment (a tunnel): worked out from the speed, and still close
  Held,        // none for so long that how far the car has gone is a guess
  Recovering,  // fixes are back after a gap: right again once a few agree
};

struct GpsEstimate {
  double t = 0.0;
  LatLon pos;
  double speedMps = 0.0;
  double headingDeg = 0.0;   // direction of travel; held when stopped
  double accuracyM = 0.0;    // 68% radius of the estimate
  bool coasting = false;     // no usable fix recently (tunnel, outage)
  bool valid = false;        // false until the first fix
  double courseDeg = kNoValue;  // the receiver's own direction in the last fix: not bent by a position that slides
  // Without GPS, on a phone whose motion sensors can tell: the speed they give and about how far off it may be. Else NaN.
  double sensedMps = kNoValue;
  double sensedSigma = kNoValue;
  // And how far the car has turned to the right since the last fix, with how far off that may go each second (degrees).
  double turnedDeg = kNoValue;
  double turnedDoubt = kNoValue;
  TrackState track = TrackState::Acquiring;
  // Seconds since the phone last gave a fix, and since one was believed. A receiver that sends nonsense is fresh by the first only.
  double receivedAgeS = 0.0;
  double acceptedAgeS = 0.0;
};

struct GpsFilterConfig {
  double accelSigma = 3.0;       // m/s², how hard a car may change speed or turn
  double gateSigma2 = 25.0;      // reject fixes beyond 5 sigma
  int maxRejectsBeforeReset = 3; // then trust the receiver again
  // A leap of farJumpM that no car could make is not believed until the receiver has
  // kept to it for this long: reflections and jamming give several false fixes in a row.
  double farJumpM = 120.0;
  double farJumpS = 12.0;
  double frozenS = 25.0;         // how long a place repeated to the last digit while driving is not believed
  double coastAfterS = 1.5;      // no fix for this many times the usual gap between them (1 s or more) = coasting
  double heldAfterS = 30.0;      // no believed fix for this long: held, not estimated
  double stopPredictingS = 240.0;  // and after this the car is not moved on any further
  int sureAfterFixes = 3;        // believed fixes in a row, over...
  double sureAfterS = 2.0;       // ...at least this long, before a position is tracked
  double recentreM = 10000.0;    // move the flat frame's origin after this distance
  // Phone GPS error drifts slowly, so averaging fixes does not remove it: the
  // estimate claims no better than this share of the phone's own accuracy.
  double accuracyFloorShare = 0.8;
};

class GpsFilter {
 public:
  explicit GpsFilter(GpsFilterConfig cfg = {}) : cfg_(cfg) {}

  void reset() { *this = GpsFilter(cfg_); }

  // Feed one fix. Returns the new estimate.
  GpsEstimate update(const GpsFix& fix);

  // Estimate at time t with no new fix (prediction only).
  GpsEstimate predict(double t);

  // The phone's motion sensors, if it has them (motion_sensors.hpp): used only where there is no GPS.
  void accelerometer(double t, const Vec3& mps2) { motion_.accelerometer(t, mps2); }
  void gyroscope(double t, const Vec3& radPerS) { motion_.gyroscope(t, radPerS); }

  // The satellites' raw signals, if the phone gives them (gnss_quality.hpp): only how much a fix weighs, never where it is.
  GnssQuality& signals() { return signals_; }

  const GpsEstimate& last() const { return est_; }
  int rejectedCount() const { return rejectedTotal_; }

 private:
  using Vec4 = std::array<double, 4>;
  using Mat4 = std::array<double, 16>;

  void start(const GpsFix& fix);
  void propagate(double t);
  bool updatePosition(double x, double y, double sigma, double gateSigma);
  void updateVelocity(double vx, double vy, const std::array<double, 4>& r);
  void recentreIfFar();
  GpsEstimate makeEstimate(double t, bool coasting);
  GpsEstimate ignore(double t);
  std::array<double, 2> toLocal(LatLon p) const;
  LatLon toLatLon(double x, double y) const;

  GpsFilterConfig cfg_;
  LatLon origin_;
  double mPerDegLat_ = 0.0, mPerDegLon_ = 0.0;
  Vec4 x_{};   // x, y, vx, vy (east, north)
  Mat4 P_{};
  double t_ = 0.0;
  double lastFixT_ = 0.0;
  double lastReceivedT_ = 0.0;
  double agreeSinceT_ = 0.0;  // the first believed fix of the present run
  bool wasTracked_ = false;
  double usualGapS_ = 1.0;  // between fixes
  double lastRawAccuracy_ = 0.0;
  double heading_ = 0.0;
  double course_ = kNoValue;
  int rejectsInRow_ = 0;
  int acceptedInRow_ = 0;  // since the start or the last long gap
  double rejectingSince_ = 0.0;
  LatLon lastRaw_;
  double frozenSince_ = -1.0;
  int rejectedTotal_ = 0;
  bool started_ = false;
  MotionSensors motion_;
  GnssQuality signals_;
  std::optional<MotionSensors::Turned> turnedAtFix_;
  double darkFromMps_ = kNoValue;  // the speed as the signal was lost
  GpsEstimate est_;
};

}  // namespace dm
