#pragma once

#include "vec.hpp"

#if defined(__AVX512F__)
#include <immintrin.h>
#endif

namespace thryce::noise {

// Deterministic Ken Perlin improved gradient permutation table (seeded per call via xor or offset)
alignas(64) inline constexpr uint8_t kPerm[512] = {
    151,160,137,91,90,15,131,13,201,95,96,53,194,233,7,225,
    140,36,103,30,69,142,8,99,37,240,21,10,23,190,6,148,
    247,120,234,75,0,26,197,62,94,252,219,203,117,35,11,32,
    57,177,33,88,237,149,56,87,174,20,125,136,171,168,68,175,
    74,165,71,134,139,48,27,166,77,146,158,231,83,111,229,122,
    60,211,133,230,220,105,92,41,55,46,245,40,244,102,143,54,
    65,25,63,161,1,216,80,73,209,76,132,187,208,89,18,169,
    200,196,135,130,116,188,159,86,164,100,109,198,173,186,3,64,
    52,217,226,250,124,123,5,202,38,147,118,126,255,82,85,212,
    207,206,59,227,47,16,58,17,182,189,28,42,223,183,170,213,
    119,248,152,2,44,154,163,70,221,153,101,155,167,43,172,9,
    129,22,39,253,19,98,108,110,79,113,224,232,178,185,112,104,
    218,246,97,228,251,34,242,193,238,210,144,12,191,179,162,241,
    81,51,145,235,249,14,239,107,49,192,214,31,181,199,106,157,
    184,84,204,176,115,121,50,45,127,4,150,254,138,236,205,93,
    222,114,67,29,24,72,243,141,128,195,78,66,215,61,156,180,
    151,160,137,91,90,15,131,13,201,95,96,53,194,233,7,225,
    140,36,103,30,69,142,8,99,37,240,21,10,23,190,6,148,
    247,120,234,75,0,26,197,62,94,252,219,203,117,35,11,32,
    57,177,33,88,237,149,56,87,174,20,125,136,171,168,68,175,
    74,165,71,134,139,48,27,166,77,146,158,231,83,111,229,122,
    60,211,133,230,220,105,92,41,55,46,245,40,244,102,143,54,
    65,25,63,161,1,216,80,73,209,76,132,187,208,89,18,169,
    200,196,135,130,116,188,159,86,164,100,109,198,173,186,3,64,
    52,217,226,250,124,123,5,202,38,147,118,126,255,82,85,212,
    207,206,59,227,47,16,58,17,182,189,28,42,223,183,170,213,
    119,248,152,2,44,154,163,70,221,153,101,155,167,43,172,9,
    129,22,39,253,19,98,108,110,79,113,224,232,178,185,112,104,
    218,246,97,228,251,34,242,193,238,210,144,12,191,179,162,241,
    81,51,145,235,249,14,239,107,49,192,214,31,181,199,106,157,
    184,84,204,176,115,121,50,45,127,4,150,254,138,236,205,93,
    222,114,67,29,24,72,243,141,128,195,78,66,215,61,156,180,
};

// 2D hash gradients (16 unit-length directions -> zero bias!)
alignas(64) inline constexpr float kGrad2X[16] = {
    1.0f, 0.92388f, 0.70711f, 0.38268f, 0.0f, -0.38268f, -0.70711f, -0.92388f,
    -1.0f, -0.92388f, -0.70711f, -0.38268f, 0.0f, 0.38268f, 0.70711f, 0.92388f,
};
alignas(64) inline constexpr float kGrad2Y[16] = {
    0.0f, 0.38268f, 0.70711f, 0.92388f, 1.0f, 0.92388f, 0.70711f, 0.38268f,
    0.0f, -0.38268f, -0.70711f, -0.92388f, -1.0f, -0.92388f, -0.70711f, -0.38268f,
};

// Ken Perlin's improved 3D gradients (16 entries padded from the 12 cube-edge dirs)
alignas(64) inline constexpr float kGrad3X[16] = {
    1, -1,  1, -1,  1, -1,  1, -1,  0,  0,  0,  0,  1,  0, -1,  0
};
alignas(64) inline constexpr float kGrad3Y[16] = {
    1,  1, -1, -1,  0,  0,  0,  0,  1, -1,  1, -1,  1, -1,  1, -1
};
alignas(64) inline constexpr float kGrad3Z[16] = {
    0,  0,  0,  0,  1,  1, -1, -1,  1,  1, -1, -1,  0,  1,  0, -1
};

inline float fade(float t) {
    return t * t * t * (t * (t * 6.0f - 15.0f) + 10.0f);
}

inline int fastFloor(float x) {
    int xi = static_cast<int>(x);
    return x < static_cast<float>(xi) ? xi - 1 : xi;
}

inline float grad2(int h, float x, float y) {
    int idx = h & 15;
    return kGrad2X[idx] * x + kGrad2Y[idx] * y;
}

inline float grad3(int h, float x, float y, float z) {
    int idx = h & 15;
    return kGrad3X[idx] * x + kGrad3Y[idx] * y + kGrad3Z[idx] * z;
}

// Returns roughly [-1, 1]
inline float perlin2D(float x, float y, uint32_t seed = 0) {
    int xi = fastFloor(x);
    int yi = fastFloor(y);
    float xf = x - static_cast<float>(xi);
    float yf = y - static_cast<float>(yi);
    float u = fade(xf);
    float v = fade(yf);

    int s = static_cast<int>(seed & 255u);
    int X = (xi + s) & 255;
    int Y = (yi + static_cast<int>((seed >> 8) & 255u)) & 255;

    int aa = kPerm[kPerm[X] + Y];
    int ab = kPerm[kPerm[X] + Y + 1];
    int ba = kPerm[kPerm[X + 1] + Y];
    int bb = kPerm[kPerm[X + 1] + Y + 1];

    float x1 = lerpf(grad2(aa, xf, yf), grad2(ba, xf - 1.0f, yf), u);
    float x2 = lerpf(grad2(ab, xf, yf - 1.0f), grad2(bb, xf - 1.0f, yf - 1.0f), u);
    return lerpf(x1, x2, v) * 1.414f;
}

inline float perlin3D(float x, float y, float z, uint32_t seed = 0) {
    int xi = fastFloor(x);
    int yi = fastFloor(y);
    int zi = fastFloor(z);
    float xf = x - static_cast<float>(xi);
    float yf = y - static_cast<float>(yi);
    float zf = z - static_cast<float>(zi);
    float u = fade(xf);
    float v = fade(yf);
    float w = fade(zf);

    int X = (xi + static_cast<int>(seed & 255u)) & 255;
    int Y = (yi + static_cast<int>((seed >> 8) & 255u)) & 255;
    int Z = (zi + static_cast<int>((seed >> 16) & 255u)) & 255;

    int A = kPerm[X] + Y;
    int AA = kPerm[A] + Z;
    int AB = kPerm[A + 1] + Z;
    int B = kPerm[X + 1] + Y;
    int BA = kPerm[B] + Z;
    int BB = kPerm[B + 1] + Z;

    float g000 = grad3(kPerm[AA], xf, yf, zf);
    float g100 = grad3(kPerm[BA], xf - 1.0f, yf, zf);
    float g010 = grad3(kPerm[AB], xf, yf - 1.0f, zf);
    float g110 = grad3(kPerm[BB], xf - 1.0f, yf - 1.0f, zf);
    float g001 = grad3(kPerm[AA + 1], xf, yf, zf - 1.0f);
    float g101 = grad3(kPerm[BA + 1], xf - 1.0f, yf, zf - 1.0f);
    float g011 = grad3(kPerm[AB + 1], xf, yf - 1.0f, zf - 1.0f);
    float g111 = grad3(kPerm[BB + 1], xf - 1.0f, yf - 1.0f, zf - 1.0f);

    float x00 = lerpf(g000, g100, u);
    float x10 = lerpf(g010, g110, u);
    float x01 = lerpf(g001, g101, u);
    float x11 = lerpf(g011, g111, u);
    float y0 = lerpf(x00, x10, v);
    float y1 = lerpf(x01, x11, v);
    return lerpf(y0, y1, w);
}

// Fast value-based 2D noise helper for SIMD-friendly cloud/water ripples
inline float hash2D(int x, int y, uint32_t seed) {
    uint32_t h = static_cast<uint32_t>(x) * 374761393u + static_cast<uint32_t>(y) * 668265263u + seed * 1442695041u;
    h = (h ^ (h >> 13)) * 1274126177u;
    return static_cast<float>((h ^ (h >> 16)) & 0x00FFFFFFu) * (1.0f / 16777216.0f);
}

inline float fbm2D(float x, float y, int octaves, float lacunarity = 2.03f, float gain = 0.5f, uint32_t seed = 0) {
    float sum = 0.0f;
    float amp = 0.5f;
    float freq = 1.0f;
    float norm = 0.0f;
    for (int i = 0; i < octaves; ++i) {
        sum += amp * perlin2D(x * freq, y * freq, seed + static_cast<uint32_t>(i * 31));
        norm += amp;
        // Classic 2D octave rotation prevents axis-aligned grid artifacts
        float nx = 0.8f * x - 0.6f * y;
        float ny = 0.6f * x + 0.8f * y;
        x = nx;
        y = ny;
        freq *= lacunarity;
        amp *= gain;
    }
    return norm > 0.0f ? sum / norm : 0.0f;
}

inline float fbm3D(float x, float y, float z, int octaves, float lacunarity = 2.07f, float gain = 0.5f, uint32_t seed = 0) {
    float sum = 0.0f;
    float amp = 0.5f;
    float freq = 1.0f;
    float norm = 0.0f;
    for (int i = 0; i < octaves; ++i) {
        sum += amp * perlin3D(x * freq, y * freq, z * freq, seed + static_cast<uint32_t>(i * 17));
        norm += amp;
        freq *= lacunarity;
        amp *= gain;
    }
    return norm > 0.0f ? sum / norm : 0.0f;
}

inline float turbulence3D(float x, float y, float z, int octaves, uint32_t seed = 0) {
    float sum = 0.0f;
    float amp = 0.5f;
    float freq = 1.0f;
    float norm = 0.0f;
    for (int i = 0; i < octaves; ++i) {
        sum += amp * std::fabs(perlin3D(x * freq, y * freq, z * freq, seed + static_cast<uint32_t>(i * 23)));
        norm += amp;
        freq *= 2.07f;
        amp *= 0.5f;
    }
    return norm > 0.0f ? sum / norm : 0.0f;
}

// Musgrave (1994) Ridged Multifractal — iconic sharp alpine Bryce mountain crests!
inline float ridgedMultifractal2D(float x, float y, int octaves, float lacunarity, float gain,
                                  float offset, float sharpness, uint32_t seed) {
    float sum = 0.0f;
    float freq = 1.0f;
    float weight = 1.0f;
    float maxSum = 0.0f;
    float H = clampf(-std::log2(clampf(gain, 0.05f, 0.99f)), 0.1f, 2.0f);

    for (int i = 0; i < octaves; ++i) {
        float n = perlin2D(x * freq, y * freq, seed + static_cast<uint32_t>(i * 41));
        float signal = offset - std::fabs(n);
        if (signal < 0.0f) signal = 0.0f;
        signal *= signal;
        if (sharpness > 1.0f) {
            signal = std::pow(clampf(signal, 0.0f, 4.0f), sharpness * 0.5f);
        }
        signal *= weight;
        weight = saturate(signal * 2.0f);

        float amp = std::pow(freq, -H);
        sum += signal * amp;
        maxSum += offset * offset * amp;

        float nx = 0.8f * x - 0.6f * y;
        float ny = 0.6f * x + 0.8f * y;
        x = nx;
        y = ny;
        freq *= lacunarity;
    }
    return maxSum > 0.0f ? sum / maxSum : 0.0f;
}

// Musgrave (1994) Heterogeneous Terrain — smooth valleys, craggy high ridges!
inline float heteroTerrain2D(float x, float y, int octaves, float lacunarity, float gain,
                             float offset, uint32_t seed) {
    float H = clampf(-std::log2(clampf(gain, 0.05f, 0.99f)), 0.15f, 2.0f);
    float value = offset + perlin2D(x, y, seed);
    float freq = lacunarity;
    float maxVal = offset + 1.0f;

    for (int i = 1; i < octaves; ++i) {
        float nx = 0.8f * x - 0.6f * y;
        float ny = 0.6f * x + 0.8f * y;
        x = nx;
        y = ny;
        float amp = std::pow(freq, -H);
        float increment = (perlin2D(x * freq, y * freq, seed + static_cast<uint32_t>(i * 37)) + offset) * amp;
        increment *= saturate(value);
        value += increment;
        maxVal += (offset + 1.0f) * amp;
        freq *= lacunarity;
    }
    return maxVal > 0.0f ? value / maxVal : 0.0f;
}

// Musgrave (1994) Hybrid Multifractal — combines smooth plains and rough alpine massifs!
inline float hybridMultifractal2D(float x, float y, int octaves, float lacunarity, float gain,
                                  float offset, uint32_t seed) {
    float H = clampf(-std::log2(clampf(gain, 0.05f, 0.99f)), 0.15f, 2.0f);
    float result = (perlin2D(x, y, seed) + offset) * 0.5f;
    float weight = result;
    float freq = lacunarity;
    float maxVal = 0.5f * (1.0f + offset);

    for (int i = 1; i < octaves; ++i) {
        float nx = 0.8f * x - 0.6f * y;
        float ny = 0.6f * x + 0.8f * y;
        x = nx;
        y = ny;
        if (weight > 1.0f) weight = 1.0f;
        if (weight < 0.0f) weight = 0.0f;
        float amp = std::pow(freq, -H);
        float signal = (perlin2D(x * freq, y * freq, seed + static_cast<uint32_t>(i * 29)) + offset) * amp;
        result += weight * signal;
        weight *= clampf(signal * 1.6f, 0.0f, 1.0f);
        maxVal += (1.0f + offset) * amp;
        freq *= lacunarity;
    }
    return maxVal > 0.0f ? result / maxVal : 0.0f;
}

// Fast 3D cellular / Voronoi distance (F1 and F2 - F1 edge metric)
inline void voronoi3D(float x, float y, float z, uint32_t seed, float& outF1, float& outEdge) {
    int xi = fastFloor(x);
    int yi = fastFloor(y);
    int zi = fastFloor(z);
    float f1 = 10.0f, f2 = 10.0f;
    for (int dz = -1; dz <= 1; ++dz) {
        for (int dy = -1; dy <= 1; ++dy) {
            for (int dx = -1; dx <= 1; ++dx) {
                int cx = xi + dx, cy = yi + dy, cz = zi + dz;
                uint32_t h = static_cast<uint32_t>(cx) * 73856093u
                           ^ static_cast<uint32_t>(cy) * 19349663u
                           ^ static_cast<uint32_t>(cz) * 83492791u
                           ^ (seed * 2654435761u);
                float px = static_cast<float>(cx) + hashFloat(h);
                float py = static_cast<float>(cy) + hashFloat(h + 1013u);
                float pz = static_cast<float>(cz) + hashFloat(h + 2027u);
                float ddx = px - x, ddy = py - y, ddz = pz - z;
                float d2 = ddx * ddx + ddy * ddy + ddz * ddz;
                if (d2 < f1) { f2 = f1; f1 = d2; }
                else if (d2 < f2) { f2 = d2; }
            }
        }
    }
    outF1 = std::sqrt(f1);
    outEdge = std::sqrt(f2) - outF1;
}

// Fast 16-lane AVX-512 Perlin-like gradient noise (hash-based gradients, zero table gather stalls!)
#if defined(__AVX512F__)
inline __m512 fade512(__m512 t) {
    const __m512 c6 = _mm512_set1_ps(6.0f);
    const __m512 c15 = _mm512_set1_ps(-15.0f);
    const __m512 c10 = _mm512_set1_ps(10.0f);
    __m512 p = _mm512_fmadd_ps(t, c6, c15);
    p = _mm512_fmadd_ps(t, p, c10);
    __m512 t2 = _mm512_mul_ps(t, t);
    return _mm512_mul_ps(_mm512_mul_ps(t2, t), p);
}

inline __m512 grad2_512(__m512i ix, __m512i iy, __m512 fx, __m512 fy, __m512i seed) {
    // 8-direction fast hash gradient (zero memory lookups!)
    __m512i h = _mm512_mullo_epi32(ix, _mm512_set1_epi32(374761393));
    h = _mm512_add_epi32(h, _mm512_mullo_epi32(iy, _mm512_set1_epi32(668265263)));
    h = _mm512_add_epi32(h, seed);
    h = _mm512_xor_si512(h, _mm512_srli_epi32(h, 13));
    h = _mm512_mullo_epi32(h, _mm512_set1_epi32(1274126177));
    h = _mm512_xor_si512(h, _mm512_srli_epi32(h, 16));

    // Bit-sliced gradient dot: 8 directions (+-1,+-1, +-1.41,0, 0,+-1.41)
    __mmask16 m0 = _mm512_test_epi32_mask(h, _mm512_set1_epi32(1));
    __mmask16 m1 = _mm512_test_epi32_mask(h, _mm512_set1_epi32(2));
    __mmask16 m2 = _mm512_test_epi32_mask(h, _mm512_set1_epi32(4));

    const __m512 zero = _mm512_setzero_ps();
    const __m512 kDiag = _mm512_set1_ps(0.70710678f);
    // u = m2 ? (m1 ? 0 : fx) : fx*0.707 ; v = m2 ? (m1 ? fy : 0) : fy*0.707
    __m512 ux = _mm512_mask_blend_ps(m2, _mm512_mul_ps(fx, kDiag), _mm512_mask_blend_ps(m1, fx, zero));
    __m512 vy = _mm512_mask_blend_ps(m2, _mm512_mul_ps(fy, kDiag), _mm512_mask_blend_ps(m1, zero, fy));

    // Sign flips: axis mode flips both by m0; diag mode flips u by m0, v by m1
    __mmask16 flipV = _mm512_kor(_mm512_kand(m2, m0), _mm512_kandn(m2, m1));
    __m512 su = _mm512_mask_sub_ps(ux, m0, zero, ux);
    __m512 sv = _mm512_mask_sub_ps(vy, flipV, zero, vy);
    return _mm512_add_ps(su, sv);
}

inline __m512 noise2D_x16(__m512 x, __m512 y, uint32_t seed) {
    __m512 fx0 = _mm512_floor_ps(x);
    __m512 fy0 = _mm512_floor_ps(y);
    __m512i ix = _mm512_cvtps_epi32(fx0);
    __m512i iy = _mm512_cvtps_epi32(fy0);
    __m512i ix1 = _mm512_add_epi32(ix, _mm512_set1_epi32(1));
    __m512i iy1 = _mm512_add_epi32(iy, _mm512_set1_epi32(1));

    __m512 xf = _mm512_sub_ps(x, fx0);
    __m512 yf = _mm512_sub_ps(y, fy0);
    const __m512 one = _mm512_set1_ps(1.0f);
    __m512 xf1 = _mm512_sub_ps(xf, one);
    __m512 yf1 = _mm512_sub_ps(yf, one);

    __m512 u = fade512(xf);
    __m512 v = fade512(yf);
    __m512i sv = _mm512_set1_epi32(static_cast<int>(seed * 1442695041u));

    __m512 g00 = grad2_512(ix, iy, xf, yf, sv);
    __m512 g10 = grad2_512(ix1, iy, xf1, yf, sv);
    __m512 g01 = grad2_512(ix, iy1, xf, yf1, sv);
    __m512 g11 = grad2_512(ix1, iy1, xf1, yf1, sv);

    __m512 x0 = _mm512_fmadd_ps(_mm512_sub_ps(g10, g00), u, g00);
    __m512 x1 = _mm512_fmadd_ps(_mm512_sub_ps(g11, g01), u, g01);
    return _mm512_mul_ps(_mm512_fmadd_ps(_mm512_sub_ps(x1, x0), v, x0), _mm512_set1_ps(1.414f));
}

inline __m512 fbm2D_x16(__m512 x, __m512 y, int octaves, float lacunarity, float gain, uint32_t seed) {
    __m512 sum = _mm512_setzero_ps();
    float amp = 0.5f;
    float norm = 0.0f;
    const __m512 c08 = _mm512_set1_ps(0.8f);
    const __m512 c06 = _mm512_set1_ps(0.6f);
    const __m512 lac = _mm512_set1_ps(lacunarity);

    for (int i = 0; i < octaves; ++i) {
        __m512 n = noise2D_x16(x, y, seed + static_cast<uint32_t>(i * 31));
        sum = _mm512_fmadd_ps(n, _mm512_set1_ps(amp), sum);
        norm += amp;
        __m512 nx = _mm512_mul_ps(_mm512_fnmadd_ps(c06, y, _mm512_mul_ps(c08, x)), lac);
        __m512 ny = _mm512_mul_ps(_mm512_fmadd_ps(c06, x, _mm512_mul_ps(c08, y)), lac);
        x = nx;
        y = ny;
        amp *= gain;
    }
    return norm > 0.0f ? _mm512_mul_ps(sum, _mm512_set1_ps(1.0f / norm)) : sum;
}
#endif

} // namespace thryce::noise
