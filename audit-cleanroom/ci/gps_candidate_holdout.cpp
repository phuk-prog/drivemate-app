// Fresh protection cases: preserve plausible Doppler, braking and real recovery.
#include "dm/gps_filter.hpp"
#include <cmath>
#include <iostream>
constexpr double m=111195.0;
dm::GpsFix fix(double t,double offset=0,double speed=10,double bearing=0) {
    return {t,{51.5+(10*t+offset)/m,-0.12},5,speed,bearing};
}
dm::GpsFilter settled(){
    dm::GpsFilter f;
    for(int i=0;i<=20;i++) f.update(fix(i));
    return f;
}
int fail=0,total=0;
void check(const char* id,bool pass,double value){
    ++total; if(!pass)++fail;
    std::cout<<id<<"\t"<<(pass?"PASS":"FAIL")<<"\t"<<value<<"\n";
}
int main(){
    auto f=settled();
    auto e=f.update(fix(21,500,12,0));
    check("HOLD-001-good-Doppler-on-position-outlier",e.valid&&e.speedMps>=11&&e.speedMps<=13,e.speedMps);
    f=settled(); e=f.update(fix(21,500,0,0));
    check("HOLD-002-emergency-braking-on-position-outlier",e.valid&&e.speedMps<2,e.speedMps);
    f=settled(); e=f.update(fix(21,0,12,0));
    check("HOLD-003-normal-acceleration",e.valid&&e.speedMps>=11&&e.speedMps<=13,e.speedMps);
    f=settled(); e=f.update(fix(21,500,10,30));
    check("HOLD-004-plausible-course-change-on-position-outlier",e.valid&&e.headingDeg>15&&e.headingDeg<45,e.headingDeg);
    f=settled(); f.predict(80);
    for(int i=81;i<=85;i++) e=f.update(fix(i));
    check("HOLD-005-recover-after-gap",e.valid&&e.track==dm::TrackState::Tracked,static_cast<int>(e.track));
    f=settled(); e=f.update(fix(21,500,80,180)); e=f.update(fix(22,500,80,180));
    double error=std::abs((e.pos.lat-51.5)*m-220);
    check("HOLD-006-two-compound-faults-speed",e.valid&&std::abs(e.speedMps-10)<=15,e.speedMps);
    check("HOLD-007-two-compound-faults-position",e.valid&&error<=50,error);
    f=settled(); e=f.update(fix(21,500,80,180)); e=f.update(fix(22));
    check("HOLD-008-good-sample-after-compound-fault",e.valid&&std::abs(e.speedMps-10)<=2,e.speedMps);
    std::cout<<"TOTAL\t"<<total<<"\tFAIL\t"<<fail<<"\n";
    return fail?1:0;
}
