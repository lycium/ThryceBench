// Thryce - tiny zlib-backed PNG writer
#pragma once
#include <cstdint>
#include <string>
#include <vector>

namespace th {

// Write RGB565 buffer as an 8-bit RGB PNG (each channel holds its exact 565 level).
bool writePng565(const uint16_t* rgb565, int w, int h, const std::string& path);

// convenience: float RGB 0..1 -> 565 -> PNG
bool writePngFloat(const float* rgb, int w, int h, const std::string& path);

// RGBA8 -> PNG (for GUI debug dumps)
bool writePngRGBA8(const uint8_t* rgba, int w, int h, const std::string& path);

} // namespace th
