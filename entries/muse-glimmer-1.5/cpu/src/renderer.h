#pragma once
#include "scene.h"
#include <vector>
#include <cstdint>

// Render scene to float RGB buffer (0..1, row-major, top row first).
void renderScene(const Scene& scene, int w, int h, std::vector<float>& out);
float terrainHeight(const Scene& scene, float x, float z);
