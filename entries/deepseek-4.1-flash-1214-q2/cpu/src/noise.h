#pragma once

#include "math.h"
#include <array>
#include <cstdint>

// Classic Perlin gradient noise with a deterministic seeded permutation table,
// plus Musgrave-style fractal generators (fBm, ridged multifractal, turbulence).
class Noise {
public:
    Noise() { reseed(1); }

    explicit Noise(int seed) { reseed(seed); }

    void reseed(int seed) {
        std::array<uint8_t, 256> base{};
        for (int i = 0; i < 256; ++i) base[i] = (uint8_t)i;
        uint32_t state = (uint32_t)seed * 2654435761u + 0x9e3779b9u;
        auto next = [&state]() {
            state ^= state << 13;
            state ^= state >> 17;
            state ^= state << 5;
            return state;
        };
        for (int i = 255; i > 0; --i) {
            int j = (int)(next() % (uint32_t)(i + 1));
            std::swap(base[i], base[j]);
        }
        for (int i = 0; i < 256; ++i) {
            perm[i] = base[i];
            perm[i + 256] = base[i];
        }
    }

    static inline float fade(float t) { return t * t * t * (t * (t * 6.0f - 15.0f) + 10.0f); }

    static inline float grad(int hash, float x, float y, float z) {
        int h = hash & 15;
        float u = h < 8 ? x : y;
        float v = h < 4 ? y : (h == 12 || h == 14 ? x : z);
        return ((h & 1) ? -u : u) + ((h & 2) ? -v : v);
    }

    inline float perlin3(float x, float y, float z) const {
        int X = (int)std::floor(x) & 255;
        int Y = (int)std::floor(y) & 255;
        int Z = (int)std::floor(z) & 255;
        x -= std::floor(x);
        y -= std::floor(y);
        z -= std::floor(z);
        float u = fade(x);
        float v = fade(y);
        float w = fade(z);

        int A = perm[X] + Y;
        int AA = perm[A] + Z;
        int AB = perm[A + 1] + Z;
        int B = perm[X + 1] + Y;
        int BA = perm[B] + Z;
        int BB = perm[B + 1] + Z;

        float n000 = grad(perm[AA], x, y, z);
        float n100 = grad(perm[BA], x - 1.0f, y, z);
        float n010 = grad(perm[AB], x, y - 1.0f, z);
        float n110 = grad(perm[BB], x - 1.0f, y - 1.0f, z);
        float n001 = grad(perm[AA + 1], x, y, z - 1.0f);
        float n101 = grad(perm[BA + 1], x - 1.0f, y, z - 1.0f);
        float n011 = grad(perm[AB + 1], x, y - 1.0f, z - 1.0f);
        float n111 = grad(perm[BB + 1], x - 1.0f, y - 1.0f, z - 1.0f);

        float nx00 = mixf(n000, n100, u);
        float nx10 = mixf(n010, n110, u);
        float nx01 = mixf(n001, n101, u);
        float nx11 = mixf(n011, n111, u);
        float nxy0 = mixf(nx00, nx10, v);
        float nxy1 = mixf(nx01, nx11, v);
        return mixf(nxy0, nxy1, w);
    }

    inline float perlin3(const Vec3& p) const { return perlin3(p.x, p.y, p.z); }

    // Normalized fractal Brownian motion in roughly [-1, 1].
    inline float fbm(Vec3 p, int octaves, float lacunarity, float gain) const {
        float sum = 0.0f;
        float amp = 1.0f;
        float freq = 1.0f;
        float norm = 0.0f;
        for (int i = 0; i < octaves; ++i) {
            sum += amp * perlin3(p.x * freq, p.y * freq, p.z * freq);
            norm += amp;
            amp *= gain;
            freq *= lacunarity;
        }
        return norm > 0.0f ? sum / norm : 0.0f;
    }

    // Musgrave-style ridged multifractal, range ~[0, 1].
    inline float ridged(Vec3 p, int octaves, float lacunarity, float gain) const {
        float sum = 0.0f;
        float amp = 1.0f;
        float freq = 1.0f;
        float weight = 1.0f;
        float norm = 0.0f;
        for (int i = 0; i < octaves; ++i) {
            float n = perlin3(p.x * freq, p.y * freq, p.z * freq);
            float signal = 1.0f - std::fabs(n);
            signal *= signal;
            signal *= weight;
            weight = clampf(signal * gain * 2.2f, 0.0f, 1.0f);
            sum += signal * amp;
            norm += amp;
            amp *= gain;
            freq *= lacunarity;
        }
        float v = norm > 0.0f ? sum / norm : 0.0f;
        return saturate(v);
    }

    // Musgrave turbulence (sum of abs noise), range ~[0, 1].
    inline float turbulence(Vec3 p, int octaves, float lacunarity, float gain) const {
        float sum = 0.0f;
        float amp = 1.0f;
        float freq = 1.0f;
        float norm = 0.0f;
        for (int i = 0; i < octaves; ++i) {
            sum += amp * std::fabs(perlin3(p.x * freq, p.y * freq, p.z * freq));
            norm += amp;
            amp *= gain;
            freq *= lacunarity;
        }
        return norm > 0.0f ? saturate(sum / norm) : 0.0f;
    }

    // Hybrid multifractal ("hetero" terrain) approximation, range ~[0,1].
    inline float hybrid(Vec3 p, int octaves, float lacunarity, float gain) const {
        float sum = 0.0f;
        float amp = 1.0f;
        float freq = 1.0f;
        float norm = 0.0f;
        float weight = 1.0f;
        for (int i = 0; i < octaves; ++i) {
            float n = perlin3(p.x * freq, p.y * freq, p.z * freq);
            float signal = (n + 1.0f) * 0.5f;
            sum += signal * amp * weight;
            weight = clampf(signal * 2.0f, 0.0f, 1.0f);
            norm += amp;
            amp *= gain;
            freq *= lacunarity;
        }
        return norm > 0.0f ? saturate(sum / norm) : 0.0f;
    }

private:
    uint8_t perm[512]{};
};

inline Vec3 hashColorOffset(int seed) {
    uint32_t h = hashU32((uint32_t)seed);
    float a = (float)(h & 0xffff) / 65535.0f;
    float b = (float)((h >> 8) & 0xffff) / 65535.0f;
    float c = (float)((h >> 16) & 0xffff) / 65535.0f;
    return {a * 71.3f, b * 53.7f, c * 67.1f};
}
