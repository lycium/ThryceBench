// Fixed-width SPMD types: native AVX-512 (16 lanes), or an auto-vectorised 8-lane fallback for any ISA.
#pragma once
#include <cmath>
#include <cstdint>
#include <cstring>
#if defined(__AVX512F__) && defined(__AVX512DQ__)
#include <immintrin.h>
inline constexpr int W = 16;
struct M { __mmask16 m; };
struct I {
  __m512i v;
  I() = default;
  I(int a) : v(_mm512_set1_epi32(a)) {}
  I(__m512i a) : v(a) {}
};
struct F {
  __m512 v;
  F() = default;
  F(float a) : v(_mm512_set1_ps(a)) {}
  F(__m512 a) : v(a) {}
};
inline M operator&(M a, M b) { return {__mmask16(a.m & b.m)}; }
inline M operator|(M a, M b) { return {__mmask16(a.m | b.m)}; }
inline M operator^(M a, M b) { return {__mmask16(a.m ^ b.m)}; }
inline M operator~(M a) { return {__mmask16(~a.m)}; }
inline unsigned bits(M a) { return a.m; }
inline M maskFrom(unsigned b) { return {__mmask16(b)}; }
inline F operator+(F a, F b) { return _mm512_add_ps(a.v, b.v); }
inline F operator-(F a, F b) { return _mm512_sub_ps(a.v, b.v); }
inline F operator*(F a, F b) { return _mm512_mul_ps(a.v, b.v); }
inline F operator/(F a, F b) { return _mm512_div_ps(a.v, b.v); }
inline M operator<(F a, F b) { return {_mm512_cmp_ps_mask(a.v, b.v, _CMP_LT_OQ)}; }
inline M operator<=(F a, F b) { return {_mm512_cmp_ps_mask(a.v, b.v, _CMP_LE_OQ)}; }
inline F sel(M m, F a, F b) { return _mm512_mask_blend_ps(m.m, b.v, a.v); }
inline I sel(M m, I a, I b) { return _mm512_mask_blend_epi32(m.m, b.v, a.v); }
inline F min(F a, F b) { return _mm512_min_ps(a.v, b.v); }
inline F max(F a, F b) { return _mm512_max_ps(a.v, b.v); }
inline F sqrt(F a) { return _mm512_sqrt_ps(a.v); }
inline F floor(F a) { return _mm512_roundscale_ps(a.v, _MM_FROUND_TO_NEG_INF | _MM_FROUND_NO_EXC); }
inline F abs(F a) { return _mm512_abs_ps(a.v); }
inline I operator+(I a, I b) { return _mm512_add_epi32(a.v, b.v); }
inline I operator-(I a, I b) { return _mm512_sub_epi32(a.v, b.v); }
inline I operator*(I a, I b) { return _mm512_mullo_epi32(a.v, b.v); }
inline I operator&(I a, I b) { return _mm512_and_si512(a.v, b.v); }
inline I operator|(I a, I b) { return _mm512_or_si512(a.v, b.v); }
inline I operator^(I a, I b) { return _mm512_xor_si512(a.v, b.v); }
inline I operator<<(I a, int n) { return _mm512_slli_epi32(a.v, unsigned(n)); }
inline I shr(I a, int n) { return _mm512_srli_epi32(a.v, unsigned(n)); }
inline I sar(I a, int n) { return _mm512_srai_epi32(a.v, unsigned(n)); }
inline I shlv(I a, I n) { return _mm512_sllv_epi32(a.v, n.v); }
inline I sarv(I a, I n) { return _mm512_srav_epi32(a.v, n.v); }
inline M operator==(I a, I b) { return {_mm512_cmpeq_epi32_mask(a.v, b.v)}; }
inline M operator<(I a, I b) { return {_mm512_cmplt_epi32_mask(a.v, b.v)}; }
inline I min(I a, I b) { return _mm512_min_epi32(a.v, b.v); }
inline I max(I a, I b) { return _mm512_max_epi32(a.v, b.v); }
inline F toF(I a) { return _mm512_cvtepi32_ps(a.v); }
inline I toI(F a) { return _mm512_cvttps_epi32(a.v); }
inline F asF(I a) { return _mm512_castsi512_ps(a.v); }
inline I asI(F a) { return _mm512_castps_si512(a.v); }
inline F load(const float* p) { return _mm512_loadu_ps(p); }
inline void store(float* p, F a) { _mm512_storeu_ps(p, a.v); }
inline void store(int* p, I a) { _mm512_storeu_si512(p, a.v); }
inline F gather(const float* p, I i) { return _mm512_i32gather_ps(i.v, p, 4); }
inline I gather(const int* p, I i) { return _mm512_i32gather_epi32(i.v, p, 4); }
inline F table16(const float* t, I i) { return _mm512_permutexvar_ps(i.v, _mm512_load_ps(t)); }  // uses the low 4 bits
#else
inline constexpr int W = 8;
typedef float Fv __attribute__((vector_size(32)));
typedef int Iv __attribute__((vector_size(32)));
typedef unsigned Uv __attribute__((vector_size(32)));
struct M { Iv m; };
struct I { Iv v; I() = default; I(int a) : v(Iv{} + a) {} I(Iv a) : v(a) {} };
struct F { Fv v; F() = default; F(float a) : v(Fv{} + a) {} F(Fv a) : v(a) {} };
#define EACH for (int k = 0; k < W; ++k)
inline M operator&(M a, M b) { return {a.m & b.m}; }
inline M operator|(M a, M b) { return {a.m | b.m}; }
inline M operator^(M a, M b) { return {a.m ^ b.m}; }
inline M operator~(M a) { return {~a.m}; }
inline unsigned bits(M a) { unsigned r = 0; EACH r |= unsigned(a.m[k] & 1) << k; return r; }
inline M maskFrom(unsigned b) { M r; EACH r.m[k] = -int(b >> k & 1u); return r; }
inline F operator+(F a, F b) { return a.v + b.v; }
inline F operator-(F a, F b) { return a.v - b.v; }
inline F operator*(F a, F b) { return a.v * b.v; }
inline F operator/(F a, F b) { return a.v / b.v; }
inline M operator<(F a, F b) { return {a.v < b.v}; }
inline M operator<=(F a, F b) { return {a.v <= b.v}; }
inline F sel(M m, F a, F b) { return m.m ? a.v : b.v; }
inline I sel(M m, I a, I b) { return m.m ? a.v : b.v; }
inline F min(F a, F b) { return a.v < b.v ? a.v : b.v; }
inline F max(F a, F b) { return a.v > b.v ? a.v : b.v; }
inline F sqrt(F a) { F r; EACH r.v[k] = __builtin_sqrtf(a.v[k]); return r; }
inline F floor(F a) { F r; EACH r.v[k] = __builtin_floorf(a.v[k]); return r; }
inline F abs(F a) { return a.v < 0 ? -a.v : a.v; }
inline I operator+(I a, I b) { return Iv(Uv(a.v) + Uv(b.v)); }
inline I operator-(I a, I b) { return Iv(Uv(a.v) - Uv(b.v)); }
inline I operator*(I a, I b) { return Iv(Uv(a.v) * Uv(b.v)); }
inline I operator&(I a, I b) { return a.v & b.v; }
inline I operator|(I a, I b) { return a.v | b.v; }
inline I operator^(I a, I b) { return a.v ^ b.v; }
inline I operator<<(I a, int n) { return Iv(Uv(a.v) << n); }
inline I shr(I a, int n) { return Iv(Uv(a.v) >> n); }
inline I sar(I a, int n) { return a.v >> n; }
inline I shlv(I a, I n) { return Iv(Uv(a.v) << Uv(n.v)); }
inline I sarv(I a, I n) { return a.v >> n.v; }
inline M operator==(I a, I b) { return {a.v == b.v}; }
inline M operator<(I a, I b) { return {a.v < b.v}; }
inline I min(I a, I b) { return a.v < b.v ? a.v : b.v; }
inline I max(I a, I b) { return a.v > b.v ? a.v : b.v; }
inline F toF(I a) { return __builtin_convertvector(a.v, Fv); }
inline I toI(F a) { return __builtin_convertvector(a.v, Iv); }
inline F asF(I a) { F r; std::memcpy(&r, &a, sizeof r); return r; }
inline I asI(F a) { I r; std::memcpy(&r, &a, sizeof r); return r; }
inline F load(const float* p) { F r; std::memcpy(&r, p, sizeof r); return r; }
inline void store(float* p, F a) { std::memcpy(p, &a, sizeof a); }
inline void store(int* p, I a) { std::memcpy(p, &a, sizeof a); }
inline F gather(const float* p, I i) { F r; EACH r.v[k] = p[i.v[k]]; return r; }
inline I gather(const int* p, I i) { I r; EACH r.v[k] = p[i.v[k]]; return r; }
inline F table16(const float* t, I i) { return gather(t, i & I(15)); }
#undef EACH
#endif

