// Thryce - minimal math (vec3 / affine mat4 / boxes / hashing)
#pragma once
#include <cmath>
#include <cstdint>
#include <algorithm>

namespace th {

struct Vec3 {
  float x = 0, y = 0, z = 0;
  Vec3() = default;
  explicit Vec3(float s) : x(s), y(s), z(s) {}
  Vec3(float x_, float y_, float z_) : x(x_), y(y_), z(z_) {}
  Vec3 operator+(Vec3 v) const { return {x + v.x, y + v.y, z + v.z}; }
  Vec3 operator-(Vec3 v) const { return {x - v.x, y - v.y, z - v.z}; }
  Vec3 operator*(float s) const { return {x * s, y * s, z * s}; }
  Vec3 operator/(float s) const { float r = 1.f / s; return {x * r, y * r, z * r}; }
  Vec3 operator-() const { return {-x, -y, -z}; }
  Vec3& operator+=(Vec3 v) { x += v.x; y += v.y; z += v.z; return *this; }
  Vec3& operator-=(Vec3 v) { x -= v.x; y -= v.y; z -= v.z; return *this; }
  Vec3& operator*=(float s) { x *= s; y *= s; z *= s; return *this; }
  float& operator[](int i) { return (&x)[i]; }
  float operator[](int i) const { return (&x)[i]; }
};
inline Vec3 operator*(float s, Vec3 v) { return v * s; }
inline float dot(Vec3 a, Vec3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
inline Vec3 cross(Vec3 a, Vec3 b) {
  return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}
inline float length2(Vec3 v) { return dot(v, v); }
inline float length(Vec3 v) { return std::sqrt(dot(v, v)); }
inline Vec3 normalize(Vec3 v) {
  float l = std::sqrt(dot(v, v));
  float r = l > 1e-20f ? 1.f / l : 0.f;
  return v * r;
}
inline Vec3 vmin(Vec3 a, Vec3 b) { return {std::min(a.x, b.x), std::min(a.y, b.y), std::min(a.z, b.z)}; }
inline Vec3 vmax(Vec3 a, Vec3 b) { return {std::max(a.x, b.x), std::max(a.y, b.y), std::max(a.z, b.z)}; }
inline Vec3 sqrt3(Vec3 v) { return {std::sqrt(v.x), std::sqrt(v.y), std::sqrt(v.z)}; }

struct Ray { Vec3 o, d; };

inline Vec3 reflect(Vec3 d, Vec3 n) { return d - n * (2.f * dot(d, n)); }
// Snell refraction. n must face against d (towards the incoming side). eta = nFrom/nTo.
inline bool refract(Vec3 d, Vec3 n, float eta, Vec3& out) {
  float cosi = -dot(n, d);
  float sin2t = eta * eta * (1.f - cosi * cosi);
  if (sin2t > 1.f) return false; // total internal reflection
  float cost = std::sqrt(1.f - sin2t);
  out = (d - n * (eta * cosi + cost));
  return true;
}

struct Mat4 {
  float m[16] = {1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1}; // row-major, affine
  static Mat4 identity() { return Mat4{}; }
  Vec3 px(Vec3 p) const { // point
    return {m[0]*p.x + m[1]*p.y + m[2]*p.z + m[3],
            m[4]*p.x + m[5]*p.y + m[6]*p.z + m[7],
            m[8]*p.x + m[9]*p.y + m[10]*p.z + m[11]};
  }
  Vec3 pd(Vec3 p) const { // direction
    return {m[0]*p.x + m[1]*p.y + m[2]*p.z,
            m[4]*p.x + m[5]*p.y + m[6]*p.z,
            m[8]*p.x + m[9]*p.y + m[10]*p.z};
  }
  Vec3 pn(Vec3 n) const { // normal (assumes ~uniform scale)
    return normalize(pd(n));
  }
  Mat4 mul(const Mat4& b) const {
    Mat4 r;
    for (int i = 0; i < 4; i++)
      for (int j = 0; j < 4; j++)
        r.m[i*4+j] = m[i*4]*b.m[j] + m[i*4+1]*b.m[4+j] + m[i*4+2]*b.m[8+j] + m[i*4+3]*b.m[12+j];
    return r;
  }
};

inline Mat4 makeTRS(Vec3 t, Vec3 rotDeg, Vec3 s) {
  float rx = rotDeg.x * (3.14159265358979323846f / 180.f);
  float ry = rotDeg.y * (3.14159265358979323846f / 180.f);
  float rz = rotDeg.z * (3.14159265358979323846f / 180.f);
  float cx = std::cos(rx), sx = std::sin(rx);
  float cy = std::cos(ry), sy = std::sin(ry);
  float cz = std::cos(rz), sz = std::sin(rz);
  // R = Ry * Rx * Rz
  Mat4 r;
  r.m[0] = cy*cz + sy*sx*sz;  r.m[1] = -cy*sz + sy*sx*cz; r.m[2] = sy*cx;
  r.m[4] = cx*sz;             r.m[5] = cx*cz;             r.m[6] = -sx;
  r.m[8] = -sy*cz + cy*sx*sz; r.m[9] = sy*sz + cy*sx*cz;  r.m[10] = cy*cx;
  r.m[3] = t.x; r.m[7] = t.y; r.m[11] = t.z;
  // scale columns
  for (int i = 0; i < 3; i++) { r.m[i] *= s.x; r.m[4+i] *= s.y; r.m[8+i] *= s.z; }
  return r;
}

inline Mat4 invertAffine(const Mat4& a) {
  // invert 3x3 then -A^-1 * t
  float a00=a.m[0],a01=a.m[1],a02=a.m[2], a10=a.m[4],a11=a.m[5],a12=a.m[6], a20=a.m[8],a21=a.m[9],a22=a.m[10];
  float c00 = a11*a22 - a12*a21, c01 = -(a10*a22 - a12*a20), c02 = a10*a21 - a11*a20;
  float det = a00*c00 + a01*c01 + a02*c02;
  float id = 1.f / (std::fabs(det) > 1e-20f ? det : 1e-20f);
  Mat4 r;
  r.m[0]=c00*id; r.m[1]=c01*id; r.m[2]=c02*id;
  r.m[4]=(-(a01*a22 - a02*a21))*id; r.m[5]=(a00*a22 - a02*a20)*id; r.m[6]=(-(a00*a21 - a01*a20))*id;
  r.m[8]=(-(a01*a12 - a02*a11))*id; r.m[9]=(a00*a12 - a02*a10)*id; r.m[10]=(-(a00*a11 - a01*a10))*id;
  r.m[3]=-(r.m[0]*a.m[3] + r.m[1]*a.m[7] + r.m[2]*a.m[11]);
  r.m[7]=-(r.m[4]*a.m[3] + r.m[5]*a.m[7] + r.m[6]*a.m[11]);
  r.m[11]=-(r.m[8]*a.m[3] + r.m[9]*a.m[7] + r.m[10]*a.m[11]);
  r.m[12]=0; r.m[13]=0; r.m[14]=0; r.m[15]=1;
  return r;
}

struct Box3 {
  Vec3 lo{1e30f,1e30f,1e30f}, hi{-1e30f,-1e30f,-1e30f};
  void grow(Vec3 p) { lo = vmin(lo, p); hi = vmax(hi, p); }
  void grow(const Box3& b) { lo = vmin(lo, b.lo); hi = vmax(hi, b.hi); }
  bool valid() const { return hi.x >= lo.x; }
  // ray/slab; returns true and sets t0 (<t1) if overlap.
  bool hit(const Vec3& o, const Vec3& d, float& t0, float& t1) const {
    t0 = 0.f; t1 = 1e30f;
    for (int i = 0; i < 3; i++) {
      float inv = 1.f / (std::fabs(d[i]) > 1e-24f ? d[i] : (d[i] >= 0 ? 1e-24f : -1e-24f));
      float ta = (lo[i] - o[i]) * inv, tb = (hi[i] - o[i]) * inv;
      if (ta > tb) std::swap(ta, tb);
      t0 = std::max(t0, ta); t1 = std::min(t1, tb);
    }
    return t1 >= t0 && t1 > 0.f;
  }
  Vec3 centroid() const { return (lo + hi) * 0.5f; }
};

// ---------- hashing / tiny RNG ----------
inline uint64_t splitmix64(uint64_t x) {
  x += 0x9E3779B97F4A7C15ull;
  x = (x ^ (x >> 30)) * 0xBF58476D1CE4E5B9ull;
  x = (x ^ (x >> 27)) * 0x94D049BB133111EBull;
  return x ^ (x >> 31);
}
inline float hashFloat01(uint64_t h) { // [0,1)
  return (float)((h >> 40) * (1.0 / 16777216.0));
}

inline float clampf(float v, float a, float b) { return v < a ? a : (v > b ? b : v); }
inline float lerpf(float a, float b, float t) { return a + (b - a) * t; }
inline Vec3 lerpf(Vec3 a, Vec3 b, float t) { return a + (b - a) * t; }
inline float smoothstep(float e0, float e1, float x) {
  float t = clampf((x - e0) / (e1 - e0), 0.f, 1.f);
  return t * t * (3.f - 2.f * t);
}
inline float smootherstep(float e0, float e1, float x) {
  float t = clampf((x - e0) / (e1 - e0), 0.f, 1.f);
  return t * t * t * (t * (t * 6.f - 15.f) + 10.f);
}

} // namespace th
