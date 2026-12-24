#pragma once

#include "scene.hpp"

#include <cstdint>
#include <vector>

namespace thryce {

struct RenderImage {
    int width = 0;
    int height = 0;
    std::vector<Vec3> pixels;
};

class Renderer {
public:
    struct TraceContext;

    explicit Renderer(const Scene& scene);
    void setScene(const Scene& scene);
    RenderImage render(int width, int height, int samples = 1, float time = 0.0f);

private:
    const Scene* scene_;
    uint64_t cachedRevision_ = 0;
    std::vector<float> heightGrid_;
    void rebuildTerrain();
};

} // namespace thryce
