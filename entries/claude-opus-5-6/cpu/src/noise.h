// Perlin noise and Musgrave fractals, 16-wide. The GPU entry's noise.glsl evaluates the same functions.
#pragma once
#include "scene.h"
#include "simd.h"

inline constexpr int kHX = int(0x9E3779B1u), kHY = int(0x85EBCA77u), kHZ = int(0xC2B2AE3Du), kHM = int(0x2C1B3C6Du);
inline I hash4(I h) { return shr((h ^ shr(h, 15)) * I(kHM), 28); }  // 4 well-mixed bits
inline F fade(F t) { return t * t * t * (t * (t * F(6.f) - F(15.f)) + F(10.f)); }
inline F dfade(F t) { const F s = t * (t - F(1.f)); return F(30.f) * s * s; }

// 16 unit directions / 12 cube edges (4 repeated), indexed by hash bits.
alignas(64) inline constexpr float kG2X[16] = {.981f, -.981f, .981f, -.981f, .195f, -.195f, .195f, -.195f, .831f, -.831f, .831f, -.831f, .556f, -.556f, .556f, -.556f};
alignas(64) inline constexpr float kG2Y[16] = {.195f, .195f, -.195f, -.195f, .981f, .981f, -.981f, -.981f, .556f, .556f, -.556f, -.556f, .831f, .831f, -.831f, -.831f};
alignas(64) inline constexpr float kG3X[16] = {1, -1, 1, -1, 1, -1, 1, -1, 0, 0, 0, 0, 1, 0, -1, 0};
alignas(64) inline constexpr float kG3Y[16] = {1, 1, -1, -1, 0, 0, 0, 0, 1, -1, 1, -1, 1, -1, 1, -1};
alignas(64) inline constexpr float kG3Z[16] = {0, 0, 0, 0, 1, 1, -1, -1, 1, 1, -1, -1, 0, 1, 0, -1};

struct N2 { F v, dx, dy; };
template <bool Deriv = false> inline N2 noise2(F x, F y) {
  const F ix = floor(x), iy = floor(y), fx = x - ix, fy = y - iy, gx = fx - F(1.f), gy = fy - F(1.f);
  const I hx = toI(ix) * I(kHX), hy = toI(iy) * I(kHY), hX = hx + I(kHX), hY = hy + I(kHY);
  const I a = hash4(hx ^ hy), b = hash4(hX ^ hy), c = hash4(hx ^ hY), d = hash4(hX ^ hY);
  const F ax = table16(kG2X, a), ay = table16(kG2Y, a), bx = table16(kG2X, b), by = table16(kG2Y, b);
  const F cx = table16(kG2X, c), cy = table16(kG2Y, c), ex = table16(kG2X, d), ey = table16(kG2Y, d);
  const F va = ax * fx + ay * fy, vb = bx * gx + by * fy, vc = cx * fx + cy * gy, vd = ex * gx + ey * gy;
  const F u = fade(fx), v = fade(fy), s(1.5f);
  N2 r;
  r.v = mix(mix(va, vb, u), mix(vc, vd, u), v) * s;
  if constexpr (Deriv) {
    const F k = va - vb - vc + vd;
    r.dx = (mix(mix(ax, bx, u), mix(cx, ex, u), v) + dfade(fx) * (vb - va + v * k)) * s;
    r.dy = (mix(mix(ay, by, u), mix(cy, ey, u), v) + dfade(fy) * (vc - va + u * k)) * s;
  }
  return r;
}

struct N3 { F v; V3 d; };
template <bool Deriv = false> inline N3 noise3(const V3& p) {
  const F ix = floor(p.x), iy = floor(p.y), iz = floor(p.z), f0[3] = {p.x - ix, p.y - iy, p.z - iz};
  const F f1[3] = {f0[0] - F(1.f), f0[1] - F(1.f), f0[2] - F(1.f)};
  const I hx = toI(ix) * I(kHX), hy = toI(iy) * I(kHY), hz = toI(iz) * I(kHZ);
  const I X[2] = {hx, hx + I(kHX)}, YZ[4] = {hy ^ hz, (hy + I(kHY)) ^ hz, hy ^ (hz + I(kHZ)), (hy + I(kHY)) ^ (hz + I(kHZ))};
  const F u = fade(f0[0]), v = fade(f0[1]), w = fade(f0[2]);
  F e[4], de[4]; V3 g[4];  // x-interpolated edges
  for (int k = 0; k < 4; ++k) {
    const F y = k & 1 ? f1[1] : f0[1], z = k & 2 ? f1[2] : f0[2];
    const I a = hash4(X[0] ^ YZ[k]), b = hash4(X[1] ^ YZ[k]);
    const F ax = table16(kG3X, a), ay = table16(kG3Y, a), az = table16(kG3Z, a);
    const F bx = table16(kG3X, b), by = table16(kG3Y, b), bz = table16(kG3Z, b);
    const F va = ax * f0[0] + ay * y + az * z, vb = bx * f1[0] + by * y + bz * z;
    e[k] = mix(va, vb, u);
    if constexpr (Deriv) { de[k] = vb - va; g[k] = {mix(ax, bx, u), mix(ay, by, u), mix(az, bz, u)}; }
  }
  const F lo = mix(e[0], e[1], v), hi = mix(e[2], e[3], v);
  N3 r;
  r.v = mix(lo, hi, w);
  if constexpr (Deriv) {
    r.d = mix(mix(g[0], g[1], v), mix(g[2], g[3], v), w);
    r.d.x += dfade(f0[0]) * mix(mix(de[0], de[1], v), mix(de[2], de[3], v), w);
    r.d.y += dfade(f0[1]) * mix(e[1] - e[0], e[3] - e[2], w);
    r.d.z += dfade(f0[2]) * (hi - lo);
  }
  return r;
}

