#include "terrain.hpp"
#include "noise.hpp"
#include "tracer.hpp"

#include <algorithm>
#include <cmath>

namespace thryce {

namespace {

inline bool intersectTri(const Ray& r, const Vec3& v0, const Vec3& v1, const Vec3& v2,
                         float tMin, float tMax, float& outT, float& outU, float& outV) {
    Vec3 e1 = v1 - v0;
    Vec3 e2 = v2 - v0;
    Vec3 p = cross(r.d, e2);
    float det = dot(e1, p);
    if (std::fabs(det) < 1e-10f) return false;
    float invDet = 1.0f / det;
    Vec3 s = r.o - v0;
    float u = dot(s, p) * invDet;
    if (u < 0.0f || u > 1.0f) return false;
    Vec3 q = cross(s, e1);
    float v = dot(r.d, q) * invDet;
    if (v < 0.0f || u + v > 1.0f) return false;
    float t = dot(e2, q) * invDet;
    if (t <= tMin || t >= tMax) return false;
    outT = t;
    outU = u;
    outV = v;
    return true;
}

} // namespace

float Heightfield::evalHeightAt(float u, float v) const {
    // Centered domain coords in [-0.5, 0.5] scaled by freq
    float nx = (u - 0.5f) * def_.freq;
    float nz = (v - 0.5f) * def_.freq;
    float h = 0.0f;

    switch (def_.type) {
        case TerrainType::FBM:
            h = 0.5f + 0.55f * noise::fbm2D(nx, nz, def_.octaves, def_.lacunarity, def_.gain, def_.seed);
            h = std::pow(clampf(h, 0.0f, 1.5f), def_.sharpness * 0.65f);
            break;
        case TerrainType::Ridged: {
            float r = noise::ridgedMultifractal2D(nx, nz, def_.octaves, def_.lacunarity, def_.gain,
                                                  def_.offset, def_.sharpness, def_.seed);
            // Subtle domain warp for realistic organic alpine ranges
            float wx = noise::perlin2D(nx * 0.6f + 4.3f, nz * 0.6f - 2.1f, def_.seed + 91u) * 0.14f;
            float wz = noise::perlin2D(nx * 0.6f - 1.7f, nz * 0.6f + 6.5f, def_.seed + 137u) * 0.14f;
            float r2 = noise::ridgedMultifractal2D(nx + wx, nz + wz, std::max(3, def_.octaves - 1),
                                                   def_.lacunarity, def_.gain, def_.offset, def_.sharpness, def_.seed + 19u);
            h = 0.42f * r + 0.58f * r2;
            break;
        }
        case TerrainType::Hetero:
            h = noise::heteroTerrain2D(nx, nz, def_.octaves, def_.lacunarity, def_.gain, def_.offset * 0.65f, def_.seed);
            h = clampf(h, 0.0f, 1.6f);
            break;
        case TerrainType::Hybrid:
            h = noise::hybridMultifractal2D(nx, nz, def_.octaves, def_.lacunarity, def_.gain, def_.offset * 0.65f, def_.seed);
            h = std::pow(clampf(h, 0.0f, 1.8f), 1.0f + 0.25f * def_.sharpness);
            break;
        case TerrainType::Canyon: {
            // Monument Valley / Bryce red rock mesa plateaus + crisp stratified ledges
            float base = 0.5f + 0.62f * noise::fbm2D(nx * 0.85f, nz * 0.85f, std::max(3, def_.octaves - 2),
                                                     def_.lacunarity, def_.gain, def_.seed);
            float detail = 0.08f * noise::ridgedMultifractal2D(nx * 1.9f, nz * 1.9f, 4, 2.1f, 0.52f, 1.0f, 1.6f, def_.seed + 53u);
            base = saturate(base);
            float steps = std::max(2.0f, def_.terraceSteps);
            float s = base * steps;
            float fl = std::floor(s);
            float fr = s - fl;
            float terraced = (fl + smoothstep(0.18f, 0.72f, fr)) / steps;
            // Carve flat canyon floor around low elevations and dramatic mesas above
            h = lerpf(terraced, base, 0.16f) + detail * smoothstep(0.15f, 0.6f, base);
            h = smoothstep(0.22f, 0.92f, h) * 1.15f;
            break;
        }
        case TerrainType::CraterDunes: {
            float dx = u - 0.5f;
            float dz = v - 0.5f;
            float rad = std::sqrt(dx * dx + dz * dz) * 2.0f;
            float rim = std::exp(-std::pow((rad - 0.44f) * 5.2f, 2.0f)) * 0.95f;
            float outer = smoothstep(0.38f, 0.92f, rad) * 0.45f;
            float ridge = noise::ridgedMultifractal2D(nx * 1.3f, nz * 1.3f, def_.octaves, def_.lacunarity,
                                                      def_.gain, 1.0f, def_.sharpness, def_.seed);
            float dunes = 0.5f + 0.5f * std::sin((nx * 5.0f + noise::fbm2D(nx * 1.2f, nz * 1.2f, 3, 2.0f, 0.5f, def_.seed + 7u) * 2.4f) * 3.14159f);
            float crater = rim * (0.55f + 0.75f * ridge) + outer * ridge * 0.85f + dunes * 0.08f * smoothstep(0.55f, 0.9f, rad);
            float cald = smoothstep(0.0f, 0.36f, rad);
            h = crater * (0.18f + 0.82f * cald) + 0.25f * std::exp(-rad * rad * 18.0f) * ridge;
            break;
        }
        default:
            h = 0.0f;
            break;
    }

    float worldH = h * def_.heightScale + def_.heightOffset;

    // Optional circular/elliptical foreground lake basin carving for dramatic alpine mirror views
    if (def_.basinRadius > 0.001f) {
        float wx = def_.center.x + (u - 0.5f) * def_.sizeX;
        float wz = def_.center.z + (v - 0.5f) * def_.sizeZ;
        float bx = wx - def_.basinCenter.x;
        float bz = wz - def_.basinCenter.z;
        float br = def_.basinRadius * def_.sizeX;
        // Warp shore edge organically with low-freq Perlin
        float warp = 1.0f + 0.28f * noise::fbm2D(wx * 0.03f, wz * 0.03f, 3, 2.0f, 0.5f, def_.seed + 211u);
        float d = std::sqrt(bx * bx + bz * bz) / (br * warp);
        float carve = 1.0f - smoothstep(0.55f, 1.18f, d);
        worldH -= carve * def_.basinDepth;
        // Keep central lake floor gently below water
        if (d < 0.7f) {
            float floorY = def_.heightOffset - def_.basinDepth * 0.35f;
            worldH = lerpf(worldH, floorY, (1.0f - smoothstep(0.32f, 0.7f, d)) * 0.65f);
        }
    }

    // Perimeter edge falloff so terrain merges cleanly beneath distant water/fog
    if (def_.edgeFalloff > 0.0f) {
        float ex = std::max(0.0f, std::fabs(u - 0.5f) * 2.0f - (1.0f - def_.edgeFalloff)) / std::max(def_.edgeFalloff, 1e-3f);
        float ez = std::max(0.0f, std::fabs(v - 0.5f) * 2.0f - (1.0f - def_.edgeFalloff)) / std::max(def_.edgeFalloff, 1e-3f);
        float edge = saturate(std::max(ex, ez));
        float keep = 1.0f - edge * edge * (3.0f - 2.0f * edge);
        worldH = lerpf(def_.heightOffset - 1.5f, worldH, keep);
    }

    return worldH;
}

void Heightfield::buildPyramid() {
    // Build 3-level pyramid: L0 = res (1x1), L1 = res/4 (4x4), L2 = res/16 (16x16)
    maxMip_.clear();
    maxMip_.emplace_back(static_cast<size_t>(res_) * res_, -kInf); // [0] = L0
    int dim1 = res_ >> 2;
    maxMip_.emplace_back(static_cast<size_t>(dim1) * dim1, -kInf); // [1] = L1 (4x4)
    int dim2 = res_ >> 4;
    maxMip_.emplace_back(static_cast<size_t>(dim2) * dim2, -kInf); // [2] = L2 (16x16)
    maxLevel_ = 2;

    auto& m0 = maxMip_[0];
    for (int z = 0; z < res_; ++z) {
        int z1 = std::min(z + 1, res_ - 1);
        for (int x = 0; x < res_; ++x) {
            int x1 = std::min(x + 1, res_ - 1);
            float h00 = heights_[z * res_ + x];
            float h10 = heights_[z * res_ + x1];
            float h01 = heights_[z1 * res_ + x];
            float h11 = heights_[z1 * res_ + x1];
            m0[z * res_ + x] = std::max(std::max(h00, h10), std::max(h01, h11));
        }
    }

    auto& m1 = maxMip_[1];
    for (int z = 0; z < dim1; ++z) {
        for (int x = 0; x < dim1; ++x) {
            float mx = -kInf;
            for (int dz = 0; dz < 4; ++dz) {
                const float* row = m0.data() + static_cast<size_t>(z * 4 + dz) * res_ + x * 4;
                mx = std::max(mx, std::max(std::max(row[0], row[1]), std::max(row[2], row[3])));
            }
            m1[z * dim1 + x] = mx;
        }
    }

    auto& m2 = maxMip_[2];
    for (int z = 0; z < dim2; ++z) {
        for (int x = 0; x < dim2; ++x) {
            float mx = -kInf;
            for (int dz = 0; dz < 4; ++dz) {
                const float* row = m1.data() + static_cast<size_t>(z * 4 + dz) * dim1 + x * 4;
                mx = std::max(mx, std::max(std::max(row[0], row[1]), std::max(row[2], row[3])));
            }
            m2[z * dim2 + x] = mx;
        }
    }
}

void Heightfield::build(const TerrainDef& def, ThreadPool* pool) {
    def_ = def;
    // Clamp to power of two for clean quadtree pyramid
    int r = 16;
    while (r * 2 <= std::clamp(def.resolution, 64, 1024)) r *= 2;
    res_ = r;
    def_.resolution = r;

    minX_ = def_.center.x - def_.sizeX * 0.5f;
    minZ_ = def_.center.z - def_.sizeZ * 0.5f;
    cellX_ = def_.sizeX / static_cast<float>(res_ - 1);
    cellZ_ = def_.sizeZ / static_cast<float>(res_ - 1);
    invCellX_ = 1.0f / cellX_;
    invCellZ_ = 1.0f / cellZ_;

    size_t count = static_cast<size_t>(res_) * res_;
    heights_.resize(count);
    normals_.resize(count);

    float invNm1 = 1.0f / static_cast<float>(res_ - 1);
    auto fillRows = [&](int y0, int y1) {
        for (int z = y0; z < y1; ++z) {
            float v = static_cast<float>(z) * invNm1;
            float* row = heights_.data() + static_cast<size_t>(z) * res_;
            for (int x = 0; x < res_; ++x) {
                float u = static_cast<float>(x) * invNm1;
                row[x] = evalHeightAt(u, v);
            }
        }
    };

    if (pool && res_ >= 128) {
        pool->parallelFor(res_, 16, fillRows);
    } else {
        fillRows(0, res_);
    }

    // Optional fast separable thermal/erosion softening pass
    if (def_.smoothPasses > 0) {
        std::vector<float> tmp(count);
        for (int p = 0; p < std::min(def_.smoothPasses, 4); ++p) {
            for (int z = 0; z < res_; ++z) {
                int zm = std::max(0, z - 1), zp = std::min(res_ - 1, z + 1);
                for (int x = 0; x < res_; ++x) {
                    int xm = std::max(0, x - 1), xp = std::min(res_ - 1, x + 1);
                    float c = heights_[z * res_ + x];
                    float avg = 0.25f * (heights_[z * res_ + xm] + heights_[z * res_ + xp] +
                                         heights_[zm * res_ + x] + heights_[zp * res_ + x]);
                    tmp[z * res_ + x] = lerpf(c, avg, 0.28f);
                }
            }
            heights_.swap(tmp);
        }
    }

    // Precompute smooth central-difference vertex normals + min/max Y
    float loY = kInf, hiY = -kInf;
    for (float h : heights_) {
        if (h < loY) loY = h;
        if (h > hiY) hiY = h;
    }
    minY_ = loY;
    maxY_ = hiY;

    auto computeNormals = [&](int z0, int z1) {
        for (int z = z0; z < z1; ++z) {
            int zm = std::max(0, z - 1), zp = std::min(res_ - 1, z + 1);
            float dz = static_cast<float>(zp - zm) * cellZ_;
            for (int x = 0; x < res_; ++x) {
                int xm = std::max(0, x - 1), xp = std::min(res_ - 1, x + 1);
                float dx = static_cast<float>(xp - xm) * cellX_;
                float hL = heights_[z * res_ + xm];
                float hR = heights_[z * res_ + xp];
                float hD = heights_[zm * res_ + x];
                float hU = heights_[zp * res_ + x];
                Vec3 n{-(hR - hL) / dx, 1.0f, -(hU - hD) / dz};
                normals_[z * res_ + x] = normalize(n);
            }
        }
    };

    if (pool && res_ >= 128) {
        pool->parallelFor(res_, 16, computeNormals);
    } else {
        computeNormals(0, res_);
    }

    buildPyramid();
    bounds_.lo = {minX_, minY_ - 0.01f, minZ_};
    bounds_.hi = {minX_ + def_.sizeX, maxY_ + 0.01f, minZ_ + def_.sizeZ};
}

float Heightfield::sampleWorldHeight(float wx, float wz) const {
    if (!isValid()) return -kInf;
    float fx = clampf((wx - minX_) * invCellX_, 0.0f, static_cast<float>(res_ - 1) - 1e-4f);
    float fz = clampf((wz - minZ_) * invCellZ_, 0.0f, static_cast<float>(res_ - 1) - 1e-4f);
    int x0 = static_cast<int>(fx);
    int z0 = static_cast<int>(fz);
    float tx = fx - static_cast<float>(x0);
    float tz = fz - static_cast<float>(z0);
    float h00 = heights_[z0 * res_ + x0];
    float h10 = heights_[z0 * res_ + x0 + 1];
    float h01 = heights_[(z0 + 1) * res_ + x0];
    float h11 = heights_[(z0 + 1) * res_ + x0 + 1];
    return lerpf(lerpf(h00, h10, tx), lerpf(h01, h11, tx), tz);
}

Vec3 Heightfield::sampleWorldNormal(float wx, float wz) const {
    if (!isValid()) return {0, 1, 0};
    float fx = clampf((wx - minX_) * invCellX_, 0.0f, static_cast<float>(res_ - 1) - 1e-4f);
    float fz = clampf((wz - minZ_) * invCellZ_, 0.0f, static_cast<float>(res_ - 1) - 1e-4f);
    int x0 = static_cast<int>(fx);
    int z0 = static_cast<int>(fz);
    float tx = fx - static_cast<float>(x0);
    float tz = fz - static_cast<float>(z0);
    const Vec3& n00 = normals_[z0 * res_ + x0];
    const Vec3& n10 = normals_[z0 * res_ + x0 + 1];
    const Vec3& n01 = normals_[(z0 + 1) * res_ + x0];
    const Vec3& n11 = normals_[(z0 + 1) * res_ + x0 + 1];
    return normalize(lerp(lerp(n00, n10, tx), lerp(n01, n11, tx), tz));
}

bool Heightfield::intersectCell(int cx, int cz, const Ray& r, float tMin, float& tBest, TerrainHit& hit, bool anyHit) const {
    if (cx < 0 || cz < 0 || cx >= res_ - 1 || cz >= res_ - 1) return false;
    int i00 = cz * res_ + cx;
    int i10 = i00 + 1;
    int i01 = i00 + res_;
    int i11 = i01 + 1;

    float x0 = minX_ + static_cast<float>(cx) * cellX_;
    float x1 = x0 + cellX_;
    float z0 = minZ_ + static_cast<float>(cz) * cellZ_;
    float z1 = z0 + cellZ_;

    Vec3 v00{x0, heights_[i00], z0};
    Vec3 v10{x1, heights_[i10], z0};
    Vec3 v01{x0, heights_[i01], z1};
    Vec3 v11{x1, heights_[i11], z1};

    bool found = false;
    float t, u, v;
    if (intersectTri(r, v00, v01, v11, tMin, tBest, t, u, v)) {
        tBest = t;
        found = true;
        if (!anyHit) {
            float w = 1.0f - u - v;
            hit.t = t;
            hit.hit = true;
            hit.materialId = def_.materialId;
            hit.normal = normalize(normals_[i00] * w + normals_[i01] * u + normals_[i11] * v);
            hit.height = v00.y * w + v01.y * u + v11.y * v;
        } else {
            return true;
        }
    }
    if (intersectTri(r, v00, v11, v10, tMin, tBest, t, u, v)) {
        tBest = t;
        found = true;
        if (!anyHit) {
            float w = 1.0f - u - v;
            hit.t = t;
            hit.hit = true;
            hit.materialId = def_.materialId;
            hit.normal = normalize(normals_[i00] * w + normals_[i11] * u + normals_[i10] * v);
            hit.height = v00.y * w + v11.y * u + v10.y * v;
        } else {
            return true;
        }
    }
    return found;
}

namespace {

// Fast inline 2D Amanatides-Woo DDA helper over a rectangular sub-range of grid cells
struct GridDDA {
    int cx, cz;
    int endX, endZ;
    int stepX, stepZ;
    float tNextX, tNextZ;
    float tDeltaX, tDeltaZ;
    float tCur;