inline F operator-(F a) { return F(0.f) - a; }
inline F& operator+=(F& a, F b) { return a = a + b; }
inline F& operator*=(F& a, F b) { return a = a * b; }
inline M& operator&=(M& a, M b) { return a = a & b; }
inline M& operator|=(M& a, M b) { return a = a | b; }
inline M operator>(F a, F b) { return b < a; }
inline M operator>=(F a, F b) { return b <= a; }
inline M operator>(I a, I b) { return b < a; }
inline M operator>=(I a, I b) { return ~(a < b); }
inline bool any(M m) { return bits(m) != 0; }
inline bool all(M m) { return bits(m) == (1u << W) - 1u; }
inline M none() { return maskFrom(0); }
inline M full() { return maskFrom((1u << W) - 1u); }
inline F clamp(F a, F lo, F hi) { return min(max(a, lo), hi); }
inline F sat(F a) { return clamp(a, 0.f, 1.f); }
inline F mix(F a, F b, F t) { return a + (b - a) * t; }
inline F smooth(F e0, F e1, F x) { const F t = sat((x - e0) / (e1 - e0)); return t * t * (F(3.f) - F(2.f) * t); }
inline I floorI(F a) { return toI(floor(a)); }
inline F signOf(F x) { return asF((asI(x) & I(int(0x80000000u))) | asI(F(1.f))); }

