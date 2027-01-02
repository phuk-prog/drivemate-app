// s2 CORE WAYS SIDE N SEED : route planning as the app does it
#include <sys/resource.h>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <map>
#include <random>
#include <set>
#include "dm/guidance.hpp"
#include "dm/navigator.hpp"
#include "dm/roadside.hpp"
#include "dm/route_summary.hpp"
#include "dm/routing_core.hpp"
#include "dm/way_tags.hpp"
using namespace dm; using C=std::chrono::steady_clock;
static double ms(C::time_point t){return std::chrono::duration<double,std::milli>(C::now()-t).count();}
static long rss(){std::ifstream f("/proc/self/status");std::string l;while(std::getline(f,l))if(l.rfind("RssAnon",0)==0)return std::stol(l.substr(8));return 0;}
int main(int c,char**v){auto core=RoutingCore::open(v[1]);auto w=WayTagsFile::open(v[2]);auto sd=Roadside::read(v[3]);int N=atoi(v[4]);std::mt19937 g(atoi(v[5]));
 struct K{const char*n;double a,b;};for(K k:{K{"local",3,16},K{"regional",45,160},K{"national",160,400},K{"long",480,1100}}){
  std::vector<double>t3,t1;int done=0,none=0;rusage r0;getrusage(RUSAGE_SELF,&r0);long m0=rss();int tries=0;
  while(done<N&&tries<N*400){++tries;LatLon a,b;if(!core->roadPoint(g()%core->segmentCount(),&a))continue;
   if(k.b<200){double d=(k.a+(k.b-k.a)*(g()%1000)/1000)*1000;b=destination(a,g()%360,d);}else if(!core->roadPoint(g()%core->segmentCount(),&b))continue;
   double km=distanceM(a,b)/1000;if(km<k.a||km>k.b)continue;
   try{RouteOptions o;o.wanted=3;auto t=C::now();auto r=core->routes(a,b,o);for(auto&x:r)summarizeRoute(x,*w,{1.0,1.0,600},{},&sd);double tt=ms(t);o.wanted=1;t=C::now();auto q=core->routes(a,b,o).front();t1.push_back(ms(t));t3.push_back(tt);++done;
    if(r.front().endShortM>2000||r.front().startShortM>2000)continue; // in the sea or on a moor
    // By way of a place beside its middle: never quicker than the best way without it.
    RouteOptions p;p.wanted=1;LatLon mid=destination(q.points[q.points.size()/2],g()%360,q.metres*0.05);auto x=core->routes(a,mid,p).front();auto y=core->routes(mid,b,p).front();
    double gain=q.seconds-(x.seconds+y.seconds);if(gain>5&&distanceM(x.points.back(),y.points.front())<5)printf("QUICKER\t%s\t%.0f s of %.0f\t%.5f,%.5f\t%.5f,%.5f\tvia %.5f,%.5f\n",k.n,gain,q.seconds,a.lat,a.lon,b.lat,b.lon,x.points.back().lat,x.points.back().lon);
    std::map<int64_t,int>seen;int twice=0;for(size_t i=0;i<q.nodeIds.size();++i)if(q.nodeIds[i]>0){auto[it,f]=seen.try_emplace(q.nodeIds[i],int(i));if(!f&&int(i)-it->second>1)++twice;}
    double crow=distanceM(q.points.front(),q.points.back());if(twice)printf("TWICE\t%s\t%d\t%.5f,%.5f\t%.5f,%.5f\n",k.n,twice,a.lat,a.lon,b.lat,b.lon);
    if(crow>2000&&q.metres/crow>3)printf("LONG\t%s\t%.1f x\t%.1f km\t%.5f,%.5f\t%.5f,%.5f\n",k.n,q.metres/crow,q.metres/1000,a.lat,a.lon,b.lat,b.lon);
    for(size_t i=1;i+1<q.nodeIds.size();++i)if(q.nodeIds[i-1]>0&&q.nodeIds[i-1]==q.nodeIds[i+1])printf("BACK\t%s\t%.5f,%.5f\n",k.n,q.points[i].lat,q.points[i].lon);
   }catch(const RoutingError&e){++none;printf("NONE\t%s\t%s\t%.5f,%.5f\t%.5f,%.5f\n",k.n,e.what(),a.lat,a.lon,b.lat,b.lon);}}
  auto p=[](std::vector<double>x,double q){std::sort(x.begin(),x.end());return x[size_t(q*(x.size()-1)+.5)];};
  printf("TIME\t%s\tn %d\tone p50 %.1f p95 %.1f max %.1f\twith others p50 %.1f p95 %.1f p99 %.1f max %.1f\tno route %d\tmemory +%ld KB\n",k.n,done,p(t1,.5),p(t1,.95),p(t1,1),p(t3,.5),p(t3,.95),p(t3,.99),p(t3,1),none,rss()-m0);fflush(stdout);}
 // stops
 std::vector<double>add,chg,rem;for(int i=0;i<N;){LatLon a;if(!core->roadPoint(g()%core->segmentCount(),&a))continue;LatLon b=destination(a,g()%360,5000+g()%40000);try{Navigator n(*core,*w);n.setRoadside(&sd);std::string e;if(!n.start(a,b,NAN,&e)||n.route().metres<3000)continue;++i;auto&P=n.route().points;LatLon s=destination(P[P.size()/2],g()%360,g()%1500),s2=destination(P[P.size()/3],g()%360,g()%1500);
  auto t=C::now();if(n.addStop(s,a,NAN,&e))add.push_back(ms(t));t=C::now();if(n.setStops({s2},a,NAN,&e))chg.push_back(ms(t));t=C::now();if(n.setStops({},a,NAN,&e))rem.push_back(ms(t));}catch(...){}}
 for(auto[n,x]:{std::pair{"add",&add},{"change",&chg},{"remove",&rem}}){std::sort(x->begin(),x->end());printf("STOP\t%s\tn %zu\tp50 %.1f p95 %.1f max %.1f\n",n,x->size(),(*x)[x->size()/2],(*x)[size_t(.95*(x->size()-1))],x->back());}}
