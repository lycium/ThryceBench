#include "dither.hpp"
#include "tracer.hpp"
#include "vec.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace thryce {

namespace {

inline uint16_t pack565(int r5, int g6, int b5) {
    return static_cast<uint16_t>((r5 << 11) | (g6 << 5) | b5);
}

inline void expand565(int r5, int g6, int b5, uint8_t* out) {
    out[0] = static_cast<uint8_t>((r5 << 3) | (r5 >> 2));
    out[1] = static_cast<uint8_t>((g6 << 2) | (g6 >> 4));
    out[2] = static_cast<uint8_t>((b5 << 3) | (b5 >> 2));
}

inline void quantizeRGB565(float r, float g, float b, float bnShift,
                           int& r5, int& g6, int& b5,
                           float& qr, float& qg, float& qb) {
    float rs = r + bnShift * (1.0f / 31.0f);
    float gs = g + bnShift * (1.0f / 63.0f);
    float bs = b + bnShift * (1.0f / 31.0f);
    r5 = std::clamp(static_cast<int>(rs * 31.0f + 0.5f), 0, 31);
    g6 = std::clamp(static_cast<int>(gs * 63.0f + 0.5f), 0, 63);
    b5 = std::clamp(static_cast<int>(bs * 31.0f + 0.5f), 0, 31);
    qr = static_cast<float>(r5) * (1.0f / 31.0f);
    qg = static_cast<float>(g6) * (1.0f / 63.0f);
    qb = static_cast<float>(b5) * (1.0f / 31.0f);
}

} // namespace

BlueNoiseDither::BlueNoiseDither() {
    generateVoidAndCluster();
}

void BlueNoiseDither::generateVoidAndCluster() {
    constexpr int N = kTileSize;
    constexpr int M = N * N;
    constexpr int kRad = 5;
    constexpr int kSize = kRad * 2 + 1;
    constexpr float kSigma = 1.9f;
    constexpr float kInv2Sig2 = 1.0f / (2.0f * kSigma * kSigma);

    float kernel[kSize * kSize];
    for (int dy = -kRad; dy <= kRad; ++dy) {
        for (int dx = -kRad; dx <= kRad; ++dx) {
            float d2 = static_cast<float>(dx * dx + dy * dy);
            kernel[(dy + kRad) * kSize + (dx + kRad)] = std::exp(-d2 * kInv2Sig2);
        }
    }

    std::vector<uint8_t> bin(M, 0);
    std::vector<float> energy(M, 0.0f);

    auto splat = [&](int px, int py, float sign) {
        for (int dy = -kRad; dy <= kRad; ++dy) {
            int yy = (py + dy + N) & (N - 1);
            int rowOff = yy * N;
            const float* kRow = kernel + (dy + kRad) * kSize;
            for (int dx = -kRad; dx <= kRad; ++dx) {
                int xx = (px + dx + N) & (N - 1);
                energy[rowOff + xx] += sign * kRow[dx + kRad];
            }
        }
    };

    // Deterministic initial ~10% white pattern
    int seedCount = M / 10;
    uint32_t rng = 0x9E3779B9u;
    int placed = 0;
    while (placed < seedCount) {
        rng ^= rng << 13;
        rng ^= rng >> 17;
        rng ^= rng << 5;
        int idx = static_cast<int>(rng & (M - 1));
        if (!bin[idx]) {
            bin[idx] = 1;
            splat(idx & (N - 1), idx >> 6, 1.0f);
            ++placed;
        }
    }

    auto findCluster = [&](const std::vector<uint8_t>& state) {
        int best = -1;
        float bestE = -1.0f;
        for (int i = 0; i < M; ++i) {
            if (state[i] && energy[i] > bestE) {
                bestE = energy[i];
                best = i;
            }
        }
        return best;
    };

    auto findVoid = [&](const std::vector<uint8_t>& state) {
        int best = -1;
        float bestE = 1e30f;
        for (int i = 0; i < M; ++i) {
            if (!state[i] && energy[i] < bestE) {
                bestE = energy[i];
                best = i;
            }
        }
        return best;
    };

    // Initial relaxation (cap iterations for fast startup)
    for (int iter = 0; iter < 180; ++iter) {
        int c = findCluster(bin);
        if (c < 0) break;
        bin[c] = 0;
        splat(c & (N - 1), c >> 6, -1.0f);
        int v = findVoid(bin);
        bin[v] = 1;
        splat(v & (N - 1), v >> 6, 1.0f);
        if (c == v) break;
    }

    std::vector<uint8_t> initBin = bin;
    std::vector<float> initEnergy = energy;
    tile_.assign(M, 0.0f);

    // Phase 1: assign ranks (seedCount-1) down to 0
    for (int rank = seedCount - 1; rank >= 0; --rank) {
        int c = findCluster(bin);
        bin[c] = 0;
        splat(c & (N - 1), c >> 6, -1.0f);
        tile_[c] = static_cast<float>(rank) * (1.0f / static_cast<float>(M));
    }

    // Phase 2: assign ranks seedCount up to M-1
    bin = initBin;
    energy = initEnergy;
    for (int rank = seedCount; rank < M; ++rank) {
        int v = findVoid(bin);
        bin[v] = 1;
        splat(v & (N - 1), v >> 6, 1.0f);
        tile_[v] = static_cast<float>(rank) * (1.0f / static_cast<float>(M));
    }
}

