#pragma once
#include <cstdint>
#include "pool.h"

// Parallel Floyd-Steinberg error diffusion directly into RGB565.
// Blocks are processed in a dependency-exact wavefront so the output matches
// sequential raster-order Floyd-Steinberg while running on all cores.
void ditherRgb565(ThreadPool& pool, const float* rgb, int w, int h, float exposure, uint16_t* out);
