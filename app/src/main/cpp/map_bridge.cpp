#include <jni.h>
#include "dm/map_tile.hpp"
#include <limits>
#include <algorithm>
#include <cmath>

namespace {
void io(JNIEnv* e,const char* message) {e->ThrowNew(e->FindClass("java/io/IOException"),message);}
jstring utf8(JNIEnv* e,const std::string& s) {
  auto bytes=e->NewByteArray(static_cast<jsize>(s.size()));
  e->SetByteArrayRegion(bytes,0,static_cast<jsize>(s.size()),reinterpret_cast<const jbyte*>(s.data()));
  auto cls=e->FindClass("java/lang/String");
  auto charset=e->NewStringUTF("UTF-8");
  auto out=static_cast<jstring>(e->NewObject(cls,e->GetMethodID(cls,"<init>","([BLjava/lang/String;)V"),bytes,charset));
  e->DeleteLocalRef(bytes);e->DeleteLocalRef(cls);e->DeleteLocalRef(charset);return out;
}
}
extern "C" JNIEXPORT jobjectArray JNICALL Java_com_drivemate_app_map_MapEngine_decode(
    JNIEnv* e,jobject,jbyteArray raw,jint z,jint x,jint y) {
  try {
    const auto n=e->GetArrayLength(raw);
    if(n>16*1024*1024) {io(e,"Map tile exceeds display budget");return nullptr;}
    std::vector<uint8_t> data(n);e->GetByteArrayRegion(raw,0,n,reinterpret_cast<jbyte*>(data.data()));
    auto features=dm::map::decodeTile(data,z,x,y);
    auto cls=e->FindClass("com/drivemate/app/map/MapFeature");
    auto ctor=e->GetMethodID(cls,"<init>","(IIDLjava/lang/String;[D[IZZ)V");
    auto out=e->NewObjectArray(static_cast<jsize>(features.size()),cls,nullptr);
    for(size_t i=0;i<features.size();++i) {
      auto& f=features[i];std::vector<double> xy;xy.reserve(f.points.size()*2);
      for(auto p:f.points) {xy.push_back(p.x);xy.push_back(p.y);}
      auto coords=e->NewDoubleArray(static_cast<jsize>(xy.size()));
      e->SetDoubleArrayRegion(coords,0,static_cast<jsize>(xy.size()),xy.data());
      auto parts=e->NewIntArray(static_cast<jsize>(f.parts.size()));
      e->SetIntArrayRegion(parts,0,static_cast<jsize>(f.parts.size()),f.parts.data());
      auto name=utf8(e,f.name);
      auto obj=e->NewObject(cls,ctor,int(f.kind),f.type,f.heightM,name,coords,parts,f.bridge,f.tunnel);
      e->SetObjectArrayElement(out,static_cast<jsize>(i),obj);
      e->DeleteLocalRef(coords);e->DeleteLocalRef(parts);e->DeleteLocalRef(name);e->DeleteLocalRef(obj);
    }
    e->DeleteLocalRef(cls);return out;
  } catch(const std::exception& ex) {io(e,ex.what());return nullptr;}
}
extern "C" JNIEXPORT jfloatArray JNICALL Java_com_drivemate_app_map_MapEngine_project(
    JNIEnv* e,jobject,jdoubleArray raw,jdouble lat,jdouble lon,jdouble zoom,jdouble bearing,
    jdouble pitch,jint width,jint height,jdouble anchor) {
  try {
    auto n=e->GetArrayLength(raw);if(n%3!=0||n>1200000) {io(e,"Map frame exceeds display budget");return nullptr;}
    std::vector<double> xyz(n);e->GetDoubleArrayRegion(raw,0,n,xyz.data());
    dm::map::Camera c({lat,lon},zoom,bearing,pitch,width,height,anchor);
    std::vector<float> v;v.reserve(n/3*2);
    for(int i=0;i<n;i+=3) {
      auto p=c.project({xyz[i],xyz[i+1]},xyz[i+2]);
      const float nan=std::numeric_limits<float>::quiet_NaN();
      v.push_back(p.visible?float(p.x):nan);v.push_back(p.visible?float(p.y):nan);
    }
    auto out=e->NewFloatArray(static_cast<jsize>(v.size()));
    e->SetFloatArrayRegion(out,0,static_cast<jsize>(v.size()),v.data());return out;
  }catch(const std::exception& ex) {io(e,ex.what());return nullptr;}
}

