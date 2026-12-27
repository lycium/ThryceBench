#pragma once

#include <cstdint>
#include <string>

// Writes an uncompressed-filter PNG (RGB8) expanded bit-exactly from RGB565 pixels.
bool writePNG(const std::string& path, int width, int height, const uint16_t* rgb565);

inline void expand565(uint16_t c, uint8_t& r, uint8_t& g, uint8_t& b) {
    uint32_t r5 = (c >> 11) & 31u;
    uint32_t g6 = (c >> 5) & 63u;
    uint32_t b5 = c & 31u;
    r = (uint8_t)((r5 << 3) | (r5 >> 2));
    g = (uint8_t)((g6 << 2) | (g6 >> 4));
    b = (uint8_t)((b5 << 3) | (b5 >> 2));
}
