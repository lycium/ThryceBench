#pragma once

#include "dither.hpp"
#include "scene.hpp"
#include "terrain.hpp"

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <functional>
#include <mutex>
#include <thread>
#include <vector>

namespace thryce {

// Lightweight persistent work-stealing thread pool (minimal wake latency, zero per-frame spawn)
class ThreadPool {
public:
    explicit ThreadPool(int numThreads = 0);
    ~ThreadPool();

    ThreadPool(const ThreadPool&) = delete;
    ThreadPool& operator=(const ThreadPool&) = delete;

    int threadCount() const { return static_cast<int>(workers_.size()) + 1; }

    void parallelFor(int count, int grain, const std::function<void(int begin, int end)>& fn);

private:
    void workerLoop(int id);

    std::vector<std::thread> workers_;
    std::mutex mu_;
    std::condition_variable cvStart_;
    std::condition_variable cvDone_;
    std::atomic<int> nextIdx_{0};
    std::atomic<int> activeWorkers_{0};
    int totalCount_ = 0;
    int grain_ = 1;
    uint64_t generation_ = 0;
    bool stopping_ = false;
    const std::function<void(int, int)>* jobFn_ = nullptr;
};

struct Framebuffer {
    int width = 0;
    int height = 0;
    std::vector<float> rgbFloat;   // width * height * 3 (naive sRGB float [0..1])
    std::vector<uint16_t> rgb565;  // width * height packed 16-bit RGB565
    std::vector<uint8_t> rgb8;     // width * height * 3 expanded exact RGB565 (or 24-bit if dither Off)
    std::vector<int32_t> pickId;   // width * height object id (-1 sky, -2 water, -100-i terrain, >=0 node)

    void resize(int w, int h) {
        if (w == width && h == height) return;
        width = w;
        height = h;
        size_t n = static_cast<size_t>(w) * h;
        rgbFloat.resize(n * 3);
        rgb565.resize(n);
        rgb8.resize(n * 3);
        pickId.resize(n);
    }
};

struct RenderStats {
    double rtMs = 0.0;
    double ditherMs = 0.0;
    double terrainBuildMs = 0.0;
    uint64_t primaryRays = 0;
    int threads = 1;
    int aaSamplesAvg = 1;
};

struct PickResult {
    bool hit = false;
    int nodeId = -1;       // >= 0 scene node, -2 water, -100-i terrain
    float t = kInf;
    Vec3 point{};
    Vec3 normal{};
};

class RayTracer {
public:
    explicit RayTracer(int numThreads = 0);

    ThreadPool& pool() { return pool_; }
    void syncScene(const Scene& scene, bool rebuildTerrains);
    void render(const Scene& scene, Framebuffer& fb, RenderStats& stats, bool skipDither = false);
    PickResult pick(const Scene& scene, float nx, float ny) const;

private:
    struct HitInfo {
        float t = kInf;
        Vec3 point{};
        Vec3 normal{0, 1, 0};
        Vec3 localPoint{};
        int materialId = 0;
        int objectId = -1; // -1 none, -2 water, -100-i terrain, >=0 node
        bool frontFace = true;
    };

    void tracePrimaryTile(const Scene& scene, int x0, int y0, int x1, int y1, Framebuffer& fb,
                          const Vec3& camPos, const Vec3& fwd, const Vec3& right, const Vec3& up,
                          float halfW, float halfH) const;
    Vec3 traceRay(const Scene& scene, const Ray& r, int depth, int& outObjId, float& outFirstT,
                  bool allowWater = true) const;
    bool intersectScene(const Scene& scene, const Ray& r, const Vec3& invD, float tMin, float tMax,
                        bool allowWater, HitInfo& hit) const;
    bool occludesScene(const Scene& scene, const Ray& r, const Vec3& invD, float tMin, float tMax) const;
    Vec3 shadeSurface(const Scene& scene, const Ray& r, const HitInfo& hit, int depth) const;
    Vec3 shadeWater(const Scene& scene, const Ray& r, const HitInfo& hit, int depth,
                    bool deferSky, Vec3& outReflDir, float& outReflWeight) const;
    Vec3 evalMaterialColor(const Scene& scene, const Material& mat, const HitInfo& hit, Vec3& outN) const;
    Vec3 evalSkySingle(const SkyDef& sky, const Vec3& dir, float time, bool enableClouds) const;
    void evalSkyBatch16(const SkyDef& sky, const float* dx, const float* dy, const float* dz,
                        int count, float time, bool enableClouds,
                        float* outR, float* outG, float* outB) const;
    Vec3 applyAtmosphere(const Scene& scene, const Vec3& col, const Vec3& ro, const Vec3& rd, float dist) const;

    ThreadPool pool_;
    BlueNoiseDither dither_;
    std::vector<Heightfield> heightfields_;
};

} // namespace thryce
