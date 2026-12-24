#pragma once

#include <cstdint>
#include <string>

namespace thryce {

// Minimal ZLIB-backed 8-bit RGB PNG writer (zero third-party image dependencies)
bool writePngRGB(const std::string& path, int width, int height, const uint8_t* rgb, int zlibLevel = 2);

} // namespace thryce
