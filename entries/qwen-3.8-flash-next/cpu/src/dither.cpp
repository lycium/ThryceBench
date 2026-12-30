#include "dither.h"
#include <algorithm>
#include <atomic>
#include <thread>
#include <vector>
#include <cmath>

#ifndef THRYCE_PAUSE
#if defined(__x86_64__) || defined(__i386__)
#include <immintrin.h>
#define THRYCE_PAUSE() _mm_pause()
#else
#define THRYCE_PAUSE() ((void)0)
#endif
#endif

namespace th {

namespace {
inline int quant5(float v) {
  int r = (int)(v * 31.f + 0.5f);
  return r < 0 ? 0 : (r > 31 ? 31 : r);
}
inline int quant6(float v) {
  int r = (int)(v * 63.f + 0.5f);
  return r < 0 ? 0 : (r > 63 ? 63 : r);
}
} // namespace

// Wavefront-parallel error diffusion into RGB565.
//
// The image is split into S vertical stripes (one per worker). Error diffusion
// flows right and down, so stripe s may begin row r once stripe s-1 has
// finished row r: the same-row boundary error (from the neighbour's last
// column) is final by then, and the diagonal error was published a row
// earlier. A diagonal wavefront keeps all workers busy; makespan overhead is
// only ~S extra stripe-rows. Errors that would flow leftwards across a stripe
// boundary are dropped (single-column effect, invisible after quantisation) -
// the standard trade-off of parallel error diffusion.
void ditherRGB565(const float* src, uint16_t* dst, int w, int h, int threads, DitherKind kind) {
  if (w <= 0 || h <= 0) return;
  // stripes of >=64 px so wavefront synchronisation stays negligible
  int S = std::max(1, std::min(threads, h));
  S = std::min(S, std::max(1, w / 64));

  int bw = std::max(0, S - 1);
  std::vector<float> carryH((size_t)bw * h * 3, 0.f); // from (x-1,y)
  std::vector<float> carryL((size_t)bw * h * 3, 0.f); // from (x-1,y-1) right-down term
  std::vector<std::atomic<int>> done(S);
  for (int i = 0; i < S; i++) done[i].store(0, std::memory_order_relaxed);

  float wR, wDL, wD, wDR; // right, down-left, down, right-down
  switch (kind) {
  case DITHER_SIERRA_LITE: wR = 0.5f; wDL = 0.25f; wD = 0.25f; wDR = 0.f; break;
  case DITHER_ATKINSON:    wR = 1.f / 8.f; wDL = 1.f / 8.f; wD = 1.f / 8.f; wDR = 1.f / 8.f; break;
  default:                 wR = 7.f / 16.f; wDL = 3.f / 16.f; wD = 5.f / 16.f; wDR = 1.f / 16.f; break;
  }

  auto stripe = [&](int s) {
    int x0 = (int)((long long)w * s / S), x1 = (int)((long long)w * (s + 1) / S);
    if (x0 >= x1) { done[s].store(h, std::memory_order_release); return; }
    const int sw = x1 - x0;
    std::vector<float> errA((size_t)sw * 3, 0.f), errB((size_t)sw * 3, 0.f);
    const float* cH = s > 0 ? carryH.data() + (size_t)(s - 1) * h * 3 : nullptr;
    const float* cL = s > 0 ? carryL.data() + (size_t)(s - 1) * h * 3 : nullptr;
    float* oH = s < S - 1 ? carryH.data() + (size_t)s * h * 3 : nullptr;
    float* oL = s < S - 1 ? carryL.data() + (size_t)s * h * 3 : nullptr;

    for (int y = 0; y < h; y++) {
      if (s > 0) {
        const std::atomic<int>& d = done[s - 1];
        int spins = 0;
        while (d.load(std::memory_order_acquire) <= y) {
          if (++spins < 128) THRYCE_PAUSE();
          else { std::this_thread::yield(); spins = 0; }
        }
      }
      for (int x = x0; x < x1; x++) {
        size_t i = ((size_t)y * w + x) * 3;
        size_t e = (size_t)(x - x0) * 3;
        float r = src[i] + errA[e];
        float g = src[i + 1] + errA[e + 1];
        float b = src[i + 2] + errA[e + 2];
        if (s > 0 && x == x0) {
          r += cH[y * 3] + cL[y * 3];
          g += cH[y * 3 + 1] + cL[y * 3 + 1];
          b += cH[y * 3 + 2] + cL[y * 3 + 2];
        }
        int r5 = quant5(r), g6 = quant6(g), b5 = quant5(b);
        float er = r - (float)r5 / 31.f, eg = g - (float)g6 / 63.f, eb = b - (float)b5 / 31.f;
        dst[(size_t)y * w + x] = (uint16_t)((r5 << 11) | (g6 << 5) | b5);

        // shift next-row errors into current
        errA[e] = errB[e]; errA[e + 1] = errB[e + 1]; errA[e + 2] = errB[e + 2];
        errB[e] = 0.f; errB[e + 1] = 0.f; errB[e + 2] = 0.f;

        bool lastCol = (x + 1 == x1);
        // right (same row)
        if (!lastCol) { errB[e + 3] += er * wR; errB[e + 4] += eg * wR; errB[e + 5] += eb * wR; }
        else if (oH)  { oH[y * 3] += er * wR; oH[y * 3 + 1] += eg * wR; oH[y * 3 + 2] += eb * wR; }
        // down-left (dropped at stripe start)
        if (x - 1 >= x0) {
          size_t el = (size_t)(x - 1 - x0) * 3;
          errB[el] += er * wDL; errB[el + 1] += eg * wDL; errB[el + 2] += eb * wDL;
        }
        // down
        errB[e] += er * wD; errB[e + 1] += eg * wD; errB[e + 2] += eb * wD;
        // down-right (may leave the stripe into row y+1 of the neighbour)
        if (!lastCol) { errB[e + 3] += er * wDR; errB[e + 4] += eg * wDR; errB[e + 5] += eb * wDR; }
        else if (oL && y + 1 < h) {
          oL[(size_t)(y + 1) * 3] += er * wDR; oL[(size_t)(y + 1) * 3 + 1] += eg * wDR; oL[(size_t)(y + 1) * 3 + 2] += eb * wDR;
        }
      }
      done[s].store(y + 1, std::memory_order_release);
    }
  };

  if (S == 1) { stripe(0); return; }
  std::vector<std::thread> ts;
  ts.reserve(S - 1);
  for (int s = 1; s < S; s++) ts.emplace_back(stripe, s);
  stripe(0);
  for (auto& t : ts) t.join();
}

} // namespace th