// Octave budget from the pixel footprint fw (noise-space units): band-limits every texture.
inline F lodOctaves(F fw, int maxOct) { return clamp(F(-.5f) - log2(fw), 0.f, float(maxOct)); }

template <bool Abs = false> inline F fbm2(F x, F y, F oct, float gain, M act) {
  F sum(0.f); float amp = 1;
  for (int i = 0; i < 12; ++i, amp *= gain) {
    const F w = sat(oct - F(float(i)));
    if (!any(act & (w > F(0.f)))) break;
    const F n = noise2(x, y).v;
    sum += (Abs ? abs(n) : n) * w * F(amp);
    const F nx = F(1.62f) * x - F(1.19f) * y + F(17.3f);
    y = F(1.19f) * x + F(1.62f) * y + F(9.1f); x = nx;
  }
  return sum;
}
template <bool Abs = false> inline F fbm3(V3 p, F oct, float gain, M act) {
  F sum(0.f); float amp = 1;
  for (int i = 0; i < 12; ++i, amp *= gain) {
    const F w = sat(oct - F(float(i)));
    if (!any(act & (w > F(0.f)))) break;
    const F n = noise3(p).v;
    sum += (Abs ? abs(n) : n) * w * F(amp);
    p = V3(p.y, p.z, p.x) * F(2.03f) + V3(11.3f, 5.7f, 7.9f);
  }
  return sum;
}
inline V3 bump3(V3 p, F oct, M act) {  // gradient of a slope-preserving fBm (each octave: half height, double frequency)
  V3 sum(0.f); int turn = 0;
  for (int i = 0; i < 8; ++i) {
    const F w = sat(oct - F(float(i)));
    if (!any(act & (w > F(0.f)))) break;
    const V3 d = noise3<true>(p).d;
    const V3 r = turn == 0 ? d : turn == 1 ? V3(d.z, d.x, d.y) : V3(d.y, d.z, d.x);  // undo the axis rotation
    sum = sum + r * (w * F(.6f));
    turn = (turn + 1) % 3;
    p = V3(p.y, p.z, p.x) * F(2.03f) + V3(11.3f, 5.7f, 7.9f);
  }
  return sum;
}

inline float fract(float x) { return x - std::floor(x); }
inline F terrainHeight(const Terrain& t, F x, F z) {
  F u = x * F(t.freq) + F(fract(float(t.seed) * .618034f) * 512.f), v = z * F(t.freq) + F(fract(float(t.seed) * .7548777f) * 512.f);
  if (t.warp > 0) {
    const F a = fbm2(u + F(5.2f), v + F(1.3f), 3.f, .5f, full()), b = fbm2(u + F(9.7f), v + F(8.3f), 3.f, .5f, full());
    u += a * F(t.warp); v += b * F(t.warp);
  }
  F r(0.f), weight(1.f); float amp = 1, norm = 0;
  for (int i = 0; i < t.octaves; ++i) {
    const F n = noise2(u, v).v;
    switch (t.type) {
      case 0: r += n * F(amp * .5f); norm += amp * .5f; break;
      case 1: { F s = F(t.offset) - abs(n); s = s * s * weight; weight = sat(s * F(2.f)); r += s * F(amp); norm += amp; break; }
      case 2: { const F s = (n + F(t.offset)) * F(amp); r += weight * s; weight = min(weight * s * F(2.f), 1.f); norm += amp * .8f; break; }
      case 3: r = i ? r + (n + F(t.offset)) * F(amp) * r : n + F(t.offset); norm = 3.2f; break;
      default: r += (i < 2 ? F(1.f) - abs(n) : abs(n) * F(.5f)) * F(amp); norm += amp; break;
    }
    amp *= t.gain;
    const F nu = F(.8f * t.lacunarity) * u - F(.6f * t.lacunarity) * v + F(31.7f);
    v = F(.6f * t.lacunarity) * u + F(.8f * t.lacunarity) * v + F(12.9f); u = nu;
  }
  r = r * F(1.f / norm);
  if (t.type == 0) r = r + F(.5f);
  r = pow(max(r, 1e-4f), t.sharp);
  const F s = r * F(t.terraces), f = floor(s);
  r = mix(r, (f + smooth(.55f, 1.f, s - f)) * F(1.f / t.terraces), t.terrace);
  const F rad = sqrt(x * x + z * z) * F(2.f / t.size);
  r = r * (F(1.f) - smooth(1.f - t.edge, 1.f, rad));
  if (t.basin > 0) {
    const F dx = x - F(t.basinX), dz = z - F(t.basinZ);
    r = r * smooth(t.basin * .45f, t.basin * 1.4f, sqrt(dx * dx + dz * dz));
  }
  return F(t.base) + F(t.height) * r;
}