inline F exp2(F x) {
  x = clamp(x, -100.f, 100.f);
  const F i = floor(x), f = x - i;
  const F p = F(1.f) + f * (F(.6931472f) + f * (F(.2402265f) + f * (F(.0555041f) + f * (F(.0096181f) + f * F(.0013392f)))));
  return asF(asI(p) + (toI(i) << 23));
}
inline F log2(F x) {
  const I b = asI(max(x, 1e-30f)), e = (b - I(0x3f3504f3)) & I(int(0xff800000u));  // mantissa in [sqrt(.5), sqrt(2))
  const F f = asF(b - e) - F(1.f), s = f / (f + F(2.f)), z = s * s;
  return toF(sar(e, 23)) + s * (F(2.8853900f) + z * (F(.9617967f) + z * (F(.5770780f) + z * F(.4121984f))));
}
inline F exp(F x) { return exp2(x * F(1.442695f)); }
inline F pow(F x, F y) { return exp2(log2(x) * y); }
inline F sinTau(F x) {  // sin(2 pi x)
  x = x - floor(x + F(.5f));
  const F q = F(.25f) - abs(abs(x) - F(.25f)), z = q * q;
  const F s = q * (F(6.2831853f) + z * (F(-41.3417022f) + z * (F(81.6052493f) + z * F(-76.7058598f) + z * z * F(42.0586940f))));
  return s * signOf(x);
}

struct V3 {
  F x, y, z;
  V3() = default;
  V3(F a, F b, F c) : x(a), y(b), z(c) {}
  explicit V3(F a) : x(a), y(a), z(a) {}
  V3(const vec3& a) : x(a.x), y(a.y), z(a.z) {}
};
inline V3 operator+(const V3& a, const V3& b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
inline V3 operator-(const V3& a, const V3& b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
inline V3 operator*(const V3& a, const V3& b) { return {a.x * b.x, a.y * b.y, a.z * b.z}; }
inline V3 operator*(const V3& a, F s) { return {a.x * s, a.y * s, a.z * s}; }
inline F dot(const V3& a, const V3& b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
inline V3 normalize(const V3& a) { return a * (F(1.f) / sqrt(max(dot(a, a), 1e-20f))); }
inline V3 mix(const V3& a, const V3& b, F t) { return {mix(a.x, b.x, t), mix(a.y, b.y, t), mix(a.z, b.z, t)}; }
inline V3 sel(M m, const V3& a, const V3& b) { return {sel(m, a.x, b.x), sel(m, a.y, b.y), sel(m, a.z, b.z)}; }
