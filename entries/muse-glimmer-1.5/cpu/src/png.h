#pragma once
#include <cstdint>
#include <string>
bool writePNG(const std::string& path, const uint8_t* rgb, int w, int h);
