#include "noise.h"

namespace th {

uint8_t Noise::perm[512];

static const float g2x[8] = {1, -1, 1, -1, 1, -1, 0, 0};
static const float g2y[8] = {1, 1, -1, -1, 0, 0, 1, -1};
static const float g3[16][3] = {
  {1,1,0},{-1,1,0},{1,-1,0},{-1,-1,0},
  {1,0,1},{-1,0,1},{1,0,-1},{-1,0,-1},
  {0,1,1},{0,-1,1},{0,1,-1},{0,-1,-1},
  {1,1,0},{0,-1,1},{-1,1,0},{0,-1,-1}
};

void Noise::init(uint32_t seed) {
  uint8_t p[256];
  for (int i = 0; i < 256; i++) p[i] = (uint8_t)i;
  uint64_t st = splitmix64(seed * 2654435761u + 12345u);
  for (int i = 255; i > 0; i--) {
    st = splitmix64(st);
    int j = (int)(st % (uint64_t)(i + 1));
    uint8_t t = p[i]; p[i] = p[j]; p[j] = t;
  }
  for (int i = 0; i < 512; i++) perm[i] = p[i & 255];
}

static inline float fade(float t) { return t * t * t * (t * (t * 6.f - 15.f) + 10.f); }

float Noise::perlin2(float x, float y) {
  int X = (int)std::floor(x) & 255, Y = (int)std::floor(y) & 255;
  x -= std::floor(x); y -= std::floor(y);
  float u = fade(x), v = fade(y);
  int h00 = perm[perm[X] + Y] & 7, h10 = perm[perm[X + 1] + Y] & 7;
  int h01 = perm[perm[X] + Y + 1] & 7, h11 = perm[perm[X + 1] + Y + 1] & 7;
  float n00 = g2x[h00] * x + g2y[h00] * y;
  float n10 = g2x[h10] * (x - 1) + g2y[h10] * y;
  float n01 = g2x[h01] * x + g2y[h01] * (y - 1);
  float n11 = g2x[h11] * (x - 1) + g2y[h11] * (y - 1);
  float a = n00 + u * (n10 - n00), b = n01 + u * (n11 - n01);
  return (a + v * (b - a)) * 1.41421356f; // normalize ~[-1,1]
}

float Noise::perlin3(float x, float y, float z) {
  int X = (int)std::floor(x) & 255, Y = (int)std::floor(y) & 255, Z = (int)std::floor(z) & 255;
  x -= std::floor(x); y -= std::floor(y); z -= std::floor(z);
  float u = fade(x), v = fade(y), w = fade(z);
  int A = perm[X] + Y, AA = perm[A] + Z, AB = perm[A + 1] + Z;
  int B = perm[X + 1] + Y, BA = perm[B] + Z, BB = perm[B + 1] + Z;
  auto grad = [&](int h, float dx, float dy, float dz) {
    const float* g3v = g3[perm[h] & 15];
    return g3v[0] * dx + g3v[1] * dy + g3v[2] * dz;
  };
  float n000 = grad(AA, x, y, z),     n100 = grad(BA, x - 1, y, z);
  float n010 = grad(AB, x, y - 1, z), n110 = grad(BB, x - 1, y - 1, z);
  float n001 = grad(AA + 1, x, y, z - 1),     n101 = grad(BA + 1, x - 1, y, z - 1);
  float n011 = grad(AB + 1, x, y - 1, z - 1), n111 = grad(BB + 1, x - 1, y - 1, z - 1);
  float x00 = n000 + u * (n100 - n000), x10 = n010 + u * (n110 - n010);
  float x01 = n001 + u * (n101 - n001), x11 = n011 + u * (n111 - n011);
  float y0 = x00 + v * (x10 - x00), y1 = x01 + v * (x11 - x01);
  return (y0 + w * (y1 - y0)) * 1.15470054f;
}

float Noise::fbm2(float x, float y, int oct, float lac, float gain) {
  float sum = 0, amp = 1, tot = 0, f = 1;
  for (int i = 0; i < oct; i++) {
    sum += amp * perlin2(x * f, y * f);
    tot += amp; amp *= gain; f *= lac;
  }
  return sum / tot;
}

float Noise::fbm3(float x, float y, float z, int oct, float lac, float gain) {
  float sum = 0, amp = 1, tot = 0, f = 1;
  for (int i = 0; i < oct; i++) {
    sum += amp * perlin3(x * f, y * f, z * f);
    tot += amp; amp *= gain; f *= lac;
  }
  return sum / tot;
}

float Noise::ridged2(float x, float y, int oct, float lac, float gain) {
  float sum = 0, amp = 1, tot = 0, f = 1, pw = 1;
  for (int i = 0; i < oct; i++) {
    float n = perlin2(x * f, y * f);
    float r = 1.f - std::fabs(n);
    r *= r;
    sum += amp * r * pw;
    pw = r * 0.5f + 0.5f;
    tot += amp; amp *= gain; f *= lac;
  }
  return sum / tot; // ~[0,1]
}

float Noise::turbulence2(float x, float y, int oct, float lac, float gain) {
  float sum = 0, amp = 1, tot = 0, f = 1;
  for (int i = 0; i < oct; i++) {
    sum += amp * std::fabs(perlin2(x * f, y * f));
    tot += amp; amp *= gain; f *= lac;
  }
  return sum / tot; // ~[0,1]
}

} // namespace th
