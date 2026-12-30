#pragma once
#include <cstdint>
#include <vector>
#include "pool.h"
#include "scene.h"

struct TerrainCache {
  bool valid = false;
  Terrain geom;  // parameters the grid was built from
  int N = 1024;
  float half = 90.0f, cell = 1.0f, invCell = 1.0f;
  float minH = 0.0f, maxH = 0.0f;
  int maxLevel = 6;
  std::vector<float> h;         // (N+1)*(N+1)
  std::vector<float> mx[11];    // mip max grids, level l is (N>>l)^2
};

struct GroupBound {
  Vec3 c;
  float r2 = 0.0f;
};

struct RenderStats {
  double rtMs = 0.0;
  double ditherMs = 0.0;
};

class Renderer {
 public:
  explicit Renderer(int threads = 0);
  ThreadPool& pool() { return pool_; }
  void prepare(const Scene& scene);
  const std::vector<uint16_t>& render(const Scene& scene, int w, int h, float time);
  std::vector<float> rgb;  // last float frame (w*h*3)
  std::vector<uint16_t> fb;
  RenderStats stats;
  float heightAt(float x, float z) const;
  int pick(const Scene& scene, const Vec3& ro, const Vec3& rd, float& outT);

 private:
  ThreadPool pool_;
  TerrainCache terrain_;
  std::vector<GroupBound> bounds_;
};

void updateScene(Scene& s);
