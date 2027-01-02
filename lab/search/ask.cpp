// s8 SEARCH CORE WAYS < q.tsv > answers.tsv   how q lat lon name tlat tlon
#include <chrono>
#include <cmath>
#include <cstdio>
#include <iostream>
#include <sstream>
#include "dm/search/search_index.hpp"
#include "dm/routing_core.hpp"
#include "dm/way_tags.hpp"
using namespace dm; using C=std::chrono::steady_clock;
static double ms(C::time_point t){return std::chrono::duration<double,std::milli>(C::now()-t).count();}
int main(int c,char**v){auto ix=search::SearchIndex::open(v[1]);auto core=RoutingCore::open(v[2]);auto w=WayTagsFile::open(v[3]);std::vector<const search::SearchIndex*> all{ix.get()};std::string l;int id=0;
while(std::getline(std::cin,l)){std::vector<std::string>f;std::stringstream s(l);for(std::string x;std::getline(s,x,'\t');)f.push_back(x);LatLon at{std::stod(f[2]),std::stod(f[3])};
 double a=-1,b=-1;std::vector<search::Result>r;std::string extra;
 if(f[0]=="nearby"){auto t=C::now();r=ix->nearby({f[1]},at,10000,20);a=ms(t);}
 else if(f[0]=="reverse"){auto t=C::now();RoutingCore::NearRoad q,best;best.distanceM=1e9;for(int k=0;k<6;++k)if(core->nearestRoad(at,k*30.0,25.0,&q)&&q.distanceM<best.distanceM)best=q;std::string n;if(best.distanceM<1e8)if(auto*g=w->way(best.way)){n=g->get("name");if(n.empty())n=g->get("ref");}auto p=ix->nearestPlace(at);a=ms(t);extra=n+"|"+p;}
 else{auto t=C::now();r=search::searchAll(all,f[1],at,25);a=ms(t);t=C::now();auto z=search::searchAll(all,f[1],at,25);b=ms(t);
  if(f[0]=="exact"&&!r.empty()&&id%10==0){t=C::now();auto y=search::searchAll(all,f[1],at,25);double d=-1;try{RouteOptions o;o.wanted=3;core->routes(at,y[0].pos,o);d=ms(t);}catch(...){}extra=std::to_string(d)+"|"+std::to_string(distanceM(at,y[0].pos));}}
 printf("Q\t%d\t%.3f\t%.3f\t%s\n",id,a,b,extra.c_str());for(size_t k=0;k<r.size();++k)printf("R\t%d\t%zu\t%s\t%.6f\t%.6f\t%s\t%s\n",id,k+1,search::kindName(r[k].kind),r[k].pos.lat,r[k].pos.lon,r[k].name.c_str(),r[k].context.c_str());++id;}}
