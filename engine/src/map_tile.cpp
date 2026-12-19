#include "dm/map_tile.hpp"
#include <algorithm>
#include <bit>
#include <cmath>
#include <map>
#include <stdexcept>
#include <string_view>

namespace dm::map {
namespace {
constexpr size_t maxBytes=16*1024*1024, maxVertices=240000, maxFeatures=64000;
[[noreturn]] void bad() { throw std::runtime_error("Map tile is damaged or exceeds the display budget"); }
struct Wire {
  std::span<const uint8_t> data;
  size_t pos=0;
  bool more() const { return pos<data.size(); }
  uint64_t var() {
    uint64_t n=0;
    for (int i=0;i<10;++i) {
      if (!more()) bad();
      auto b=data[pos++];
      if(i==9&&(b&254)) bad();
      n|=uint64_t(b&127)<<(7*i);
      if (!(b&128)) return n;
    }
    bad();
  }
  Wire sub() {
    const auto n=var(); if(n>data.size()-pos) bad();
    Wire w{data.subspan(pos,size_t(n))}; pos+=size_t(n); return w;
  }
  uint64_t fixed(size_t n) {
    if(n>data.size()-pos) bad();
    uint64_t v=0; for(size_t i=0;i<n;++i) v|=uint64_t(data[pos++])<<(8*i); return v;
  }
  std::string text() { auto w=sub(); if(w.data.size()>4096) bad(); return {reinterpret_cast<const char*>(w.data.data()),w.data.size()}; }
  void skip(int t) { switch(t) { case 0:var();break;case 1:fixed(8);break;case 2:sub();break;case 5:fixed(4);break;default:bad(); } }
};
int64_t zig(uint64_t n) { return int64_t(n>>1)^-int64_t(n&1); }
std::string value(Wire w) {
  std::string s;
  while(w.more()) {
    auto k=w.var();
    switch(k) {
      case 10:s=w.text();break;
      case 21:s=std::to_string(std::bit_cast<float>(uint32_t(w.fixed(4))));break;
      case 25:s=std::to_string(std::bit_cast<double>(w.fixed(8)));break;
      case 32:case 40:s=std::to_string(w.var());break;
      case 48:s=std::to_string(zig(w.var()));break;
      case 56:s=w.var()?"true":"false";break;
      default:w.skip(int(k&7));
    }
  } return s;
}
bool oneOf(std::string_view v,std::initializer_list<std::string_view> options) {
  return std::find(options.begin(),options.end(),v)!=options.end();
}
Kind road(std::string_view s) {
  if(s.starts_with("motorway")||s.starts_with("trunk")) return Kind::Motorway;
  if(s.starts_with("primary")||s.starts_with("secondary")||s.starts_with("tertiary")) return Kind::MainRoad;
  if(oneOf(s,{"path","footway","cycleway","track","service","steps","pedestrian","bridleway"})) return Kind::Path;
  return Kind::Street;
}
void layer(Wire w,int z,int tx,int ty,std::vector<Feature>& out,size_t& count,size_t& vertices) {
  std::string name; uint64_t extent=4096,version=1;
  std::vector<std::string> keys,values;
  std::vector<Wire> rows;
  while(w.more()) {
    auto k=w.var();
    switch(k) {
      case 10:name=w.text();break;
      case 18:rows.push_back(w.sub());break;
      case 26:keys.push_back(w.text());break;
      case 34:values.push_back(value(w.sub()));break;
      case 40:extent=w.var();break;
      case 120:version=w.var();break;
      default:w.skip(int(k&7));
    }
    if(rows.size()>maxFeatures||keys.size()>10000||values.size()>20000) bad();
  }
  if(extent<1||extent>65536||version<1||version>2) bad();
  if(!oneOf(name,{"streets","roads","transportation","transportation_name","street_labels","buildings","building","land","earth","landcover","landuse","park","water_polygons","water_lines","water","waterway","railways","place_labels","place"})) return;
  count+=rows.size(); if(count>maxFeatures) bad();
  for(auto f:rows) {
    Wire tags{},geom{}; uint64_t type=0;
    while(f.more()) {
      auto k=f.var();
      switch(k) { case 18:tags=f.sub();break;case 24:type=f.var();break;case 34:geom=f.sub();break;default:f.skip(int(k&7)); }
    }
    if(type<1||type>3||geom.data.empty()) continue;
    std::map<std::string,std::string> t;
    while(tags.more()) {
      auto a=tags.var(),b=tags.var(); if(a>=keys.size()||b>=values.size()) bad(); t[keys[a]]=values[b];
    }
    auto get=[&](const char* a,const char* b="") { auto i=t.find(a);if(i==t.end()) i=t.find(b);return i==t.end()?std::string():i->second; };
    const auto cls=get("kind","class");
    Feature s; s.type=int(type);s.name=get("name","ref");if(s.name.size()>240) s.name.clear();
    if(oneOf(name,{"streets","roads","transportation"})&&type==2) {
      if(oneOf(cls,{"ferry","aerialway","gondola"})) continue;
      s.kind=oneOf(cls,{"rail","transit","light_rail","tram","subway"})?Kind::Rail:road(cls);
    } else if(oneOf(name,{"transportation_name","street_labels"})&&type==2) s.kind=Kind::RoadLabel;
    else if(oneOf(name,{"buildings","building"})&&type==3) {
      s.kind=Kind::Building;
      try { s.heightM=std::stod(get("height","render_height")); } catch(const std::exception&) {s.heightM=0;}
      if(!std::isfinite(s.heightM)) s.heightM=0;
      s.heightM=std::clamp(s.heightM,0.0,150.0);
    } else if(oneOf(name,{"land","earth","landcover","landuse","park"})&&type==3) {
      s.kind=(name=="park"||oneOf(cls,{"park","grass","wood","forest","scrub","meadow","recreation_ground","pitch","nature_reserve","grassland"}))?Kind::Green:Kind::Land;
    } else if(oneOf(name,{"water_polygons","water_lines","water","waterway"})&&type>=2) s.kind=Kind::Water;
    else if(name=="railways"&&type==2) s.kind=Kind::Rail;
    else if(oneOf(name,{"place_labels","place"})&&type==1) s.kind=Kind::Label;
    else continue;
    s.bridge=oneOf(get("bridge","brunnel"),{"yes","true","1","bridge"});
    s.tunnel=oneOf(get("tunnel","brunnel"),{"yes","true","1","tunnel"});
    int64_t x=0,y=0; size_t start=0; bool open=false,closed=false;
    const double n=std::exp2(z);
    while(geom.more()) {
      auto command=geom.var(), id=command&7, times=command>>3;
      if(times<1||times>maxVertices) bad();
      if(id==7) {
        if(times!=1||type!=3||!open||closed||s.points.size()-start<3) bad();
        closed=true;
        continue;
      }
      if(id!=1&&id!=2) bad();
      if(id==2&&(!open||closed||type==1)) bad();
      if(id==1&&type!=1&&times!=1) bad();
      for(uint64_t i=0;i<times;++i) {
        if(id==1) {
          if(type==3&&open&&!closed) bad();
          if(type==2&&open&&s.points.size()-start<2) bad();
          start=s.points.size();s.parts.push_back(int(start));open=true;closed=false;
        }
        auto dx=zig(geom.var()),dy=zig(geom.var());
        // Buffered tile geometry is allowed; bound cursor accumulation before adding.
        const auto limit=int64_t(extent)*16;
        if(dx < -limit || dx > limit || dy < -limit || dy > limit) bad();
        x+=dx;y+=dy;
        if(std::abs(x)>int64_t(extent)*16||std::abs(y)>int64_t(extent)*16||++vertices>maxVertices) bad();
        s.points.push_back({(tx+double(x)/extent)/n,(ty+double(y)/extent)/n});
      }
    }
    if((type==3&&!closed)||(type==2&&s.points.size()-start<2)) bad();
    if(!s.points.empty()) out.push_back(std::move(s));
  }
}
} // namespace
std::vector<Feature> decodeTile(std::span<const uint8_t> data,int z,int x,int y) {
  if(data.size()>maxBytes||z<0||z>22||x<0||y<0||x>=(1<<z)||y>=(1<<z)) bad();
  Wire w{data};std::vector<Feature> out;size_t count=0,vertices=0;
  while(w.more()) {auto k=w.var();if(k==26) layer(w.sub(),z,x,y,out,count,vertices);else w.skip(int(k&7));}
  return out;
}
} // namespace dm::map
