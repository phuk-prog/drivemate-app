#include "dm/sun.hpp"

#include <cmath>

namespace dm {
namespace {
constexpr double kPi = 3.14159265358979323846;
constexpr double kRad = kPi / 180.0;
constexpr int64_t kDayMs = 86'400'000;
}  // namespace

SunTimes sunTimes(double lat, double lon, int64_t unixMs) {
  SunTimes out;
  const int64_t dayStart = (unixMs >= 0 ? unixMs / kDayMs : (unixMs - kDayMs + 1) / kDayMs) * kDayMs;
  // Julian century at local solar noon of that UTC day.
  const double jdNoon = 2440587.5 + (dayStart + kDayMs / 2) / static_cast<double>(kDayMs) - lon / 360.0;
  const double t = (jdNoon - 2451545.0) / 36525.0;
  const double l0 = std::fmod(280.46646 + t * (36000.76983 + 0.0003032 * t), 360.0);
  const double m = 357.52911 + t * (35999.05029 - 0.0001537 * t);
  const double e = 0.016708634 - t * (0.000042037 + 0.0000001267 * t);
  const double c = std::sin(m * kRad) * (1.914602 - t * (0.004817 + 0.000014 * t)) +
                   std::sin(2 * m * kRad) * (0.019993 - 0.000101 * t) + std::sin(3 * m * kRad) * 0.000289;
  const double trueLong = l0 + c;
  const double omega = 125.04 - 1934.136 * t;
  const double lambda = trueLong - 0.00569 - 0.00478 * std::sin(omega * kRad);
  const double eps0 = 23.0 + (26.0 + (21.448 - t * (46.815 + t * (0.00059 - t * 0.001813))) / 60.0) / 60.0;
  const double eps = eps0 + 0.00256 * std::cos(omega * kRad);
  const double decl = std::asin(std::sin(eps * kRad) * std::sin(lambda * kRad));
  const double y = std::tan(eps * kRad / 2) * std::tan(eps * kRad / 2);
  const double eqTime = 4.0 / kRad *
                        (y * std::sin(2 * l0 * kRad) - 2 * e * std::sin(m * kRad) +
                         4 * e * y * std::sin(m * kRad) * std::cos(2 * l0 * kRad) -
                         0.5 * y * y * std::sin(4 * l0 * kRad) - 1.25 * e * e * std::sin(2 * m * kRad));  // minutes
  const double cosH = (std::cos(90.833 * kRad) - std::sin(lat * kRad) * std::sin(decl)) /
                      (std::cos(lat * kRad) * std::cos(decl));
  if (cosH < -1) {
    out.polarDay = true;
    return out;
  }
  if (cosH > 1) {
    out.polarNight = true;
    return out;
  }
  const double haDeg = std::acos(cosH) / kRad;
  const double noonMin = 720.0 - 4.0 * lon - eqTime;  // minutes after UTC midnight
  out.riseMs = dayStart + static_cast<int64_t>((noonMin - 4.0 * haDeg) * 60000.0);
  out.setMs = dayStart + static_cast<int64_t>((noonMin + 4.0 * haDeg) * 60000.0);
  return out;
}

bool isDaylight(double lat, double lon, int64_t unixMs) {
  const SunTimes s = sunTimes(lat, lon, unixMs);
  if (s.polarDay) return true;
  if (s.polarNight) return false;
  return unixMs >= s.riseMs && unixMs < s.setMs;
}

}  // namespace dm