extern "C" JNIEXPORT jintArray JNICALL Java_com_drivemate_app_map_MapEngine_cover(
    JNIEnv* e,jobject,jdouble lat,jdouble lon,jdouble zoom,jdouble bearing,jdouble pitch,
    jint width,jint height,jdouble anchor,jint sourceZoom) {
  try {
    dm::map::Camera c({lat,lon},zoom,bearing,pitch,width,height,anchor);
    double west=1,east=0,north=1,south=0;
    for(int ix=0;ix<3;++ix) for(int iy=0;iy<3;++iy) {
      auto p=c.ground(ix*width/2.0,iy*height/2.0);
      west=std::min(west,p.x);east=std::max(east,p.x);north=std::min(north,p.y);south=std::max(south,p.y);
    }
    int z=std::clamp(int(sourceZoom),0,22),a,b,u,v,n;
    do {
      n=1<<z;
      a=std::clamp(int(std::floor(west*n)),0,n-1);b=std::clamp(int(std::floor(east*n)),0,n-1);
      u=std::clamp(int(std::floor(north*n)),0,n-1);v=std::clamp(int(std::floor(south*n)),0,n-1);
      if(int64_t(b-a+1)*(v-u+1)<=36||z==0) break;
      --z;
    } while(true);
    std::vector<jint> result;
    for(int y=u;y<=v;++y) for(int x=a;x<=b;++x) {result.push_back(z);result.push_back(x);result.push_back(y);}
    auto out=e->NewIntArray(static_cast<jsize>(result.size()));
    e->SetIntArrayRegion(out,0,static_cast<jsize>(result.size()),result.data());return out;
  }catch(const std::exception& ex) {io(e,ex.what());return nullptr;}
}
extern "C" JNIEXPORT jdoubleArray JNICALL Java_com_drivemate_app_map_MapEngine_smooth(
    JNIEnv* e,jobject,jdoubleArray previous,jdoubleArray target,jdouble dt) {
  try {
    if(e->GetArrayLength(previous)!=3||e->GetArrayLength(target)!=3) {io(e,"Invalid map pose");return nullptr;}
    double a[3],b[3];e->GetDoubleArrayRegion(previous,0,3,a);e->GetDoubleArrayRegion(target,0,3,b);
    auto p=dm::map::smoothPose({{a[0],a[1]},a[2]},{{b[0],b[1]},b[2]},dt);
    double v[]={p.centre.lat,p.centre.lon,p.bearing};
    auto out=e->NewDoubleArray(3);e->SetDoubleArrayRegion(out,0,3,v);return out;
  }catch(const std::exception& ex) {io(e,ex.what());return nullptr;}
}
extern "C" JNIEXPORT jdoubleArray JNICALL Java_com_drivemate_app_map_MapEngine_pan(
    JNIEnv* e,jobject,jdouble lat,jdouble lon,jdouble zoom,jdouble bearing,jdouble pitch,
    jint width,jint height,jdouble anchor,jdouble dx,jdouble dy) {
  try {
    dm::map::Camera c({lat,lon},zoom,bearing,pitch,width,height,anchor);
    // A fling can deliver a large accumulated delta. Keep inverse projection below the horizon.
    dx=std::clamp(double(dx),-width*.4,width*.4);
    dy=std::clamp(double(dy),-height*.4,height*.4);
    auto p=dm::map::latLon(c.ground(width/2.0-dx,height*anchor-dy));
    p.lat=std::clamp(p.lat,-85.0,85.0);p.lon=std::remainder(p.lon,360.0);
    double v[]={p.lat,p.lon};auto out=e->NewDoubleArray(2);e->SetDoubleArrayRegion(out,0,2,v);return out;
  }catch(const std::exception& ex) {io(e,ex.what());return nullptr;}
}