void BlueNoiseDither::process(const float* srcRgb, int width, int height,
                              uint16_t* dst565, uint8_t* dstRgb8,
                              int mode, float bnStrength, float errorDamping,
                              ThreadPool* pool) const {
    const int nRows = height;
    const float damp = clampf(errorDamping, 0.0f, 1.0f);
    const float bnAmp = (mode == 2) ? 0.0f : clampf(bnStrength, 0.0f, 1.25f);

    if (mode == 3) {
        // 24-bit bypass (for interactive comparison)
        auto job = [&](int y0, int y1) {
            for (int y = y0; y < y1; ++y) {
                const float* s = srcRgb + static_cast<size_t>(y) * width * 3;
                uint8_t* d8 = dstRgb8 + static_cast<size_t>(y) * width * 3;
                uint16_t* d16 = dst565 + static_cast<size_t>(y) * width;
                for (int x = 0; x < width; ++x) {
                    int r8 = std::clamp(static_cast<int>(s[x * 3 + 0] * 255.0f + 0.5f), 0, 255);
                    int g8 = std::clamp(static_cast<int>(s[x * 3 + 1] * 255.0f + 0.5f), 0, 255);
                    int b8 = std::clamp(static_cast<int>(s[x * 3 + 2] * 255.0f + 0.5f), 0, 255);
                    d8[x * 3 + 0] = static_cast<uint8_t>(r8);
                    d8[x * 3 + 1] = static_cast<uint8_t>(g8);
                    d8[x * 3 + 2] = static_cast<uint8_t>(b8);
                    d16[x] = pack565(r8 >> 3, g8 >> 2, b8 >> 3);
                }
            }
        };
        if (pool && nRows >= 64) pool->parallelFor(nRows, 16, job);
        else job(0, nRows);
        return;
    }

    if (mode == 1) {
        // Ordered Blue-Noise RGB565 dithering
        auto job = [&](int y0, int y1) {
            for (int y = y0; y < y1; ++y) {
                const float* s = srcRgb + static_cast<size_t>(y) * width * 3;
                uint8_t* d8 = dstRgb8 + static_cast<size_t>(y) * width * 3;
                uint16_t* d16 = dst565 + static_cast<size_t>(y) * width;
                const float* bnRow = tile_.data() + (y & (kTileSize - 1)) * kTileSize;
                for (int x = 0; x < width; ++x) {
                    float bn = (bnRow[x & (kTileSize - 1)] - 0.5f) * (bnAmp > 0.0f ? bnAmp * 1.4f : 0.9f);
                    int r5, g6, b5;
                    float qr, qg, qb;
                    quantizeRGB565(saturate(s[x * 3 + 0]), saturate(s[x * 3 + 1]), saturate(s[x * 3 + 2]),
                                   bn, r5, g6, b5, qr, qg, qb);
                    d16[x] = pack565(r5, g6, b5);
                    expand565(r5, g6, b5, d8 + x * 3);
                }
            }
        };
        if (pool && nRows >= 64) pool->parallelFor(nRows, 16, job);
        else job(0, nRows);
        return;
    }

    // Parallel strip serpentine Floyd-Steinberg error diffusion with blue-noise threshold modulation
    // Overlapped warm-up rows ensure completely seamless strip boundaries across all CPU cores.
    constexpr int kWarmRows = 4;
    const int stripH = std::max(16, (height + 63) / 64);

    auto runStrip = [&](int sStart, int sEnd) {
        // Allocate L1-friendly ping-pong error rows with 2-pixel apron on each side
        const int stride = width + 4;
        std::vector<float> errCur(static_cast<size_t>(stride) * 3, 0.0f);
        std::vector<float> errNext(static_cast<size_t>(stride) * 3, 0.0f);

        for (int s = sStart; s < sEnd; ++s) {
            int yOutStart = s * stripH;
            int yOutEnd = std::min(height, yOutStart + stripH);
            if (yOutStart >= yOutEnd) continue;
            int yRunStart = std::max(0, yOutStart - kWarmRows);

            std::fill(errCur.begin(), errCur.end(), 0.0f);
            std::fill(errNext.begin(), errNext.end(), 0.0f);

            for (int y = yRunStart; y < yOutEnd; ++y) {
                const bool writeOut = (y >= yOutStart);
                const bool reverse = ((y & 1) != 0);
                const float* sRow = srcRgb + static_cast<size_t>(y) * width * 3;
                const float* bnRow = tile_.data() + (y & (kTileSize - 1)) * kTileSize;
                uint16_t* d16 = dst565 + static_cast<size_t>(y) * width;
                uint8_t* d8 = dstRgb8 + static_cast<size_t>(y) * width * 3;

                // Clear next row before diffusing into it
                std::fill(errNext.begin(), errNext.end(), 0.0f);

                const int xBegin = reverse ? (width - 1) : 0;
                const int xEnd = reverse ? -1 : width;
                const int step = reverse ? -1 : 1;

                // Classic Floyd-Steinberg weights: (7/16, 3/16, 5/16, 1/16)
                for (int x = xBegin; x != xEnd; x += step) {
                    const int ex = x + 2;
                    float tr = saturate(sRow[x * 3 + 0] + errCur[ex * 3 + 0]);
                    float tg = saturate(sRow[x * 3 + 1] + errCur[ex * 3 + 1]);
                    float tb = saturate(sRow[x * 3 + 2] + errCur[ex * 3 + 2]);

                    // Blue-noise perturbs ONLY the quantizer threshold (shatters worms without adding noise bias!)
                    float bn = (bnRow[x & (kTileSize - 1)] - 0.5f) * bnAmp;
                    int r5, g6, b5;
                    float qr, qg, qb;
                    quantizeRGB565(tr, tg, tb, bn, r5, g6, b5, qr, qg, qb);

                    if (writeOut) {
                        d16[x] = pack565(r5, g6, b5);
                        expand565(r5, g6, b5, d8 + x * 3);
                    }

                    // Clamped residual prevents color bleeding halos across high-contrast edges
                    float er = clampf(tr - qr, -1.0f / 31.0f, 1.0f / 31.0f) * damp;
                    float eg = clampf(tg - qg, -1.0f / 63.0f, 1.0f / 63.0f) * damp;
                    float eb = clampf(tb - qb, -1.0f / 31.0f, 1.0f / 31.0f) * damp;

                    const int nx = ex + step;
                    const int bx = ex - step;

                    constexpr float wR = 7.0f / 16.0f;
                    constexpr float wBL = 3.0f / 16.0f;
                    constexpr float wB = 5.0f / 16.0f;
                    constexpr float wBR = 1.0f / 16.0f;

                    errCur[nx * 3 + 0] += er * wR;
                    errCur[nx * 3 + 1] += eg * wR;
                    errCur[nx * 3 + 2] += eb * wR;

                    errNext[bx * 3 + 0] += er * wBL;
                    errNext[bx * 3 + 1] += eg * wBL;
                    errNext[bx * 3 + 2] += eb * wBL;

                    errNext[ex * 3 + 0] += er * wB;
                    errNext[ex * 3 + 1] += eg * wB;
                    errNext[ex * 3 + 2] += eb * wB;

                    errNext[nx * 3 + 0] += er * wBR;
                    errNext[nx * 3 + 1] += eg * wBR;
                    errNext[nx * 3 + 2] += eb * wBR;
                }
                errCur.swap(errNext);
            }
        }
    };

    int nStrips = (height + stripH - 1) / stripH;
    if (pool && nStrips >= 2) {
        pool->parallelFor(nStrips, 1, runStrip);
    } else {
        runStrip(0, nStrips);
    }
}

} // namespace thryce
