// JNI bridge for the map (com.drivemate.app.map.MapEngine). Rendering calls
// come from the GL thread; the rest from any thread.

#include <jni.h>

#include <cmath>
#include <mutex>
#include <string>
#include <vector>

#include "dm/map/follow.hpp"
#include "dm/map/map_view.hpp"

namespace {

struct MapHolder {
  dm::map::MapView view;
  std::mutex followMutex;
  dm::map::FollowCamera follow;
  std::vector<dm::map::ScreenLabel> labels;  // GL thread only
  double lastProgress = -1;
};

MapHolder* holder(jlong h) { return reinterpret_cast<MapHolder*>(h); }

jstring errorOrNull(JNIEnv* env, const std::string& e) { return e.empty() ? nullptr : env->NewStringUTF(e.c_str()); }

}  // namespace

extern "C" {

JNIEXPORT jlong JNICALL Java_com_drivemate_app_map_MapEngine_nativeCreate(JNIEnv*, jclass) {
  return reinterpret_cast<jlong>(new MapHolder());
}

JNIEXPORT void JNICALL Java_com_drivemate_app_map_MapEngine_nativeDestroy(JNIEnv*, jclass, jlong h) {
  MapHolder* m = holder(h);
  m->view.contextLost();  // the GL context goes with the view; nothing to delete here
  delete m;
}

JNIEXPORT jstring JNICALL Java_com_drivemate_app_map_MapEngine_nativeAddFile(JNIEnv* env, jclass, jlong h, jstring path) {
  const char* p = env->GetStringUTFChars(path, nullptr);
  std::string err;
  try {
    holder(h)->view.addSource(p);
  } catch (const std::exception& e) {
    err = e.what();
  }
  env->ReleaseStringUTFChars(path, p);
  return errorOrNull(env, err);
}

JNIEXPORT jstring JNICALL Java_com_drivemate_app_map_MapEngine_nativeAddFd(JNIEnv* env, jclass, jlong h, jint fd,
                                                                          jlong offset, jlong length) {
  std::string err;
  try {
    holder(h)->view.addSourceFd(fd, offset, length);
  } catch (const std::exception& e) {
    err = e.what();
  }
  return errorOrNull(env, err);
}

JNIEXPORT void JNICALL Java_com_drivemate_app_map_MapEngine_nativeClearFiles(JNIEnv*, jclass, jlong h) {
  holder(h)->view.clearSources();
}

JNIEXPORT void JNICALL Java_com_drivemate_app_map_MapEngine_nativeSetNight(JNIEnv*, jclass, jlong h, jboolean night) {
  holder(h)->view.setTheme(night ? dm::map::Theme::Night : dm::map::Theme::Day);
}

// Route points as lat, lon, lat, lon, ... (empty: no route).
JNIEXPORT void JNICALL Java_com_drivemate_app_map_MapEngine_nativeSetRoute(JNIEnv* env, jclass, jlong h, jdoubleArray latLon) {
  std::vector<dm::LatLon> pts;
  if (latLon) {
    const jsize n = env->GetArrayLength(latLon);
    std::vector<double> v(static_cast<size_t>(n));
    env->GetDoubleArrayRegion(latLon, 0, n, v.data());
    for (jsize i = 0; i + 1 < n; i += 2) pts.push_back({v[static_cast<size_t>(i)], v[static_cast<size_t>(i) + 1]});
  }
  MapHolder* m = holder(h);
  m->view.setRoute(pts);
  std::lock_guard<std::mutex> l(m->followMutex);
  m->follow.setRoute(pts);
}

JNIEXPORT void JNICALL Java_com_drivemate_app_map_MapEngine_nativeUpdateCar(JNIEnv*, jclass, jlong h, jdouble t, jdouble lat,
                                                                           jdouble lon, jdouble speed, jdouble heading,
                                                                           jboolean onRoute, jdouble along) {
  dm::map::FollowInput in;
  in.t = t;
  in.pos = {lat, lon};
  in.speedMps = speed;
  in.headingDeg = std::isnan(heading) ? 0.0 : heading;
  in.onRoute = onRoute;
  in.alongM = along;
  MapHolder* m = holder(h);
  std::lock_guard<std::mutex> l(m->followMutex);
  m->follow.update(in);
}

JNIEXPORT void JNICALL Java_com_drivemate_app_map_MapEngine_nativeSetZoom(JNIEnv*, jclass, jlong h, jdouble zoom) {
  MapHolder* m = holder(h);
  std::lock_guard<std::mutex> l(m->followMutex);
  m->follow.setZoomOverride(zoom);
}

JNIEXPORT void JNICALL Java_com_drivemate_app_map_MapEngine_nativeContextLost(JNIEnv*, jclass, jlong h) {
  holder(h)->view.contextLost();
}

// Draws a frame at time t (seconds, elapsedRealtime). keepClear: x0, y0, x1, y1, ...
// in pixels, where labels must not go. Returns false when there is no position yet
// (the caller shows a placeholder).
JNIEXPORT jboolean JNICALL Java_com_drivemate_app_map_MapEngine_nativeRender(JNIEnv* env, jclass, jlong h, jdouble t,
                                                                            jint width, jint height, jfloat density,
                                                                            jfloat centerY, jfloatArray keepClear) {
  MapHolder* m = holder(h);
  dm::map::FollowPose pose;
  {
    std::lock_guard<std::mutex> l(m->followMutex);
    pose = m->follow.frame(t);
  }
  dm::map::Camera cam;
  cam.width = width;
  cam.height = height;
  cam.centerY = centerY;
  if (pose.valid) {
    cam.lat = pose.pos.lat;
    cam.lon = pose.pos.lon;
    cam.zoom = pose.zoom;
    cam.bearingDeg = pose.bearingDeg;
    cam.pitchDeg = pose.pitchDeg;
    m->view.setCar(true, pose.pos.lat, pose.pos.lon, pose.headingDeg);
    if (pose.alongM != m->lastProgress) {
      m->view.setRouteProgress(pose.alongM);
      m->lastProgress = pose.alongM;
    }
  } else {
    // No position yet: the whole UK, flat.
    cam.lat = 54.2;
    cam.lon = -2.8;
    cam.zoom = std::log2(height / 512.0) + 4.3;
    cam.pitchDeg = 0;
    cam.centerY = 0.5;
    m->view.setCar(false, 0, 0, 0);
  }
  cam.update();
  dm::map::LabelOptions lo;
  lo.density = density;
  if (keepClear) {
    const jsize n = env->GetArrayLength(keepClear);
    std::vector<float> v(static_cast<size_t>(n));
    env->GetFloatArrayRegion(keepClear, 0, n, v.data());
    for (jsize i = 0; i + 3 < n; i += 4) {
      const size_t k = static_cast<size_t>(i);
      lo.keepClear.push_back({v[k], v[k + 1], v[k + 2], v[k + 3]});
    }
  }
  m->view.setLabelOptions(lo);
  try {
    m->view.render(cam);
  } catch (const std::exception&) {
    // A shader that will not build: leave the frame cleared.
  }
  m->labels = m->view.labels();
  return pose.valid;
}

// The last frame's labels: [kind, x, y, angle, size, alpha] each.
JNIEXPORT jfloatArray JNICALL Java_com_drivemate_app_map_MapEngine_nativeLabelData(JNIEnv* env, jclass, jlong h) {
  const auto& ls = holder(h)->labels;
  std::vector<float> v;
  v.reserve(ls.size() * 6);
  for (const auto& l : ls) v.insert(v.end(), {static_cast<float>(l.kind), l.x, l.y, l.angle, l.size, l.alpha});
  jfloatArray out = env->NewFloatArray(static_cast<jsize>(v.size()));
  env->SetFloatArrayRegion(out, 0, static_cast<jsize>(v.size()), v.data());
  return out;
}

// The last frame's label texts as UTF-8, each ended by a zero byte (real UTF-8,
// which NewStringUTF would not accept for every character).
JNIEXPORT jbyteArray JNICALL Java_com_drivemate_app_map_MapEngine_nativeLabelTexts(JNIEnv* env, jclass, jlong h) {
  std::string all;
  for (const auto& l : holder(h)->labels) {
    all += l.text;
    all.push_back('\0');
  }
  jbyteArray out = env->NewByteArray(static_cast<jsize>(all.size()));
  env->SetByteArrayRegion(out, 0, static_cast<jsize>(all.size()), reinterpret_cast<const jbyte*>(all.data()));
  return out;
}

}  // extern "C"
