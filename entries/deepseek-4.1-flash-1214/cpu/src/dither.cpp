#include "dither.h"
#include <algorithm>
#include <cstring>
#include <vector>

namespace {
inline int q565(float v, float scale, int maxq) {
  int q = int(v * scale + 0.5f);
  if (q < 0) q = 0;
  if (q > maxq) q = maxq;
  return q;
}
}  // namespace

// Parallel Floyd-Steinberg error diffusion into packed RGB565.
// The frame is split into horizontal bands processed concurrently. Each band
// streams two rows of error state, pushes its bottom-row error across the band
// boundary, and a second pass refines every band with its neighbour's boundary
// error so the seams vanish while every worker stays cache-friendly.
void ditherRgb565(ThreadPool& pool, const float* rgb, int w, int h, float exposure, uint16_t* out) {
  if (w <= 0 || h <= 0) return;
  const int T = pool.size();
  int bands = std::min(T, h);
  if (bands < 1) bands = 1;
  const size_t rowF = size_t(w) * 3;
  const float kR = 31.0f / 255.0f, kG = 63.0f / 255.0f, kB = 31.0f / 255.0f;
  const float eR = 255.0f / 31.0f, eG = 255.0f / 63.0f, eB = 255.0f / 31.0f;
  const float w7 = 7.0f / 16.0f, w3 = 3.0f / 16.0f, w5 = 5.0f / 16.0f, w1 = 1.0f / 16.0f;
  std::vector<float> scratch(size_t(bands) * 2 * rowF, 0.0f);
  std::vector<float> boundaryIn(size_t(bands) * rowF, 0.0f);
  std::vector<float> boundaryOut(size_t(bands) * rowF, 0.0f);
  const int passes = 2;
  for (int pass = 0; pass < passes; ++pass) {
    pool.parallelFor(bands, [&](int b) {
      const int y0 = int((long long)b * h / bands);
      const int y1 = int((long long)(b + 1) * h / bands);
      if (y0 >= y1) return;
      float* c = scratch.data() + size_t(b) * 2 * rowF;
      float* n = c + rowF;
      if (pass == 0) std::memset(c, 0, rowF * sizeof(float));
      else std::memcpy(c, boundaryIn.data() + size_t(b) * rowF, rowF * sizeof(float));
      std::memset(n, 0, rowF * sizeof(float));
      for (int y = y0; y < y1; ++y) {
        const size_t rowBase = size_t(y) * size_t(w) * 3;
        for (int x = 0; x < w; ++x) {
          const size_t i = rowBase + size_t(x) * 3;
          float br = rgb[i + 0] * exposure * 255.0f;
          float bg = rgb[i + 1] * exposure * 255.0f;
          float bb = rgb[i + 2] * exposure * 255.0f;
          br = br < 0.0f ? 0.0f : (br > 255.0f ? 255.0f : br);
          bg = bg < 0.0f ? 0.0f : (bg > 255.0f ? 255.0f : bg);
          bb = bb < 0.0f ? 0.0f : (bb > 255.0f ? 255.0f : bb);
          const int e = x * 3;
          float r = br + c[e + 0], g = bg + c[e + 1], bl = bb + c[e + 2];
          int qr = q565(r, kR, 31), qg = q565(g, kG, 63), qb = q565(bl, kB, 31);
          float dr = r - float(qr) * eR, dg = g - float(qg) * eG, db = bl - float(qb) * eB;
          out[size_t(y) * size_t(w) + size_t(x)] = uint16_t((qr << 11) | (qg << 5) | qb);
          if (x + 1 < w) {
            c[e + 3] += dr * w7;
            c[e + 4] += dg * w7;
            c[e + 5] += db * w7;
          }
          if (x > 0) {
            n[e - 3] += dr * w3;
            n[e - 2] += dg * w3;
            n[e - 1] += db * w3;
          }
          n[e + 0] += dr * w5;
          n[e + 1] += dg * w5;
          n[e + 2] += db * w5;
          if (x + 1 < w) {
            n[e + 3] += dr * w1;
            n[e + 4] += dg * w1;
            n[e + 5] += db * w1;
          }
        }
        std::swap(c, n);
        std::memset(n, 0, rowF * sizeof(float));
      }
      // c now holds the errors pushed below the band.
      std::memcpy(boundaryOut.data() + size_t(b) * rowF, c, rowF * sizeof(float));
    });
    if (pass + 1 < passes) {
      std::memset(boundaryIn.data(), 0, rowF * sizeof(float));
      for (int b = 1; b < bands; ++b)
        std::memcpy(boundaryIn.data() + size_t(b) * rowF, boundaryOut.data() + size_t(b - 1) * rowF,
                    rowF * sizeof(float));
    }
  }
  (void)w3;
}
