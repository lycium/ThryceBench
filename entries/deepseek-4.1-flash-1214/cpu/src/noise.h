#pragma once
#include <cmath>
#include <cstdint>

// Classic Perlin gradient noise with a seeded permutation table, plus
// fbm / ridged multifractal (Musgrave) helpers and a periodic 2-D variant
// used to bake seamless cloud textures.
namespace nz {
inline int perm[512];
inline uint32_t rngState = 0x1234567u;

inline uint32_t nextU32() {
  // xorshift32
  uint32_t x = rngState;
  x ^= x << 13; x ^= x >> 17; x ^= x << 5;
  rngState = x;
  return x;
}

inline void seed(uint32_t s) {
  int p[256];
  for (int i = 0; i < 256; ++i) p[i] = i;
  rngState = s * 2654435761u + 0x9e3779b9u;
  if (rngState == 0) rngState = 0x1234567u;
  for (int i = 255; i > 0; --i) {
    int j = int(nextU32() % uint32_t(i + 1));
    int t = p[i]; p[i] = p[j]; p[j] = t;
  }
  for (int i = 0; i < 512; ++i) perm[i] = p[i & 255];
}

inline float fade(float t) { return t * t * t * (t * (t * 6.0f - 15.0f) + 10.0f); }
inline float lerp(float a, float b, float t) { return a + (b - a) * t; }

inline float grad2(int h, float x, float y) {
  switch (h & 7) {
    case 0: return x + y;
    case 1: return x - y;
    case 2: return -x + y;
    case 3: return -x - y;
    case 4: return x;
    case 5: return -x;
    case 6: return y;
    default: return -y;
  }
}

inline float grad3(int h, float x, float y, float z) {
  switch (h & 15) {
    case 0: return x + y;
    case 1: return -x + y;
    case 2: return x - y;
    case 3: return -x - y;
    case 4: return x + z;
    case 5: return -x + z;
    case 6: return x - z;
    case 7: return -x - z;
    case 8: return y + z;
    case 9: return -y + z;
    case 10: return y - z;
    case 11: return -y - z;
    case 12: return y + x;
    case 13: return -y + z;
    case 14: return y - x;
    default: return -y - z;
  }
}

inline float noise2(float x, float y) {
  float fx = std::floor(x), fy = std::floor(y);
  int X = int(fx) & 255, Y = int(fy) & 255;
  x -= fx; y -= fy;
  float u = fade(x), v = fade(y);
  int A = perm[X] + Y, B = perm[X + 1] + Y;
  int h00 = perm[A], h10 = perm[B], h01 = perm[A + 1], h11 = perm[B + 1];
  float n00 = grad2(h00, x, y), n10 = grad2(h10, x - 1, y);
  float n01 = grad2(h01, x, y - 1), n11 = grad2(h11, x - 1, y - 1);
  return lerp(lerp(n00, n10, u), lerp(n01, n11, u), v);
}

inline float noise3(float x, float y, float z) {
  float fx = std::floor(x), fy = std::floor(y), fz = std::floor(z);
  int X = int(fx) & 255, Y = int(fy) & 255, Z = int(fz) & 255;
  x -= fx; y -= fy; z -= fz;
  float u = fade(x), v = fade(y), w = fade(z);
  int A = perm[X] + Y, AA = perm[A] + Z, AB = perm[A + 1] + Z;
  int B = perm[X + 1] + Y, BA = perm[B] + Z, BB = perm[B + 1] + Z;
  float n000 = grad3(perm[AA], x, y, z), n100 = grad3(perm[BA], x - 1, y, z);
  float n010 = grad3(perm[AB], x, y - 1, z), n110 = grad3(perm[BB], x - 1, y - 1, z);
  float n001 = grad3(perm[AA + 1], x, y, z - 1), n101 = grad3(perm[BA + 1], x - 1, y, z - 1);
  float n011 = grad3(perm[AB + 1], x, y - 1, z - 1), n111 = grad3(perm[BB + 1], x - 1, y - 1, z - 1);
  return lerp(lerp(lerp(n000, n100, u), lerp(n010, n110, u), v),
              lerp(lerp(n001, n101, u), lerp(n011, n111, u), v), w);
}

// Seamless periodic 2-D Perlin noise; per must be a power of two (<= 256).
inline float pnoise2(float x, float y, int per) {
  float fx = std::floor(x), fy = std::floor(y);
  int ix = int(fx), iy = int(fy);
  x -= fx; y -= fy;
  int m = per - 1;
  int X0 = ((ix % per) + per) & m, X1 = (X0 + 1) & m;
  int Y0 = ((iy % per) + per) & m, Y1 = (Y0 + 1) & m;
  float u = fade(x), v = fade(y);
  int p00 = perm[(perm[X0 & 255] + Y0) & 255];
  int p10 = perm[(perm[X1 & 255] + Y0) & 255];
  int p01 = perm[(perm[X0 & 255] + Y1) & 255];
  int p11 = perm[(perm[X1 & 255] + Y1) & 255];
  float n00 = grad2(p00, x, y), n10 = grad2(p10, x - 1, y);
  float n01 = grad2(p01, x, y - 1), n11 = grad2(p11, x - 1, y - 1);
  return lerp(lerp(n00, n10, u), lerp(n01, n11, u), v);
}

inline float fbm2(float x, float y, int oct, float lac, float gain) {
  float sum = 0, amp = 1, norm = 0;
  for (int i = 0; i < oct; ++i) {
    sum += amp * noise2(x, y);
    norm += amp;
    x = x * lac + 17.3f;
    y = y * lac - 9.1f;
    amp *= gain;
  }
  return sum / (norm > 0 ? norm : 1);
}

inline float ridged2(float x, float y, int oct, float lac, float gain) {
  float sum = 0, amp = 1, norm = 0;
  for (int i = 0; i < oct; ++i) {
    float n = noise2(x, y);
    n = 1.0f - std::fabs(n);
    n *= n;
    sum += amp * n;
    norm += amp;
    x = x * lac + 5.7f;
    y = y * lac + 3.3f;
    amp *= gain;
  }
  return sum / (norm > 0 ? norm : 1);
}

inline float fbm3(float x, float y, float z, int oct, float lac, float gain) {
  float sum = 0, amp = 1, norm = 0;
  for (int i = 0; i < oct; ++i) {
    sum += amp * noise3(x, y, z);
    norm += amp;
    x = x * lac + 11.1f;
    y = y * lac - 7.7f;
    z = z * lac + 4.3f;
    amp *= gain;
  }
  return sum / (norm > 0 ? norm : 1);
}

inline float turbulence3(float x, float y, float z, int oct, float lac, float gain) {
  float sum = 0, amp = 1, norm = 0;
  for (int i = 0; i < oct; ++i) {
    sum += amp * std::fabs(noise3(x, y, z));
    norm += amp;
    x = x * lac + 13.1f;
    y = y * lac + 2.7f;
    z = z * lac - 6.3f;
    amp *= gain;
  }
  return sum / (norm > 0 ? norm : 1);
}

// Periodic fbm for tileable cloud LUTs.
inline float pfbm2(float x, float y, int per, int oct, float lac, float gain) {
  float sum = 0, amp = 1, norm = 0;
  int p = per;
  for (int i = 0; i < oct; ++i) {
    sum += amp * pnoise2(x, y, p);
    norm += amp;
    x *= lac; y *= lac;
    p *= 2;
    if (p > 256) p = 256;
    amp *= gain;
    x += 3.1f * float(i + 1);
    y += 1.7f * float(i + 1);
  }
  return sum / (norm > 0 ? norm : 1);
}

inline uint32_t hashU32(uint32_t x) {
  x ^= x >> 16; x *= 0x7feb352du; x ^= x >> 15; x *= 0x846ca68bu; x ^= x >> 16;
  return x;
}
}  // namespace nz
