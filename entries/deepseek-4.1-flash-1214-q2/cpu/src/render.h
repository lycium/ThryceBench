#pragma once

#include "scene.h"
#include <atomic>
#include <cstdint>
#include <memory>
#include <vector>

struct RenderOutput {
    int width = 0;
    int height = 0;
    std::vector<uint16_t> rgb565;
    std::vector<uint8_t> rgba8;
    double rtMs = 0.0;
    double ditherMs = 0.0;
};

class Renderer {
public:
    explicit Renderer(int threads = 0);
    ~Renderer();
    Renderer(const Renderer&) = delete;
    Renderer& operator=(const Renderer&) = delete;

    // Render one frame. If cancel is non-null and becomes true, rendering may stop early.
    void render(const Scene& scene, const Camera& cam, int width, int height, int ssaa, float time,
                RenderOutput& out, std::atomic<bool>* cancel = nullptr, bool wantRgba = true);

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
