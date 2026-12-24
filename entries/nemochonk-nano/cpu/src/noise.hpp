#pragma once

#include "math.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace thryce {

inline uint32_t noiseHash(int x, int y, int z, int seed) {
    uint32_t h = static_cast<uint32_t>(x) * 0x1f123bb5u;
    h ^= static_cast<uint32_t>(y) * 0x5f356495u;
    h ^= static_cast<uint32_t>(z) * 0x6c8e9cf5u;
    h ^= static_cast<uint32_t>(seed) * 0x9e3779b9u;
    h ^= h >> 16;
    h *= 0x7feb352du;
    h ^= h >> 15;
    h *= 0x846ca68bu;
    h ^= h >> 16;
    return h;
}

inline float perlinGradient(uint32_t hash, float x, float y, float z) {
    hash &= 15u;
    const float u = hash < 8u ? x : y;
    const float v = hash < 4u ? y : ((hash == 12u || hash == 14u) ? x : z);
    return ((hash & 1u) != 0u ? -u : u) + ((hash & 2u) != 0u ? -v : v);
}

// Classic gradient Perlin noise. The integer hash keeps renders deterministic
// across machines and avoids a large permutation-table lookup in the inner loop.
inline float perlin(const Vec3& point, int seed = 0) {
    const float fx = std::floor(point.x);
    const float fy = std::floor(point.y);
    const float fz = std::floor(point.z);
    const int ix = static_cast<int>(fx);
    const int iy = static_cast<int>(fy);
    const int iz = static_cast<int>(fz);
    const float x = point.x - fx;
    const float y = point.y - fy;
    const float z = point.z - fz;
    const float u = x * x * x * (x * (x * 6.0f - 15.0f) + 10.0f);
    const float v = y * y * y * (y * (y * 6.0f - 15.0f) + 10.0f);
    const float w = z * z * z * (z * (z * 6.0f - 15.0f) + 10.0f);

    const float n000 = perlinGradient(noiseHash(ix, iy, iz, seed), x, y, z);
    const float n100 = perlinGradient(noiseHash(ix + 1, iy, iz, seed), x - 1.0f, y, z);
    const float n010 = perlinGradient(noiseHash(ix, iy + 1, iz, seed), x, y - 1.0f, z);
    const float n110 = perlinGradient(noiseHash(ix + 1, iy + 1, iz, seed), x - 1.0f, y - 1.0f, z);
    const float n001 = perlinGradient(noiseHash(ix, iy, iz + 1, seed), x, y, z - 1.0f);
    const float n101 = perlinGradient(noiseHash(ix + 1, iy, iz + 1, seed), x - 1.0f, y, z - 1.0f);
    const float n011 = perlinGradient(noiseHash(ix, iy + 1, iz + 1, seed), x, y - 1.0f, z - 1.0f);
    const float n111 = perlinGradient(noiseHash(ix + 1, iy + 1, iz + 1, seed), x - 1.0f, y - 1.0f, z - 1.0f);

    const float nx00 = n000 + u * (n100 - n000);
    const float nx10 = n010 + u * (n110 - n010);
    const float nx01 = n001 + u * (n101 - n001);
    const float nx11 = n011 + u * (n111 - n011);
    const float nxy0 = nx00 + v * (nx10 - nx00);
    const float nxy1 = nx01 + v * (nx11 - nx01);
    return (nxy0 + w * (nxy1 - nxy0)) * 1.35f;
}

inline float fbm(const Vec3& point, int octaves = 5, int seed = 0, bool ridged = false) {
    const int count = std::clamp(octaves, 1, 8);
    Vec3 p = point;
    float amplitude = 0.5f;
    float sum = 0.0f;
    float normalization = 0.0f;
    float weight = 1.0f;
    for (int i = 0; i < count; ++i) {
        float n = perlin(p, seed + i * 17);
        if (ridged) {
            n = 1.0f - std::fabs(n);
            n *= n;
            n *= weight;
            weight = clamp01(n * 2.0f);
        }
        sum += n * amplitude;
        normalization += amplitude;
        p = p * 2.03f + Vec3{13.1f, 7.7f, 5.3f};
        amplitude *= 0.5f;
    }
    if (normalization <= 0.0f) {
        return 0.0f;
    }
    const float result = sum / normalization;
    return ridged ? result * 2.0f - 1.0f : result;
}

} // namespace thryce
