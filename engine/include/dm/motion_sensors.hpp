#pragma once
// The phone's accelerometer and gyroscope, for where there is no GPS: how fast the car is going, from the last good GPS speed
// and what the sensors have felt since, and whether it is standing.
//
// While there is GPS it learns, from the changes of speed and the bends that the GPS reports, which way the phone sits in the
// car, how far each sensor is off, and how much this car shakes when it stands and when it moves. Any mounting will do. A phone
// that is picked up or slides is noticed, and nothing is said until it has been learnt again.
//
// A hill feels just like speeding up. What the accelerometer feels standing still (gravity, and its own error) is therefore
// carried along by the gyroscope, which feels the car's nose go up or down; without a gyroscope little can be told, and the
// uncertainty given says so.
//
// It tests itself as it goes: every so often it pretends for 15 s that there is no GPS and compares. If it does badly on this
// phone, it says that it is less sure, or nothing.
//
// Any units but m/s2, rad/s and seconds will simply never be learnt. Nothing is kept or sent. No GPS estimate depends on it
// while there is a signal.

#include <array>
#include <cstddef>
#include <optional>

namespace dm {

using Vec3 = std::array<double, 3>;

class MotionSensors {
 public:
  // Readings in the phone's own axes, in the order they came, on the same clock as the fixes.
  void accelerometer(double t, const Vec3& mps2);
  void gyroscope(double t, const Vec3& radPerS);
  // A GPS fix that was believed (speed or bearing NaN when not given).
  void fix(double t, double speedMps, double bearingDeg, double accuracyM);

  struct Speed {
    double mps = 0.0;
    double sigma = 0.0;  // about how far off it may be (68%)
    bool standing = false;
  };
  // The car's speed at `t`, or nothing: no sensors, not learnt yet, or they make no sense.
  std::optional<Speed> speed(double t) const;

  // How far the car has turned to the left since the start (radians) as the gyroscope gives it, its own error in that and how
  // far off that error may be (radians a second). Nothing without a gyroscope. `held`: another number each time the phone was
  // moved: only turns between the same two can be compared.
  struct Turned {
    double rad = 0.0, errorPerS = 0.0, doubtPerS = 0.0;
    int held = 0;
  };
  std::optional<Turned> turned(double t) const;

  // For tests: the way forward in the phone's axes, once learnt.
  std::optional<Vec3> forward() const { return learnt_ ? std::optional<Vec3>(ahead_) : std::nullopt; }
  double doubt() const;  // how much worse than it claims it has been in its own tests (1 or more)

 private:
  static constexpr size_t kN = 8;  // rest (3), gyroscope offset (3), speed, forward's error
  struct State {
    Vec3 rest{};      // what the accelerometer gives with the car at a steady speed
    Vec3 gyroOff{};
    double v = 0.0;
    double aside = 0.0;  // radians by which forward is off, to the left
    std::array<double, kN * kN> P{};
  };
  void step(State& s, const Vec3& f, const Vec3& w, double dt) const;
  void spread(State& s, const Vec3& f, const Vec3& w, double dt, bool gyro) const;
  static bool measure(State& s, const std::array<double, kN>& h, double miss, double var, double gate2 = 1e9);
  void settle(State& s, const Vec3& f, const Vec3& w, bool gyro) const;
  void keep(State& s, double dt) const;
  void stand(State& s, const Vec3& f, const Vec3& w, bool gyro, bool settled) const;
  void block();
  void learn(double t, double speed, double bearing);
  void moved();
  void way(double t, double speed, double bearing);
  void begin(const Vec3& f);
  double speedAt(double t) const;

  bool started_ = false;
  double t_ = 0.0;            // the last accelerometer reading
  double since_ = 0.0;        // since the start or the last time the phone moved
  Vec3 gyroSum_{}, gyroLast_{};
  int gyroCount_ = 0;
  double gyroT_ = -1e9;

  // The readings of one block (a fifth of a second), together.
  Vec3 fSum_{}, wSum_{};
  double fSquares_ = 0.0, blockS_ = 0.0;
  int blockCount_ = 0, blockGyro_ = 0;

  State now_;
  Vec3 ahead_{}, left_{}, up_{};
  bool learnt_ = false;
  double learntFor_ = 0.0;

  // The learning keeps its own idea of rest, slow and simple, so that a wrong answer cannot confirm itself.
  Vec3 slow_{}, felt_{};
  double slowA_ = 0.0, slowC_ = 0.0;
  Vec3 sumW_{}, sumH_{};
  double sumH2_ = 0.0, sumA2_ = 0.0, sumA_ = 0.0, sumC_ = 0.0, sumS_ = 0.0;
  double fixT_ = -1.0, fixSpeed_ = 0.0, fixBearing_ = 0.0, fixAcc_ = 10.0;
  double turnMiss_ = 0.0;
  int turnedAway_ = 0;
  double smoothA_ = 0.0, smoothC_ = 0.0;
  Vec3 smoothH_{};
  double push_ = 1.0;  // how hard the car speeds up, brakes or turns, by the GPS (m/s2)
  double had_ = 0.0;  // the speed at the last fix

  // The last few seconds, for fixes that come late.
  struct Past {
    double t = 0.0, v = 0.0;
    Vec3 felt{};
    double turned = 0.0, rawTurn = 0.0;
  };
  Past fixPast_;  // at the last fix
  std::array<Past, 32> past_{};
  size_t pastCount_ = 0;
  double turned_ = 0.0;
  int held_ = 0;
  // The turning as it came, and what the GPS directions say of the gyroscope's error in it.
  double rawTurn_ = 0.0;
  struct Way {
    double t = -1.0, level = 0.0, rate = 0.0, felt = 0.0;
    double a = 0.0, b = 0.0, c = 0.0;  // how sure of the level and the rate
  } way_;

  // Shaking.
  double shake_ = -1.0;
  double shakeStanding_ = -1.0, shakeMoving_ = -1.0;
  double gpsStill_ = 0.0, stillFor_ = 0.0;
  bool standing_ = false;
  int tilted_ = 0;

  // Its own tests.
  State test_;
  double testFrom_ = -1.0, testNext_ = 0.0;
  double miss2_ = 1.0;
  int tests_ = 0;
};

}  // namespace dm
