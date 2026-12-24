#pragma once

#include "math.hpp"

#include <cstdint>
#include <string>
#include <vector>

namespace thryce {

// The renderer produces linear-ish display colors. This pass quantizes them to
// actual RGB565 pixels and diffuses quantization error in parallel row bands.
std::vector<uint16_t> ditherRGB565(const std::vector<Vec3>& image, int width, int height,
                                   unsigned threadCount = 0);

bool writePNG(const std::string& path, int width, int height, const std::vector<uint16_t>& pixels);

} // namespace thryce
