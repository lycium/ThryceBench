// Thryce - parallel 16-bit RGB565 error-diffusion dithering
#pragma once
#include <cstdint>
#include <cstddef>

namespace th {

enum DitherKind { DITHER_FS = 0, DITHER_SIERRA_LITE = 1, DITHER_ATKINSON = 2 };

// Convert float RGB [0,1]* (w*h*3) to RGB565 (w*h ushort) using error diffusion,
// wavefront-parallelized across `threads` horizontal stripes.
void ditherRGB565(const float* src, uint16_t* dst, int w, int h, int threads, DitherKind kind);

} // namespace th
