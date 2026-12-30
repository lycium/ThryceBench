#pragma once
#include <cstdint>
#include <string>

// Writes an 8-bit RGB PNG from a packed RGB565 framebuffer (x86 byte order).
bool writePng565(const std::string& path, const uint16_t* rgb565, int width, int height);
