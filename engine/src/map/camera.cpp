#include "dm/map/camera.hpp"

#include <algorithm>
#include <cmath>

namespace dm::map {
namespace {

constexpr double kPi = 3.14159265358979323846;
constexpr double kRad = kPi / 180.0;

Mat4 identity() { return {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1}; }

Mat4 translate(double x, double y, double z) {
  Mat4 m = identity();
  m[12] = x;
  m[13] = y;
  m[14] = z;
  return m;
}

Mat4 scale(double x, double y, double z) {
  Mat4 m = identity();
  m[0] = x;
  m[5] = y;
  m[10] = z;
  return m;
}

Mat4 rotateX(double a) {
  Mat4 m = identity();
  m[5] = std::cos(a);
  m[6] = std::sin(a);
  m[9] = -std::sin(a);
  m[10] = std::cos(a);
  return m;
}

Mat4 rotateZ(double a) {
  Mat4 m = identity();
  m[0] = std::cos(a);
  m[1] = std::sin(a);
  m[4] = -std::sin(a);
  m[5] = std::cos(a);
  return m;
}

Mat4 perspective(double fovy, double aspect, double n, double f) {
  const double t = 1.0 / std::tan(fovy / 2);
  Mat4 m{};
  m[0] = t / aspect;
  m[5] = t;
  m[10] = (f + n) / (n - f);
  m[11] = -1;
  m[14] = 2 * f * n / (n - f);
  return m;
}

void apply(const Mat4& m, double x, double y, double z, double w, double out[4]) {
  for (int r = 0; r < 4; ++r) out[r] = m[r] * x + m[4 + r] * y + m[8 + r] * z + m[12 + r] * w;
}

}  // namespace

Mat4 translateMatrix(double x, double y, double z) { return translate(x, y, z); }
Mat4 scaleMatrix(double x, double y, double z) { return scale(x, y, z); }
Mat4 rotateZMatrix(double radians) { return rotateZ(radians); }

Mat4 multiply(const Mat4& a, const Mat4& b) {
  Mat4 r{};
  for (int c = 0; c < 4; ++c)
    for (int row = 0; row < 4; ++row) {
      double s = 0;
      for (int k = 0; k < 4; ++k) s += a[k * 4 + row] * b[c * 4 + k];
      r[c * 4 + row] = s;
    }
  return r;
}

bool invert(const Mat4& m, Mat4* out) {
  // Gauss-Jordan elimination with partial pivoting on [m | I].
  double a[4][8];
  for (int r = 0; r < 4; ++r)
    for (int c = 0; c < 4; ++c) {
      a[r][c] = m[c * 4 + r];
      a[r][c + 4] = r == c ? 1 : 0;
    }
  for (int c = 0; c < 4; ++c) {
    int p = c;
    for (int r = c + 1; r < 4; ++r)
      if (std::fabs(a[r][c]) > std::fabs(a[p][c])) p = r;
    if (std::fabs(a[p][c]) < 1e-300) return false;
    if (p != c)
      for (int k = 0; k < 8; ++k) std::swap(a[p][k], a[c][k]);
    const double d = a[c][c];
    for (int k = 0; k < 8; ++k) a[c][k] /= d;
    for (int r = 0; r < 4; ++r) {
      if (r == c) continue;
      const double f = a[r][c];
      for (int k = 0; k < 8; ++k) a[r][k] -= f * a[c][k];
    }
  }
  for (int r = 0; r < 4; ++r)
    for (int c = 0; c < 4; ++c) (*out)[c * 4 + r] = a[r][c + 4];
  return true;
}

double Camera::mercX(double lon) { return (lon + 180.0) / 360.0; }
double Camera::mercY(double lat) {
  const double s = std::sin(std::clamp(lat, -85.0511, 85.0511) * kRad);
  return 0.5 - std::log((1 + s) / (1 - s)) / (4 * kPi);
}
double Camera::lonOf(double mx) { return mx * 360.0 - 180.0; }
double Camera::latOf(double my) { return std::atan(std::sinh(kPi * (1 - 2 * my))) / kRad; }

void Camera::update() {
  worldSize = 512.0 * std::pow(2.0, zoom);
  cx = mercX(lon) * worldSize;
  cy = mercY(lat) * worldSize;
  const double fov = fovDeg * kRad, pitch = std::clamp(pitchDeg, 0.0, 70.0) * kRad;
  cameraDistance = 0.5 * height / std::tan(fov / 2);
  // The far plane: the ray to the top of the screen meets the ground far
  // away when tilted; past farLimit the cover stops anyway.
  const double topHalf = std::atan(centerY * height / cameraDistance);
  const double topAngle = std::min(pitch + topHalf, 88.0 * kRad);
  const double farZ = std::min(cameraDistance / std::cos(topAngle), cameraDistance * 40) * 1.05;
  const double nearZ = cameraDistance / 50;
  Mat4 proj = perspective(fov, static_cast<double>(width) / height, nearZ, farZ);
  // Shift the picture so the centre sits at centerY: clip.y += k * clip.w.
  Mat4 shift = identity();
  shift[13] = 1 - 2 * centerY;
  shift[12] = 2 * centerX - 1;
  proj = multiply(shift, proj);
  Mat4 view = translate(0, 0, -cameraDistance);
  view = multiply(view, rotateX(-pitch));
  view = multiply(view, rotateZ(bearingDeg * kRad));
  view = multiply(view, scale(1, -1, 1));  // world y runs south; GL y runs up
  view = multiply(view, translate(-cx, -cy, 0));
  matrix = multiply(proj, view);
  invert(matrix, &inverse);
  // The eye: the inverse view applied to the origin.
  Mat4 viewInv;
  invert(view, &viewInv);
  eyeX = viewInv[12];
  eyeY = viewInv[13];
  eyeZ = viewInv[14];
}

bool Camera::project(double wx, double wy, double* sx, double* sy) const {
  double c[4];
  apply(matrix, wx, wy, 0, 1, c);
  if (c[3] <= 1e-9) return false;
  *sx = (c[0] / c[3] + 1) * 0.5 * width;
  *sy = (1 - c[1] / c[3]) * 0.5 * height;
  return true;
}

bool Camera::unproject(double sx, double sy, double* wx, double* wy) const {
  const double nx = sx / width * 2 - 1, ny = 1 - sy / height * 2;
  double a[4], b[4];
  apply(inverse, nx, ny, -1, 1, a);
  apply(inverse, nx, ny, 1, 1, b);
  for (int i = 0; i < 3; ++i) {
    a[i] /= a[3];
    b[i] /= b[3];
  }
  const double dz = b[2] - a[2];
  if (std::fabs(dz) < 1e-12) return false;
  const double t = -a[2] / dz;
  if (t < 0) return false;
  *wx = a[0] + (b[0] - a[0]) * t;
  *wy = a[1] + (b[1] - a[1]) * t;
  // Above the horizon the line meets the ground behind the eye.
  const double fx = *wx - eyeX, fy = *wy - eyeY;
  const double ax = cx - eyeX, ay = cy - eyeY;
  return fx * ax + fy * ay + eyeZ * eyeZ > 0;
}

Mat4 Camera::tileMatrix(int z, int x, int y) const {
  const double size = worldSize / static_cast<double>(1 << z);
  Mat4 m = translate(x * size, y * size, 0);
  m = multiply(m, scale(size, size, 1));
  return multiply(matrix, m);
}

double Camera::tilePixels(int z) const { return worldSize / static_cast<double>(1 << z); }

bool transformView(Camera& cam, double x, double y, double dx, double dy, double scale) {
  if (!std::isfinite(scale) || scale <= 0 || cam.width <= 0 || cam.height <= 0) return false;
  double ax, ay, bx, by;
  if (!cam.unproject(x, y, &ax, &ay)) return false;
  Camera next = cam;
  next.zoom = std::clamp(cam.zoom + std::log2(scale), 4.0, 19.0);
  next.update();
  if (!next.unproject(x + dx, y + dy, &bx, &by)) return false;
  next.lon = Camera::lonOf((next.cx - bx) / next.worldSize + ax / cam.worldSize);
  next.lat = Camera::latOf((next.cy - by) / next.worldSize + ay / cam.worldSize);
  if (!std::isfinite(next.lat) || !std::isfinite(next.lon)) return false;
  next.lat = std::clamp(next.lat, -85.0, 85.0);
  next.lon = std::remainder(next.lon, 360.0);
  next.update();
  cam = next;
  return true;
}

void groundFootprint(const Camera& cam, double farLimit, CoverWork& work) {
  // Walk the screen edge (corners and points along the sides); where a ray
  // misses the ground or reaches past the limit, clip it to the limit.
  const double maxDist = cam.cameraDistance * farLimit;
  const double fx = cam.cx - cam.eyeX, fy = cam.cy - cam.eyeY;
  const double fl = std::max(std::hypot(fx, fy), 1e-9);
  // Forward direction on the ground (pitch 0: use the bearing).
  double dirX = fx / fl, dirY = fy / fl;
  if (std::hypot(fx, fy) < 1e-6) {
    dirX = std::sin(cam.bearingDeg * kPi / 180);
    dirY = -std::cos(cam.bearingDeg * kPi / 180);
  }
  std::vector<std::array<double, 2>>& pts = work.edge;
  pts.clear();
  const int steps = 8;
  auto sample = [&](double sx, double sy) {
    double wx, wy;
    if (cam.unproject(sx, sy, &wx, &wy)) {
      const double dx = wx - cam.cx, dy = wy - cam.cy;
      const double d = std::hypot(dx, dy);
      if (d > maxDist) {
        wx = cam.cx + dx / d * maxDist;
        wy = cam.cy + dy / d * maxDist;
      }
      pts.push_back({wx, wy});
    } else {
      // Over the horizon: the far limit straight ahead, spread sideways by screen x.
      const double side = (sx / cam.width - 0.5) * 2;
      pts.push_back({cam.cx + dirX * maxDist - dirY * side * maxDist, cam.cy + dirY * maxDist + dirX * side * maxDist});
    }
  };
  const double w = cam.width, h = cam.height;
  for (int i = 0; i < steps; ++i) sample(w * i / steps, 0);
  for (int i = 0; i < steps; ++i) sample(w, h * i / steps);
  for (int i = 0; i < steps; ++i) sample(w - w * i / steps, h);
  for (int i = 0; i < steps; ++i) sample(0, h - h * i / steps);
  // Convex hull (monotone chain), so the separating-axis test holds.
  std::sort(pts.begin(), pts.end());
  std::vector<std::array<double, 2>>& hull = work.area;
  hull.clear();
  auto cross = [](const std::array<double, 2>& o, const std::array<double, 2>& a, const std::array<double, 2>& b) {
    return (a[0] - o[0]) * (b[1] - o[1]) - (a[1] - o[1]) * (b[0] - o[0]);
  };
  for (int pass = 0; pass < 2; ++pass) {
    const size_t start = hull.size();
    for (size_t k = 0; k < pts.size(); ++k) {
      const auto& p = pass == 0 ? pts[k] : pts[pts.size() - 1 - k];
      while (hull.size() >= start + 2 && cross(hull[hull.size() - 2], hull.back(), p) <= 0) hull.pop_back();
      hull.push_back(p);
    }
    hull.pop_back();
  }
}

void fitBox(Camera& cam, double south, double west, double north, double east, double topPx, double bottomPx,
            double leftPx, double rightPx) {
  const double x0 = Camera::mercX(west), x1 = Camera::mercX(east);
  const double y0 = Camera::mercY(north), y1 = Camera::mercY(south);
  const double availW = std::max(cam.width - leftPx - rightPx, 50.0), availH = std::max(cam.height - topPx - bottomPx, 50.0);
  const double spanX = std::max(x1 - x0, 1e-9) * 512, spanY = std::max(y1 - y0, 1e-9) * 512;
  cam.zoom = std::clamp(std::log2(std::min(availW / spanX, availH / spanY)), 2.0, 17.0);
  cam.lon = Camera::lonOf((x0 + x1) / 2);
  cam.lat = Camera::latOf((y0 + y1) / 2);
  cam.bearingDeg = 0;
  cam.pitchDeg = 0;
  cam.centerX = (leftPx + (cam.width - rightPx)) / 2.0 / cam.width;
  cam.centerY = (topPx + (cam.height - bottomPx)) / 2.0 / cam.height;
}

}  // namespace dm::map
