#include "editor.hpp"
#include "png.hpp"
#include "scene.hpp"
#include "tracer.hpp"

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <string>

namespace {

void printHelp(const char* argv0) {
    std::printf(
        "Thryce - Classic 1990s Bryce-inspired pure CPU Whitted ray tracer (RGB565 blue-noise dithered)\n"
        "Usage: %s [options]\n"
        "  --headless              Render without creating a window or OpenGL context\n"
        "  --preset <0..%d>         Showcase preset index (default: 0)\n"
        "  --load <file.thryce>    Load saved scene file\n"
        "  --width <W>             Output width (default: 1280)\n"
        "  --height <H>            Output height (default: 720)\n"
        "  --out <path|dir>        Output PNG path or directory for --frames\n"
        "  --frames <N>            Render N animated flythrough frames (0000.png..)\n"
        "  --fps <F>               Frame rate for animation timing (default: 24)\n"
        "  --aa <0..3>             AA mode: 0=1x, 1=Adaptive4x, 2=2x2 SSAA, 3=3x3 SSAA (default: 1)\n"
        "  --dither <0..3>         0=RGB565 BN ErrDiff, 1=Ordered BN, 2=Floyd-Steinberg, 3=24-bit\n"
        "  --depth <1..8>          Max Whitted ray bounce depth (default: 5)\n"
        "  --threads <N>           Worker thread count (default: auto)\n"
        "  --list-presets          List available showcase presets\n"
        "  --help                  Show this help message\n",
        argv0, thryce::kPresetCount - 1);
}

bool argEq(const char* a, const char* b) { return std::strcmp(a, b) == 0; }

} // namespace

int main(int argc, char** argv) {
    bool headless = false;
    int preset = 0;
    int width = 1280;
    int height = 720;
    int frames = 0;
    int fps = 24;
    int aaMode = -1;
    int ditherMode = -1;
    int maxDepth = -1;
    int threads = 0;
    std::string outPath;
    std::string loadPath;

    for (int i = 1; i < argc; ++i) {
        const char* a = argv[i];
        if (argEq(a, "--help") || argEq(a, "-h")) {
            printHelp(argv[0]);
            return 0;
        } else if (argEq(a, "--list-presets")) {
            for (int p = 0; p < thryce::kPresetCount; ++p) {
                std::printf("%d: %s\n", p, thryce::presetName(p));
            }
            return 0;
        } else if (argEq(a, "--headless")) {
            headless = true;
        } else if (argEq(a, "--preset") && i + 1 < argc) {
            preset = std::atoi(argv[++i]);
        } else if (argEq(a, "--load") && i + 1 < argc) {
            loadPath = argv[++i];
        } else if (argEq(a, "--width") && i + 1 < argc) {
            width = std::max(16, std::atoi(argv[++i]));
        } else if (argEq(a, "--height") && i + 1 < argc) {
            height = std::max(16, std::atoi(argv[++i]));
        } else if (argEq(a, "--out") && i + 1 < argc) {
            outPath = argv[++i];
        } else if (argEq(a, "--frames") && i + 1 < argc) {
            frames = std::max(0, std::atoi(argv[++i]));
        } else if (argEq(a, "--fps") && i + 1 < argc) {
            fps = std::max(1, std::atoi(argv[++i]));
        } else if (argEq(a, "--aa") && i + 1 < argc) {
            aaMode = std::clamp(std::atoi(argv[++i]), 0, 3);
        } else if (argEq(a, "--dither") && i + 1 < argc) {
            ditherMode = std::clamp(std::atoi(argv[++i]), 0, 3);
        } else if (argEq(a, "--depth") && i + 1 < argc) {
            maxDepth = std::clamp(std::atoi(argv[++i]), 1, 8);
        } else if (argEq(a, "--threads") && i + 1 < argc) {
            threads = std::max(1, std::atoi(argv[++i]));
        }
    }

    thryce::Scene scene;
    if (!loadPath.empty()) {
        if (!thryce::loadScene(loadPath, scene)) {
            std::fprintf(stderr, "Failed to load scene: %s\n", loadPath.c_str());
            return 1;
        }
    } else {
        scene = thryce::createPreset(preset);
    }

    if (aaMode >= 0) scene.settings.aaMode = aaMode;
    if (ditherMode >= 0) scene.settings.ditherMode = ditherMode;
    if (maxDepth >= 0) scene.settings.maxDepth = maxDepth;

    if (!headless) {
        return thryce::runEditor(std::move(scene), width, height);
    }

    // Pure headless CPU render path (zero GLFW or OpenGL calls!)
    auto tb0 = std::chrono::steady_clock::now();
    thryce::RayTracer tracer(threads);
    tracer.syncScene(scene, true);
    auto tb1 = std::chrono::steady_clock::now();
    double buildMs = std::chrono::duration<double, std::milli>(tb1 - tb0).count();

    thryce::Framebuffer fb;
    fb.resize(width, height);
    thryce::RenderStats stats;

    if (frames > 0) {
        std::string dir = outPath.empty() ? "frames" : outPath;
        std::filesystem::create_directories(dir);
        scene.animDuration = static_cast<float>(frames) / static_cast<float>(fps);
        double totalRt = 0.0, totalDither = 0.0;
        char fname[512];
        for (int f = 0; f < frames; ++f) {
            scene.applyAnimationTime(static_cast<float>(f) / static_cast<float>(fps));
            tracer.render(scene, fb, stats, false);
            totalRt += stats.rtMs;
            totalDither += stats.ditherMs;
            std::snprintf(fname, sizeof(fname), "%s/%04d.png", dir.c_str(), f);
            if (!thryce::writePngRGB(fname, width, height, fb.rgb8.data(), 1)) {
                std::fprintf(stderr, "Failed writing %s\n", fname);
                return 1;
            }
        }
        std::printf("[thryce] Sequence %df @ %dfps (%dx%d) | TerrainBuild: %.2f ms | Avg RT: %.2f ms | Avg Dither: %.2f ms | Total: %.2f ms\n",
                    frames, fps, width, height, buildMs, totalRt / frames, totalDither / frames,
                    (totalRt + totalDither) / frames);
        return 0;
    }

    if (outPath.empty()) outPath = "thryce.png";
    // Render frame once cleanly
    tracer.render(scene, fb, stats, false);
    if (!thryce::writePngRGB(outPath, width, height, fb.rgb8.data(), 2)) {
        std::fprintf(stderr, "Failed writing %s\n", outPath.c_str());
        return 1;
    }
    std::printf("[thryce] Preset %d (%s) %dx%d [%dT] | Build: %.2f ms | RT: %.2f ms | Dither: %.2f ms | Total: %.2f ms | Rays: %llu -> %s\n",
                scene.presetId, scene.name.c_str(), width, height, stats.threads,
                buildMs, stats.rtMs, stats.ditherMs, stats.rtMs + stats.ditherMs,
                static_cast<unsigned long long>(stats.primaryRays), outPath.c_str());
    return 0;
}
