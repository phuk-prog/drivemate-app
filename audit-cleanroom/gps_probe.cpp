// Fresh synthetic probe of the production native GPS filter; no legacy fixtures.
// Reference motion: 10 m/s due north using a local metres-per-degree approximation.
#include "dm/gps_filter.hpp"
#include <cmath>
#include <iomanip>
#include <iostream>
#include <limits>
#include <string>

namespace {
constexpr double deg_m = 111195.0, origin_lat = 51.5, origin_lon = -0.12;
dm::GpsFix fix(double t, double offset = 0.0) {
    return {t, {origin_lat + (10.0 * t + offset) / deg_m, origin_lon}, 5.0, 10.0, 0.0};
}
double error_m(const dm::GpsEstimate& e, double t) {
    return std::hypot((e.pos.lat - origin_lat) * deg_m - 10.0*t,
                      (e.pos.lon - origin_lon) * deg_m * std::cos(origin_lat * 3.141592653589793 / 180));
}
bool finite_valid(const dm::GpsEstimate& e) {
    return e.valid && std::isfinite(e.t) && std::isfinite(e.pos.lat) && std::abs(e.pos.lat)<=90 &&
        std::isfinite(e.pos.lon) && std::abs(e.pos.lon)<=180 && std::isfinite(e.speedMps) && e.speedMps>=0 &&
        std::isfinite(e.headingDeg) && std::isfinite(e.accuracyM) && e.accuracyM>=0;
}
dm::GpsFilter settled() {
    dm::GpsFilter p;
    for (int i=0;i<=20;++i) p.update(fix(i));
    return p;
}
int fails=0, total=0;
void check(const std::string& id, bool ok, double observation=0.0) {
    ++total; if (!ok) ++fails;
    std::cout << id << "\t" << (ok?"PASS":"FAIL") << "\t" << std::setprecision(12) << observation << "\n";
}
}
int main() {
    auto unset=dm::GpsFilter{};
    check("GPS-001-no-fix-invalid", !unset.predict(1).valid);
    auto p=settled(); auto e=p.last();
    check("GPS-002-nominal-position",finite_valid(e)&&error_m(e,20)<=10,error_m(e,20));
    check("GPS-003-nominal-speed",finite_valid(e)&&std::abs(e.speedMps-10)<=1,e.speedMps);
    check("GPS-004-nominal-tracked",e.track==dm::TrackState::Tracked);
    e=p.update(fix(21,500));
    check("GPS-005-isolated-jump",finite_valid(e)&&error_m(e,21)<=50,error_m(e,21));
    p=settled(); e=p.predict(80);
    check("GPS-006-outage-held",finite_valid(e)&&e.track==dm::TrackState::Held&&e.coasting,e.acceptedAgeS);
    p=settled(); e=p.update(fix(19));
    check("GPS-007-older-than-accepted",finite_valid(e)&&e.t>=20&&error_m(e,20)<=10,e.t);
    p=settled(); e=p.predict(30); e=p.predict(25);
    check("GPS-008-predict-monotonic",finite_valid(e)&&e.t>=30,e.t);
    const double nan=std::numeric_limits<double>::quiet_NaN(), inf=std::numeric_limits<double>::infinity();
    for (int k=0;k<4;k++) {
        auto bad=fix(1);
        if(k==0) bad.pos.lat=nan;
        if(k==1) bad.pos.lon=inf;
        if(k==2) bad.pos.lat=91;
        if(k==3) bad.t=nan;
        dm::GpsFilter fresh;
        e=fresh.update(bad);
        check("GPS-009-invalid-first-"+std::to_string(k),!e.valid);
        p=settled();
        bad.t=k==3?nan:21;
        e=p.update(bad);
        check("GPS-010-invalid-after-lock-"+std::to_string(k),finite_valid(e)&&error_m(e,e.t)<=50,e.t);
    }
    for(int k=0;k<3;k++) {
        auto bad=fix(21);
        if(k==0) bad.accuracyM=-1;
        if(k==1) bad.speedMps=inf;
        if(k==2) bad.bearingDeg=inf;
        p=settled(); e=p.update(bad);
        check("GPS-011-malformed-optional-"+std::to_string(k),finite_valid(e)&&error_m(e,21)<=50,e.speedMps);
    }
    // Fresh, finite, but multi-day future timestamp can poison state; check bounded
    // position only in a UK-specific realistic timeline, and do not assume epoch.
    p=settled(); e=p.predict(80); e=p.update(fix(81));
    check("GPS-012-single-fix-after-outage-not-tracked",finite_valid(e)&&e.track!=dm::TrackState::Tracked,static_cast<int>(e.track));
    // Compound fault: receiver rejects a 500 m position jump but also supplies
    // a plausible-in-isolation (physically implausible over one second) 80 m/s
    // reverse Doppler reading. The provisional envelope allows 15 m/s change
    // in one second; this is a robustness target, not a legal speed threshold.
    p=settled();
    auto compound=fix(21,500); compound.speedMps=80; compound.bearingDeg=180;
    e=p.update(compound);
    check("GPS-013-compound-fault-speed",finite_valid(e)&&std::abs(e.speedMps-10)<=15,e.speedMps);
    check("GPS-014-compound-fault-position",finite_valid(e)&&error_m(e,21)<=50,error_m(e,21));
    e=p.predict(22);
    check("GPS-015-compound-fault-next-position",finite_valid(e)&&error_m(e,22)<=50,error_m(e,22));
    std::cout<<"TOTAL\t"<<total<<"\tFAIL\t"<<fails<<"\n";
    return fails?1:0;
}
