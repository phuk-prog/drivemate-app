#include <cstdio>
#include <map>
#include "dm/routing_core.hpp"
#include "dm/way_tags.hpp"
using namespace dm;
int main(int c,char**v){auto core=RoutingCore::open(v[1]);auto w=WayTagsFile::open(v[2]);char l[400];while(fgets(l,400,stdin)){LatLon a,b;if(sscanf(l,"%lf,%lf %lf,%lf",&a.lat,&a.lon,&b.lat,&b.lon)!=4)continue;RouteOptions o;auto q=core->routes(a,b,o).front();std::map<int64_t,int>s;for(size_t j=0;j<q.nodeIds.size();++j){auto n=q.nodeIds[j];if(n<=0)continue;auto[it,f]=s.try_emplace(n,int(j));if(f)continue;int i=it->second;if(int(j)-i<2)continue;
 double m=0;for(int k=i;k<int(j);++k)m+=distanceM(q.points[k],q.points[k+1]);auto nm=[&](int64_t x){auto*t=w->way(x);return t?t->get("name")+"/"+t->get("highway")+(t->get("junction").empty()?"":"/ring"):std::string("?");};
 if(i==0||j+1>=q.nodeIds.size()){printf("END\t%.0f\n",m);break;}
 printf("LOOP\t%lld\t%lld\t%lld\t%.0f m %.0f s\tof %zu from start %d\t%.5f,%.5f\tturn %.0f\t%s > %s\n",(long long)n,(long long)q.ways[i-1],(long long)q.ways[j],m,q.elapsedS[j]-q.elapsedS[i],q.nodeIds.size(),i,q.points[i].lat,q.points[i].lon,bearingDiffDeg(bearingDeg(q.points[i-1],q.points[i]),bearingDeg(q.points[j],q.points[j+1])),nm(q.ways[i-1]).c_str(),nm(q.ways[j]).c_str());break;}}}
