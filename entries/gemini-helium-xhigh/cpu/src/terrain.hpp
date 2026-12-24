#pragma once

#include "scene.hpp"

#include <cstdint>
#include <vector>

namespace thryce {

class ThreadPool;

struct TerrainHit {
    float t = kInf;
    Vec3 normal{0, 1, 0};
    int materialId = 0;
    float height = 0.0f;
    bool hit = false;
};

// 512x512 (or arbitrary pow2) procedural heightfield + hierarchical max-height quadtree pyramid
class Heightfield {
public:
    void build(const TerrainDef& def, ThreadPool* pool = nullptr);
    bool isValid() const { return res_ >= 16 && !heights_.empty(); }
    const TerrainDef& def() const { return def_; }
    const AABB& bounds() const { return bounds_; }

    float sampleWorldHeight(float wx, float wz) const;
    Vec3 sampleWorldNormal(float wx, float wz) const;

    bool intersect(const Ray& r, const Vec3& invD, float tMin, float tMax, TerrainHit& hit) const;
    bool occludes(const Ray& r, const Vec3& invD, float tMin, float tMax) const;

private:
    bool intersectCell(int cx, int cz, const Ray& r, float tMin, float& tBest, TerrainHit& hit, bool anyHit) const;
    float evalHeightAt(float u, float v) const;
    void buildPyramid();

    TerrainDef def_{};
    int res_ = 0;
    int maxLevel_ = 0;
    float minX_ = 0.0f, minZ_ = 0.0f;
    float cellX_ = 1.0f, cellZ_ = 1.0f;
    float invCellX_ = 1.0f, invCellZ_ = 1.0f;
    float minY_ = 0.0f, maxY_ = 0.0f;
    AABB bounds_{};

    std::vector<float> heights_;             // res_ * res_
    std::vector<Vec3> normals_;              // res_ * res_ smooth vertex normals
    std::vector<std::vector<float>> maxMip_; // level 0 = res_ x res_ cell max, ..., maxLevel_ = 1x1
};

} // namespace thryce
