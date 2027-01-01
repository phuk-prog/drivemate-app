// Stage 05.02 fresh synthetic GPS -> native RouteMatcher integration.
// The route and actual motion are independent mathematical coordinates.
#include "dm/gps_filter.hpp"
#include "dm/route_matcher.hpp"
#include <algorithm>
#include <cmath>
#include <iomanip>
#include <iostream>
#include <string>

constexpr double metresPerLat=111195.0, lat0=51.5, lon0=-0.12;
const double metresPerLon=metresPerLat*std::cos(lat0*3.141592653589793/180.0);
dm::LatLon position(double north,double east=0) { return {lat0+north/metresPerLat,lon0+east/metresPerLon}; }
dm::GpsFix fix(double t,double north,double east=0,double speed=10,double bearing=0){return {t,position(north,east),5,speed,bearing};}
struct Trial {
    dm::RouteLine line{{position(0),position(300),position(600),position(900)}};
    dm::GpsFilter gps;
    dm::RouteMatcher matcher{line};
    dm::RouteMatch feed(dm::GpsFix f){return matcher.update(gps.update(f));}
    dm::RouteMatch predict(double t){return matcher.update(gps.predict(t));}
    void setup(){ for(int t=0;t<=20;t++)feed(fix(t,10*t));}
};
int failed=0,count=0;
void check(const std::string& id,bool good,double value){
    ++count;if(!good)++failed;
    std::cout<<id<<"\t"<<(good?"PASS":"FAIL")<<"\t"<<std::setprecision(12)<<value<<"\n";
}
int main(){
    Trial normal; normal.setup(); auto m=normal.matcher.last();
    check("MATCH-001-straight-route-progress",std::abs(m.alongM-200)<=10,std::abs(m.alongM-200));
    check("MATCH-002-straight-route-no-false-departure",m.onRoute&&!m.leftRoute,m.alongM);
    // Our platform-neutral target of 30 m track error under the injected
    // short faults is an initial synthetic target, not a hardware standard.
    Trial fault; fault.setup(); auto a=fault.feed(fix(21,710,0,80,180));
    auto b=fault.feed(fix(22,720,0,80,180));
    check("MATCH-003-single-compound-route-progress",std::abs(a.alongM-210)<=30,std::abs(a.alongM-210));
    check("MATCH-004-double-compound-route-progress",std::abs(b.alongM-220)<=30,std::abs(b.alongM-220));
    check("MATCH-005-compound-no-false-departure",a.onRoute&&b.onRoute&&!a.leftRoute&&!b.leftRoute,b.onRoute?1:0);
    auto c=fault.feed(fix(23,230));
    check("MATCH-006-recovery-progress",std::abs(c.alongM-230)<=30,std::abs(c.alongM-230));
    Trial departure;departure.setup();int detection=-1;
    for(int t=21;t<=32;t++){
        auto d=departure.feed(fix(t,200,10*(t-20),10,90));
        if(d.leftRoute&&detection<0)detection=t-20;
    }
    check("MATCH-007-genuine-departure-detected",detection>0&&detection<=10,detection);
    Trial jitter; jitter.setup(); bool falseLeave=false; double maxError=0;
    for(int t=21;t<=40;t++){
        auto d=jitter.feed(fix(t,10*t,(t%2?5:-5)));
        falseLeave|=d.leftRoute||!d.onRoute; maxError=std::max(maxError,std::abs(d.alongM-10*t));
    }
    check("MATCH-008-jitter-no-false-departure",!falseLeave,maxError);
    Trial outage; outage.setup(); bool outageLeave=false; double low=1e9,high=-1;
    for(int t=21;t<=135;t++){
        auto d=outage.predict(t);
        outageLeave|=d.leftRoute;low=std::min(low,d.alongM);high=std::max(high,d.alongM);
    }
    check("MATCH-009-outage-progress-within-route",low>=0&&high<=901,high);
    check("MATCH-010-outage-no-false-departure",!outageLeave,high);
    std::cout<<"TOTAL\t"<<count<<"\tFAIL\t"<<failed<<"\n";
    return failed?1:0;
}
