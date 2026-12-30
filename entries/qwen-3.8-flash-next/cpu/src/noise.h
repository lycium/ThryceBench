// Thryce - Perlin / Musgrave procedural noise
#pragma once
#include "math.h"
#include <cstdint>

namespace th {

struct Noise {
  static uint8_t perm[512];
  static void init(uint32_t seed);

  // improved Perlin gradient noise, 2D and 3D, range ~[-1,1]
  static float perlin2(float x, float y);
  static float perlin3(float x, float y, float z);

  // fractal Brownian motion (summed octaves), normalized to ~[-1,1]
  static float fbm2(float x, float y, int oct, float lac = 2.f, float gain = 0.5f);
  static float fbm3(float x, float y, float z, int oct, float lac = 2.f, float gain = 0.5f);

  // ridged multifractal (Musgrave), range ~[0,1]
  static float ridged2(float x, float y, int oct, float lac = 2.f, float gain = 0.5f);
  // turbulence (abs sum), range ~[0,1]
  static float turbulence2(float x, float y, int oct, float lac = 2.f, float gain = 0.5f);
};

} // namespace th