    void init(const Ray& r, float minX, float minZ, float cellX, float cellZ,
              float invCellX, float invCellZ, int xLo, int xHi, int zLo, int zHi, float tStart) {
        float px = r.o.x + r.d.x * tStart;
        float pz = r.o.z + r.d.z * tStart;
        cx = std::clamp(static_cast<int>(std::floor((px - minX) * invCellX)), xLo, xHi);
        cz = std::clamp(static_cast<int>(std::floor((pz - minZ) * invCellZ)), zLo, zHi);
        tCur = tStart;

        if (r.d.x > 1e-9f) {
            stepX = 1;
            endX = xHi + 1;
            tDeltaX = cellX / r.d.x;
            tNextX = (minX + static_cast<float>(cx + 1) * cellX - r.o.x) / r.d.x;
        } else if (r.d.x < -1e-9f) {
            stepX = -1;
            endX = xLo - 1;
            tDeltaX = -cellX / r.d.x;
            tNextX = (minX + static_cast<float>(cx) * cellX - r.o.x) / r.d.x;
        } else {
            stepX = 0;
            endX = xHi + 1;
            tDeltaX = kInf;
            tNextX = kInf;
        }

        if (r.d.z > 1e-9f) {
            stepZ = 1;
            endZ = zHi + 1;
            tDeltaZ = cellZ / r.d.z;
            tNextZ = (minZ + static_cast<float>(cz + 1) * cellZ - r.o.z) / r.d.z;
        } else if (r.d.z < -1e-9f) {
            stepZ = -1;
            endZ = zLo - 1;
            tDeltaZ = -cellZ / r.d.z;
            tNextZ = (minZ + static_cast<float>(cz) * cellZ - r.o.z) / r.d.z;
        } else {
            stepZ = 0;
            endZ = zHi + 1;
            tDeltaZ = kInf;
            tNextZ = kInf;
        }
    }

