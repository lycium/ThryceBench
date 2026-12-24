// RGB565 error diffusion: exact Floyd-Steinberg kernel with blue-noise threshold modulation (no worms).
// Four rows run in one SIMD register, skewed two pixels per row so that every dependency lies at a smaller
// skewed column u = x + 2*row. Four-row bands then pipeline across threads. Output is thread-count invariant.
#include <cstring>
#include "bluenoise.h"
#include "render.h"

namespace {
typedef float F16 __attribute__((vector_size(64)));
typedef int I16 __attribute__((vector_size(64)));
typedef float F4 __attribute__((vector_size(16)));
typedef int I4 __attribute__((vector_size(16)));
constexpr int kChunk = 64;
constexpr float kNoise = .55f;  // threshold modulation, in output steps

#if defined(__AVX512F__)  // GCC widens 128-bit shuffles through the stack (store-forward stall); cast instead
inline F16 widen(F4 a) { return F16(_mm512_castps128_ps512(__m128(a))); }
inline I16 spread(I4 a) { return I16(_mm512_permutexvar_epi32(_mm512_setr_epi32(0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 3), _mm512_castsi128_si512(__m128i(a)))); }
#else
inline F16 widen(F4 a) { return __builtin_shufflevector(a, a, 0, 1, 2, 3, 0, 1, 2, 3, 0, 1, 2, 3, 0, 1, 2, 3); }
inline I16 spread(I4 a) { return __builtin_shufflevector(a, a, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 3); }
#endif
inline F16 below(const float* a, F16 e) {  // error rows shifted down one, `a` entering on top
  F4 t; std::memcpy(&t, a, 16);
  return __builtin_shufflevector(widen(t), e, 0, 1, 2, 3, 16, 17, 18, 19, 20, 21, 22, 23, 24, 25, 26, 27);
}
struct alignas(64) Progress { std::atomic<int> u{0}; };
}  // namespace

