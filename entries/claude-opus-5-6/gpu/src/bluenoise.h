// 64x64 toroidal blue-noise threshold map: greedy void filling (void-and-cluster ranking), values in [-0.5, 0.5).
#pragma once
#include <array>
#include <cmath>
#include <algorithm>
inline const std::array<float, 4096>& blueNoise() {
  static const std::array<float, 4096> table = [] {
    static float kernel[64][128], energy[4096];
    for (int y = 0; y < 64; ++y) for (int x = 0; x < 128; ++x) {
      const int dx = std::min(x & 63, 64 - (x & 63)), dy = std::min(y, 64 - y);
      kernel[y][x] = std::exp(-float(dx * dx + dy * dy) / (2.f * 1.9f * 1.9f));
    }
    std::array<float, 4096> out{};
    unsigned seed = 7;
    for (float& e : energy) { seed = seed * 1664525u + 1013904223u; e = float(seed >> 8) * 1e-10f; }
    for (int rank = 0; rank < 4096; ++rank) {
      int best = 0;
      for (int i = 1; i < 4096; ++i) if (energy[i] < energy[best]) best = i;
      out[size_t(best)] = (float(rank) + .5f) / 4096.f - .5f;
      energy[best] += 1e6f;
      const int bx = best & 63, by = best >> 6;
      for (int y = 0; y < 64; ++y) {
        const float* k = kernel[(y - by) & 63] + (64 - bx);
        for (int x = 0; x < 64; ++x) energy[y * 64 + x] += k[x];
      }
    }
    return out;
  }();
  return table;
}