    float segEnd(float tLimit) const {
        float n = tNextX < tNextZ ? tNextX : tNextZ;
        return n < tLimit ? n : tLimit;
    }

    bool step() {
        if (tNextX < tNextZ) {
            tCur = tNextX;
            tNextX += tDeltaX;
            cx += stepX;
            return cx != endX;
        }
        tCur = tNextZ;
        tNextZ += tDeltaZ;
        cz += stepZ;
        return cz != endZ;
    }
};

} // namespace

bool Heightfield::intersect(const Ray& r, const Vec3& invD, float tMin, float tMax, TerrainHit& hit) const {
    if (!isValid() || !def_.enabled) return false;
    float rootT0, rootT1;
    if (!bounds_.intersect(r.o, invD, tMax, rootT0, rootT1)) return false;

    const float startT = std::max(rootT0, tMin);
    const float endT = std::min(rootT1, tMax);
    if (startT > endT) return false;
    if (r.d.y >= 0.0f && r.o.y + r.d.y * startT > maxY_ + 0.02f) return false;

    const int dim1 = res_ >> 2;
    const int dim2 = res_ >> 4;
    const float* m0 = maxMip_[0].data();
    const float* m1 = maxMip_[1].data();
    const float* m2 = maxMip_[2].data();
    const float c1X = cellX_ * 4.0f, c1Z = cellZ_ * 4.0f;
    const float ic1X = invCellX_ * 0.25f, ic1Z = invCellZ_ * 0.25f;
    const float c2X = cellX_ * 16.0f, c2Z = cellZ_ * 16.0f;
    const float ic2X = invCellX_ * 0.0625f, ic2Z = invCellZ_ * 0.0625f;

    float tBest = endT;
    const float epsY = 0.02f;

    GridDDA d2;
    d2.init(r, minX_, minZ_, c2X, c2Z, ic2X, ic2Z, 0, dim2 - 1, 0, dim2 - 1, startT);
    do {
        if (d2.tCur > tBest) break;
        float t2End = d2.segEnd(tBest);
        float y2Min = std::min(r.o.y + r.d.y * d2.tCur, r.o.y + r.d.y * t2End);
        if (y2Min <= m2[d2.cz * dim2 + d2.cx] + epsY) {
            int x1Lo = d2.cx * 4, z1Lo = d2.cz * 4;
            GridDDA d1;
            d1.init(r, minX_, minZ_, c1X, c1Z, ic1X, ic1Z, x1Lo, x1Lo + 3, z1Lo, z1Lo + 3, d2.tCur);
            do {
                if (d1.tCur > t2End) break;
                float t1End = d1.segEnd(t2End);
                float y1Min = std::min(r.o.y + r.d.y * d1.tCur, r.o.y + r.d.y * t1End);
                if (y1Min <= m1[d1.cz * dim1 + d1.cx] + epsY) {
                    int x0Lo = d1.cx * 4, z0Lo = d1.cz * 4;
                    int x0Hi = std::min(x0Lo + 3, res_ - 2);
                    int z0Hi = std::min(z0Lo + 3, res_ - 2);
                    if (x0Lo <= x0Hi && z0Lo <= z0Hi) {
                        GridDDA d0;
                        d0.init(r, minX_, minZ_, cellX_, cellZ_, invCellX_, invCellZ_, x0Lo, x0Hi, z0Lo, z0Hi, d1.tCur);
                        do {
                            if (d0.tCur > t1End) break;
                            float t0End = d0.segEnd(t1End);
                            float y0Min = std::min(r.o.y + r.d.y * d0.tCur, r.o.y + r.d.y * t0End);
                            if (y0Min <= m0[d0.cz * res_ + d0.cx] + epsY) {
                                if (intersectCell(d0.cx, d0.cz, r, tMin, tBest, hit, false)) {
                                    return true;
                                }
                            }
                        } while (d0.step());
                    }
                }
            } while (d1.step());
        }
    } while (d2.step());

    return false;
}

bool Heightfield::occludes(const Ray& r, const Vec3& invD, float tMin, float tMax) const {
    if (!isValid() || !def_.enabled) return false;
    float rootT0, rootT1;
    if (!bounds_.intersect(r.o, invD, tMax, rootT0, rootT1)) return false;

    const float startT = std::max(rootT0, tMin);
    const float endT = std::min(rootT1, tMax);
    if (startT > endT) return false;
    if (r.d.y >= 0.0f && r.o.y + r.d.y * startT > maxY_ + 0.02f) return false;

    const int dim1 = res_ >> 2;
    const int dim2 = res_ >> 4;
    const float* m0 = maxMip_[0].data();
    const float* m1 = maxMip_[1].data();
    const float* m2 = maxMip_[2].data();
    const float c1X = cellX_ * 4.0f, c1Z = cellZ_ * 4.0f;
    const float ic1X = invCellX_ * 0.25f, ic1Z = invCellZ_ * 0.25f;
    const float c2X = cellX_ * 16.0f, c2Z = cellZ_ * 16.0f;
    const float ic2X = invCellX_ * 0.0625f, ic2Z = invCellZ_ * 0.0625f;

    TerrainHit dummy;
    float tBest = endT;
    const float epsY = 0.02f;

    GridDDA d2;
    d2.init(r, minX_, minZ_, c2X, c2Z, ic2X, ic2Z, 0, dim2 - 1, 0, dim2 - 1, startT);
    do {
        if (d2.tCur > tBest) break;
        float t2End = d2.segEnd(tBest);
        float y2Min = std::min(r.o.y + r.d.y * d2.tCur, r.o.y + r.d.y * t2End);
        if (y2Min <= m2[d2.cz * dim2 + d2.cx] + epsY) {
            int x1Lo = d2.cx * 4, z1Lo = d2.cz * 4;
            GridDDA d1;
            d1.init(r, minX_, minZ_, c1X, c1Z, ic1X, ic1Z, x1Lo, x1Lo + 3, z1Lo, z1Lo + 3, d2.tCur);
            do {
                if (d1.tCur > t2End) break;
                float t1End = d1.segEnd(t2End);
                float y1Min = std::min(r.o.y + r.d.y * d1.tCur, r.o.y + r.d.y * t1End);
                if (y1Min <= m1[d1.cz * dim1 + d1.cx] + epsY) {
                    int x0Lo = d1.cx * 4, z0Lo = d1.cz * 4;
                    int x0Hi = std::min(x0Lo + 3, res_ - 2);
                    int z0Hi = std::min(z0Lo + 3, res_ - 2);
                    if (x0Lo <= x0Hi && z0Lo <= z0Hi) {
                        GridDDA d0;
                        d0.init(r, minX_, minZ_, cellX_, cellZ_, invCellX_, invCellZ_, x0Lo, x0Hi, z0Lo, z0Hi, d1.tCur);
                        do {
                            if (d0.tCur > t1End) break;
                            float t0End = d0.segEnd(t1End);
                            float y0Min = std::min(r.o.y + r.d.y * d0.tCur, r.o.y + r.d.y * t0End);
                            if (y0Min <= m0[d0.cz * res_ + d0.cx] + epsY) {
                                if (intersectCell(d0.cx, d0.cz, r, tMin, tBest, dummy, true)) {
                                    return true;
                                }
                            }
                        } while (d0.step());
                    }
                }
            } while (d1.step());
        }
    } while (d2.step());

    return false;
}

} // namespace thryce
