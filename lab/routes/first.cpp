#include <sys/resource.h>
#include <chrono>
#include <cstdio>
#include "dm/routing_core.hpp"
#include "dm/way_tags.hpp"
#include "dm/guidance.hpp"
using namespace dm;
static long flt(){rusage r;getrusage(RUSAGE_SELF,&r);return r.ru_majflt;}
int main(int c,char**v){auto t=std::chrono::steady_clock::now();auto el=[&]{return std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-t).count();};auto core=RoutingCore::open(v[1]);auto w=WayTagsFile::open(v[2]);printf("open %.0f ms, %ld reads\n",el(),flt());LatLon a{53.469,-2.287};for(auto b:{LatLon{53.513,-2.339},LatLon{53.8008,-1.5491},LatLon{51.5074,-.1278},LatLon{57.4778,-4.2247}}){t=std::chrono::steady_clock::now();long f=flt();RouteOptions o;o.wanted=3;auto r=core->routes(a,b,o);auto g=buildGuidance(r.front(),*w,b);printf("%.0f km: %.0f ms, %ld reads from disk\n",r.front().metres/1000,el(),flt()-f);}}
