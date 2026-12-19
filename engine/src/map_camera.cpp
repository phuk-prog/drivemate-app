#include "dm/map_camera.hpp"
#include <algorithm>
#include <cmath>
#include <numbers>
#include <stdexcept>

namespace dm::map {
namespace { constexpr double pi = std::numbers::pi; }
XY mercator(LatLon p) {
  if (!std::isfinite(p.lat) || !std::isfinite(p.lon) || std::abs(p.lon)>180 || std::abs(p.lat)>90)
    throw std::invalid_argument("Invalid map position");
  const double r = std::clamp(p.lat, -85.05112878, 85.05112878)*pi/180;
  return {(p.lon+180)/360, (1-std::asinh(std::tan(r))/pi)/2};
}
LatLon latLon(XY p) { return {std::atan(std::sinh(pi*(1-2*p.y)))*180/pi, p.x*360-180}; }
Pose smoothPose(Pose previous, Pose target, double dt) {
  auto a=mercator(previous.centre),b=mercator(target.centre);
  if(!std::isfinite(previous.bearing)||!std::isfinite(target.bearing)||!std::isfinite(dt)||dt<0)
    throw std::invalid_argument("Invalid follow camera");
  if(distanceM(previous.centre,target.centre)>1000) return target;
  const double alpha=1-std::exp(-std::min(dt,1.0)/.14);
  double dx=b.x-a.x;dx-=std::round(dx);
  a.x+=dx*alpha;a.y+=(b.y-a.y)*alpha;
  a.x-=std::floor(a.x);
  const double turn=std::remainder(target.bearing-previous.bearing,360);
  double heading=std::fmod(previous.bearing+turn*alpha+720,360);
  return {latLon(a),heading};
}
Camera::Camera(LatLon centre, double zoom, double bearing, double pitch, double width, double height, double anchor)
    : centre_(mercator(centre)) {
  if (!std::isfinite(zoom)||!std::isfinite(bearing)||!std::isfinite(pitch)||!std::isfinite(width)||
      !std::isfinite(height)||!std::isfinite(anchor)||width<=0||height<=0)
    throw std::invalid_argument("Invalid map camera");
  scale_=256*std::exp2(std::clamp(zoom,0.0,22.0));
  const double b=bearing*pi/180, p=std::clamp(pitch,0.0,60.0)*pi/180;
  cosB_=std::cos(b); sinB_=std::sin(b); cosP_=std::cos(p); sinP_=std::sin(p);
  width_=width; height_=height; anchor_=std::clamp(anchor,.2,.85);
  focal_=height*1.2; metresPerPixel_=40075016.686*std::cos(centre.lat*pi/180)/scale_;
}
ScreenPoint Camera::project(XY p, double heightM) const {
  double dx=p.x-centre_.x; dx-=std::round(dx); // across the date line
  dx*=scale_;
  const double dy=(p.y-centre_.y)*scale_, x=cosB_*dx+sinB_*dy, y=-sinB_*dx+cosB_*dy;
  const double z=heightM/metresPerPixel_;
  const double depth=focal_-y*sinP_-z*cosP_;
  if (!std::isfinite(depth)||depth<focal_*.05) return {};
  const double k=focal_/depth;
  const double sx=width_/2+x*k, sy=height_*anchor_+(y*cosP_-z*sinP_)*k;
  return {sx,sy,std::isfinite(sx)&&std::isfinite(sy)};
}
XY Camera::ground(double sx, double sy) const {
  const double yy=sy-height_*anchor_;
  const double den=focal_*cosP_+yy*sinP_;
  if (!std::isfinite(sx)||!std::isfinite(sy)||den<=focal_*.01)
    throw std::invalid_argument("Map point is above horizon");
  const double y=yy*focal_/den, x=(sx-width_/2)*(focal_-y*sinP_)/focal_;
  return {centre_.x+(cosB_*x-sinB_*y)/scale_, centre_.y+(sinB_*x+cosB_*y)/scale_};
}
} // namespace dm::map
