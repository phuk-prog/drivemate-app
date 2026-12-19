#include "check.hpp"
#include "dm/map_camera.hpp"
#include "dm/map_tile.hpp"
#include <limits>
#include <stdexcept>
#include <fstream>
#include <iterator>
using namespace dm::map;
namespace {
using Bytes=std::vector<uint8_t>;
void var(Bytes& b,uint64_t n) {while(n>=128) {b.push_back(uint8_t(n)|128);n>>=7;}b.push_back(uint8_t(n));}
void field(Bytes& b,int key,const Bytes& value) {var(b,key);var(b,value.size());b.insert(b.end(),value.begin(),value.end());}
Bytes text(const char* s) {std::string t(s);return {t.begin(),t.end()};}
Bytes tile(bool polygon=false,bool hole=false) {
  Bytes g;for(auto n: {9,0,0,18,8192,0,0,8192}) var(g,n);
  if(polygon) var(g,15);
  if(hole) for(auto n:{9,2047,2047,18,0,2048,2048,0,15}) var(g,n);
  Bytes f;var(f,24);var(f,polygon?3:2);field(f,34,g);
  Bytes l;field(l,10,text(polygon?"water":"streets"));field(l,18,f);var(l,40);var(l,4096);var(l,120);var(l,2);
  Bytes t;field(t,26,l);return t;
}
bool rejects(const Bytes& b) {try {decodeTile(b,0,0,0);return false;}catch(const std::runtime_error&) {return true;}}
}
TEST(map_camera_heading_and_perspective) {
  dm::LatLon at{51.45,-2.58};
  auto p=mercator(at);Camera c(at,17,90,45,1080,1920);
  auto car=c.project(p);CHECK_NEAR(car.x,540,1e-7);CHECK_NEAR(car.y,1920*.72,1e-7);
  auto ahead=c.project(mercator(dm::destination(at,90,100)));
  CHECK(ahead.visible);CHECK(ahead.y<car.y);CHECK_NEAR(ahead.x,car.x,.1);
  CHECK(c.project(p,20).y<car.y);
  for(auto bearing:{0.,90.,179.,270.}) for(auto pitch:{0.,45.,60.}) {
    Camera camera(at,16,bearing,pitch,1080,1920);
    for(auto screen: {XY{100,400},XY{700,1400},XY{540,900}}) {
      auto result=camera.project(camera.ground(screen.x,screen.y));
      CHECK(result.visible);CHECK_NEAR(result.x,screen.x,1e-6);CHECK_NEAR(result.y,screen.y,1e-6);
    }
  }
}
TEST(map_camera_wrap_and_reject_nonfinite) {
  Camera c({0,179.999},18,0,0,1000,1000);
  CHECK(std::abs(c.project(mercator({0,-179.999})).x-500)<1000);
  bool rejected=false;
  try {Camera bad({51,0},std::numeric_limits<double>::quiet_NaN(),0,0,100,100);}catch(const std::invalid_argument&) {rejected=true;}
  CHECK(rejected);
  CHECK_NEAR(latLon(mercator({51.5,-.12})).lat,51.5,1e-9);
}
TEST(map_follow_heading_wrap_and_position_correction) {
  Pose initial{{51.45,-2.58},359},target{{51.4501,-2.5801},1};
  auto next=smoothPose(initial,target,.1);
  CHECK(next.centre.lat>initial.centre.lat&&next.centre.lat<target.centre.lat);
  CHECK(next.bearing>359||next.bearing<1); // shortest turn crosses north
  for(int i=0;i<120;++i) next=smoothPose(next,target,1./60);
  CHECK_NEAR(next.centre.lat,target.centre.lat,1e-8);CHECK_NEAR(next.bearing,target.bearing,.01);
  CHECK_NEAR(smoothPose(initial,{{55,-3},100},.01).centre.lat,55,1e-10);
}
TEST(map_mvt_line_and_polygon_hole) {
  auto roads=decodeTile(tile(),0,0,0);
  CHECK_EQ(roads.size(),size_t(1));CHECK_EQ(roads[0].kind,Kind::Street);
  CHECK_EQ(roads[0].points.size(),size_t(3));CHECK_NEAR(roads[0].points[1].x,1,1e-9);
  auto water=decodeTile(tile(true,true),1,1,0);
  CHECK_EQ(water.size(),size_t(1));CHECK_EQ(water[0].parts.size(),size_t(2));
  CHECK_EQ(water[0].parts[1],3);CHECK_EQ(water[0].type,3);
}
TEST(map_mvt_rejects_truncation_overflow_and_bad_commands) {
  auto t=tile();t.pop_back();CHECK(rejects(t));
  CHECK(rejects({26,255,255,255,255,127}));
  CHECK(rejects(Bytes(11,255)));
  // A polygon must end with ClosePath.
  Bytes f;var(f,24);var(f,3);field(f,34,{9,0,0,18,2,0,0,2});
  Bytes l;field(l,10,text("water"));field(l,18,f);Bytes bad;field(bad,26,l);CHECK(rejects(bad));
  CHECK(decodeTile({},0,0,0).empty());
  Bytes hugeGeometry;var(hugeGeometry,9);var(hugeGeometry,UINT64_MAX);var(hugeGeometry,0);
  Bytes feature;var(feature,24);var(feature,2);field(feature,34,hugeGeometry);
  Bytes layer;field(layer,10,text("streets"));field(layer,18,feature);Bytes extreme;field(extreme,26,layer);
  CHECK(rejects(extreme)); // signed-minimum delta must reject without overflowing abs()
}
TEST(map_real_bristol_tile) {
  std::ifstream input(DM_MAP_SAMPLE,std::ios::binary);
  CHECK(input.good());
  Bytes bytes((std::istreambuf_iterator<char>(input)),{});
  auto features=decodeTile(bytes,14,8074,5452);
  size_t roads=0,buildings=0,water=0,labels=0,points=0;
  Camera c({51.4491,-2.5813},17.5,270,45,1080,1920);
  for(const auto& f:features) {
    roads+=f.kind>=Kind::Path&&f.kind<=Kind::Motorway;
    buildings+=f.kind==Kind::Building;water+=f.kind==Kind::Water;
    labels+=f.kind==Kind::Label||f.kind==Kind::RoadLabel;
    for(auto p:f.points) {auto s=c.project(p);if(s.visible) {CHECK(std::isfinite(s.x));CHECK(std::isfinite(s.y));}++points;}
  }
  CHECK(roads>10);CHECK(buildings>10);CHECK(water>0);CHECK(labels>0);CHECK(points>1000);
  std::cout<<"Bristol real tile: "<<roads<<" roads, "<<buildings<<" buildings, "<<labels<<" labels, "<<points<<" vertices\n";
}
