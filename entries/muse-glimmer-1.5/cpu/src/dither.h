#pragma once
#include <cstdint>
#include <vector>
#include <string>

// Floyd-Steinberg error diffusion into 16-bit RGB565, parallelised by row bands.
// Input: float RGB, 0..1, row-major. Output: packed RGB565 uint16_t.
void ditherRGB565(const float* rgb, int w, int h, uint16_t* out);
void expandRGB565(const uint16_t* in, int w, int h, uint8_t* out); // RGB8
