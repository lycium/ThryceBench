// Thryce - CPU Whitted ray tracer + parallel RGB565 error-diffusion pipeline
#pragma once
#include "scene.h"
#include <vector>
#include <cstdint>

namespace th {

struct RenderOpts {
  int width = 640, height = 360;
  int ssaa = 1;       // samples per axis (1..4 -> ssaa^2 samples/pixel)
  int threads = 0;    // 0 = hardware_concurrency
  float exposure = 1.f;
  bool clouds = true;
};

struct PickResult {
  int objIdx = -1;    // -1 none, -2 terrain, -3 water
  Vec3 point {0, 0, 0};
};

class Renderer {
 public:
  explicit Renderer(const Scene& scene) : sc_(&scene) {}

  // Full pipeline: raytrace to linear float, tonemap, parallel RGB565 error-diffusion.
  // out565 is width*height. Timings stored in lastRTms / lastDitherMs.
  void renderFrame(const Camera& cam, const RenderOpts& o, std::vector<uint16_t>& out565);

  float lastRTms = 0, lastDitherMs = 0;
  PickResult pick(const Camera& cam, int w, int h, int px, int py) const;

 private:
  const Scene* sc_;
  std::vector<float> lin_;      // linear HDR-ish RGB
  void renderLinear(const Camera& cam, const RenderOpts& o);
  void tonemapDither(const RenderOpts& o, std::vector<uint16_t>& out565);

  std::vector<float> skyLUT_;   // directional sky+cloud LUT (rebuilt when dirty)
  uint64_t skyKey_ = 0;
};

// terrain height field (Musgrave-flavoured), exposed for editor placement
float terrainHeightAt(const Scene& s, float x, float z);

} // namespace th