void ditherRgb565(Pool& pool, const uint32_t* src, int stride, int w, int h, uint16_t* dst) {
  static const std::vector<float> noise = [] {  // [16 bands][64 columns][4 rows][4 channels], pre-skewed
    const auto& bn = blueNoise();
    std::vector<float> n(16 * 64 * 16);
    for (int b = 0; b < 16; ++b) for (int u = 0; u < 64; ++u) for (int k = 0; k < 4; ++k) for (int c = 0; c < 3; ++c)
      n[size_t(((b * 64 + u) * 4 + k) * 4 + c)] = .5f + kNoise * bn[size_t(((b * 4 + k + c * 23) & 63) * 64 + ((u - 2 * k + c * 37) & 63))];
    return n;
  }();
  const int bands = (h + 3) / 4, ring = pool.size() + 1, end = w + 6;
  const size_t line = size_t(w + 16) * 4;
  static std::vector<float> errors;
  static std::vector<Progress> progress;
  errors.resize(line * size_t(ring));
  if (int(progress.size()) < bands + 1) progress = std::vector<Progress>(size_t(bands) + 1);
  for (int b = 0; b <= bands; ++b) progress[size_t(b)].u.store(b ? 0 : end, std::memory_order_relaxed);
  // Row -1 carries noise instead of zeros so that the first scanlines have no start-up pattern.
  for (size_t i = 0; i < line; ++i) errors[i] = blueNoise()[(i * 1031) & 4095];

  pool.run(bands, [&](int b) {
    const float* above = errors.data() + line * size_t(b % ring) + 4;
    float* out = errors.data() + line * size_t((b + 1) % ring) + 4;
    std::fill(out - 4, out, 0.f);
    std::fill(out + w * 4, out + w * 4 + 8, 0.f);
    const float* bn = noise.data() + (b & 15) * 64 * 16;
    const uint32_t* s[4]; uint16_t* d[4];
    static thread_local std::vector<uint16_t> spill;  // rows past the bottom edge
    spill.resize(size_t(w));
    for (int k = 0; k < 4; ++k) { const int y = std::min(b * 4 + k, h - 1); s[k] = src + y * stride - 2 * k; d[k] = (b * 4 + k < h ? dst + y * w : spill.data()) - 2 * k; }
    F16 e1{}, e2{}, e3{};
    const F16 levels = {31.f / 2047, 63.f / 2047, 31.f / 1023, 0, 31.f / 2047, 63.f / 2047, 31.f / 1023, 0, 31.f / 2047, 63.f / 2047, 31.f / 1023, 0, 31.f / 2047, 63.f / 2047, 31.f / 1023, 0};
    const F16 top = {31, 63, 31, 0, 31, 63, 31, 0, 31, 63, 31, 0, 31, 63, 31, 0};
    const I16 place = {11, 5, 0, 0, 11, 5, 0, 0, 11, 5, 0, 0, 11, 5, 0, 0};
    const I16 shift = {0, 11, 22, 0, 0, 11, 22, 0, 0, 11, 22, 0, 0, 11, 22, 0}, bitsOf = {2047, 2047, 1023, 0, 2047, 2047, 1023, 0, 2047, 2047, 1023, 0, 2047, 2047, 1023, 0};
    for (int c = 0; c < end; c += kChunk) {
      const int stop = std::min(c + kChunk, end), need = std::min(stop + 8, end);
      while (progress[size_t(b)].u.load(std::memory_order_acquire) < need) cpuRelax();
      for (int u = c; u < stop; ++u) {
        const bool edge = u < 6 || u >= w;
        I4 px, in4 = I4{} - 1; I16 live{};
        if (edge) {
          int in[4];
          for (int k = 0; k < 4; ++k) in[k] = -int(unsigned(u - 2 * k) < unsigned(w));
          auto at = [&](int k) { return in[k] ? int(s[k][u]) : 0; };
          px = I4{at(0), at(1), at(2), at(3)}; in4 = I4{in[0], in[1], in[2], in[3]};
          live = spread(in4);
        } else px = I4{int(s[0][u]), int(s[1][u]), int(s[2][u]), int(s[3][u])};
        const I16 raw = spread(px);
        const int x = std::min(u, w);
        const F16 err = e1 * (7.f / 16) + below(above + (x + 1) * 4, e1) * (3.f / 16) + below(above + x * 4, e2) * (5.f / 16) + below(above + (x - 1) * 4, e3) * (1.f / 16);
        F16 n; std::memcpy(&n, bn + (u & 63) * 16, 64);
        const F16 v = __builtin_convertvector((raw >> shift) & bitsOf, F16) * levels + err;
        F16 q = __builtin_convertvector(__builtin_convertvector(v + n, I16), F16);
        q = q < 0.f ? F16{} : q; q = q > top ? top : q;
        F16 e = v - q;
        e = e > 1.f ? F16{} + 1.f : e; e = e < -1.f ? F16{} - 1.f : e;
        if (edge) e = live ? e : F16{};
        const I16 p = __builtin_convertvector(q, I16) << place;
        const I16 sum = p | __builtin_shufflevector(p, p, 1, 1, 1, 1, 5, 5, 5, 5, 9, 9, 9, 9, 13, 13, 13, 13) | __builtin_shufflevector(p, p, 2, 2, 2, 2, 6, 6, 6, 6, 10, 10, 10, 10, 14, 14, 14, 14);
        const I4 code = __builtin_shufflevector(sum, sum, 0, 4, 8, 12);
        if (!edge) { d[0][u] = uint16_t(code[0]); d[1][u] = uint16_t(code[1]); d[2][u] = uint16_t(code[2]); d[3][u] = uint16_t(code[3]); }
        else for (int k = 0; k < 4; ++k) if (in4[k]) d[k][u] = uint16_t(code[k]);
        if (u >= 6) { const F4 last = __builtin_shufflevector(e, e, 12, 13, 14, 15); std::memcpy(out + (u - 6) * 4, &last, 16); }
        e3 = e2; e2 = e1; e1 = e;
      }
      progress[size_t(b) + 1].u.store(stop, std::memory_order_release);
    }
  }, pool.size() > 8 ? pool.size() / 2 : pool.size());  // latency-bound: SMT siblings only add jitter
}
