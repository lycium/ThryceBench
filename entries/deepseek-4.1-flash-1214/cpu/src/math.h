#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>

struct Vec3 {
  float x = 0, y = 0, z = 0;
  Vec3() = default;
  Vec3(float a, float b, float c) : x(a), y(b), z(c) {}
  explicit Vec3(float s) : x(s), y(s), z(s) {}
  Vec3 operator+(const Vec3& o) const { return {x + o.x, y + o.y, z + o.z}; }
  Vec3 operator-(const Vec3& o) const { return {x - o.x, y - o.y, z - o.z}; }
  Vec3 operator-() const { return {-x, -y, -z}; }
  Vec3 operator*(const Vec3& o) const { return {x * o.x, y * o.y, z * o.z}; }
  Vec3 operator*(float s) const { return {x * s, y * s, z * s}; }
  Vec3 operator/(float s) const { float i = 1.0f / s; return {x * i, y * i, z * i}; }
  Vec3& operator+=(const Vec3& o) { x += o.x; y += o.y; z += o.z; return *this; }
  Vec3& operator-=(const Vec3& o) { x -= o.x; y -= o.y; z -= o.z; return *this; }
  Vec3& operator*=(float s) { x *= s; y *= s; z *= s; return *this; }
};
inline Vec3 operator*(float s, const Vec3& v) { return v * s; }
inline float dot(const Vec3& a, const Vec3& b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
inline Vec3 cross(const Vec3& a, const Vec3& b) {
  return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}
inline float length(const Vec3& v) { return std::sqrt(dot(v, v)); }
inline Vec3 normalize(const Vec3& v) {
  float l = length(v);
  return l > 1e-12f ? v * (1.0f / l) : Vec3(0, 1, 0);
}
inline float clampf(float v, float lo, float hi) { return v < lo ? lo : (v > hi ? hi : v); }
inline Vec3 clampv(const Vec3& v, float lo, float hi) {
  return {clampf(v.x, lo, hi), clampf(v.y, lo, hi), clampf(v.z, lo, hi)};
}
inline float mixf(float a, float b, float t) { return a + (b - a) * t; }
inline Vec3 mix(const Vec3& a, const Vec3& b, float t) { return a + (b - a) * t; }
inline float smoothstep(float e0, float e1, float x) {
  float t = clampf((x - e0) / (e1 - e0), 0.0f, 1.0f);
  return t * t * (3.0f - 2.0f * t);
}
inline Vec3 reflectDir(const Vec3& i, const Vec3& n) { return i - n * (2.0f * dot(i, n)); }
// n must face against i (dot(n,i) < 0), eta = n_from / n_to.
inline bool refractDir(const Vec3& i, const Vec3& n, float eta, Vec3& out) {
  float ci = -dot(n, i);
  float k = 1.0f - eta * eta * (1.0f - ci * ci);
  if (k < 0.0f) return false;
  out = i * eta + n * (eta * ci - std::sqrt(k));
  return true;
}

struct Mat3 {
  float m[9] = {1, 0, 0, 0, 1, 0, 0, 0, 1};
  Vec3 mul(const Vec3& v) const {
    return {m[0] * v.x + m[1] * v.y + m[2] * v.z, m[3] * v.x + m[4] * v.y + m[5] * v.z,
            m[6] * v.x + m[7] * v.y + m[8] * v.z};
  }
  Vec3 mulT(const Vec3& v) const {
    return {m[0] * v.x + m[3] * v.y + m[6] * v.z, m[1] * v.x + m[4] * v.y + m[7] * v.z,
            m[2] * v.x + m[5] * v.y + m[8] * v.z};
  }
};

inline Mat3 matMul(const Mat3& a, const Mat3& b) {
  Mat3 r;
  for (int i = 0; i < 3; ++i)
    for (int j = 0; j < 3; ++j)
      r.m[i * 3 + j] = a.m[i * 3] * b.m[j] + a.m[i * 3 + 1] * b.m[3 + j] + a.m[i * 3 + 2] * b.m[6 + j];
  return r;
}

struct Transform {
  Vec3 pos{0, 0, 0}, rot{0, 0, 0}, scale{1, 1, 1};
  Mat3 R;
  Vec3 invScale{1, 1, 1};
  void update() {
    const float d2r = 3.14159265358979323846f / 180.0f;
    float cx = std::cos(rot.x * d2r), sx = std::sin(rot.x * d2r);
    float cy = std::cos(rot.y * d2r), sy = std::sin(rot.y * d2r);
    float cz = std::cos(rot.z * d2r), sz = std::sin(rot.z * d2r);
    Mat3 rx, ry, rz;
    rx.m[4] = cx; rx.m[5] = -sx; rx.m[7] = sx; rx.m[8] = cx;
    ry.m[0] = cy; ry.m[2] = sy; ry.m[6] = -sy; ry.m[8] = cy;
    rz.m[0] = cz; rz.m[1] = -sz; rz.m[3] = sz; rz.m[4] = cz;
    R = matMul(ry, matMul(rx, rz));
    invScale = {1.0f / (std::fabs(scale.x) > 1e-4f ? scale.x : 1e-4f),
                1.0f / (std::fabs(scale.y) > 1e-4f ? scale.y : 1e-4f),
                1.0f / (std::fabs(scale.z) > 1e-4f ? scale.z : 1e-4f)};
  }
  Vec3 toLocal(const Vec3& p) const { return R.mulT(p - pos) * invScale; }
  Vec3 dirToLocal(const Vec3& d) const { return R.mulT(d) * invScale; }
  Vec3 pointToWorld(const Vec3& l) const { return R.mul(l * scale) + pos; }
  Vec3 dirToWorld(const Vec3& d) const { return R.mul(d * scale); }
  Vec3 normalToWorld(const Vec3& n) const { return normalize(R.mul(n * invScale)); }
};

inline Vec3 rayAt(const Vec3& o, const Vec3& d, float t) { return o + d * t; }
