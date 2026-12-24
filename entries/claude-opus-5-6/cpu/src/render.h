#pragma once
#include <cstdint>
#include <vector>
#include "pool.h"
#include "scene.h"

inline constexpr int kGrid = 1024;  // heightfield cells per side

struct Timing { float terrain = 0, rt = 0, dither = 0; };

void ditherRgb565(Pool&, const uint32_t* rgb11_11_10, int stride, int w, int h, uint16_t* dst);

class Renderer {
 public:
  void setScene(const Scene&);  // rebuilds only what changed
  // aa = extra samples on edge pixels (0: off). accumulate >= 0: progressive full-frame sample index.
  const std::vector<uint16_t>& render(const Scene&, int w, int h, float time, int aa, int accumulate = -1);
  float heightAt(float x, float z) const;
  Timing timing;

 private:
  void buildTerrain(const Terrain&);
  Pool pool_;
  bool built_ = false;
  Terrain terrain_{};
  std::vector<float> height_, mips_;
  std::vector<int> normal_;
  std::vector<Prim> prims_;
  std::vector<Group> groups_;
  std::vector<Material> mats_;
  std::vector<uint32_t> base_, final_;
  std::vector<float> accum_;
  std::vector<uint16_t> out_;
};
