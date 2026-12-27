#include "editor.h"
#include "png.h"
#include "render.h"
#include "scene.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <iomanip>
#include <iostream>
#include <string>
#include <vector>

struct Options {
    bool headless = false;
    bool help = false;
    int preset = 0;
    int width = 1280;
    int height = 720;
    int ssaa = 2;
    std::string out;
    int frames = 0;
    float fps = 30.0f;
    float time = 0.0f;
    bool hasTime = false;
    std::string scenePath;
    std::string saveScenePath;
};

static bool parseInt(const char* s, int& out) {
    if (!s || !*s) return false;
    char* end = nullptr;
    long v = std::strtol(s, &end, 10);
    if (!end || *end != '\0') return false;
    out = (int)v;
    return true;
}

static bool parseFloat(const char* s, float& out) {
    if (!s || !*s) return false;
    char* end = nullptr;
    float v = std::strtof(s, &end);
    if (!end || *end != '\0') return false;
    out = v;
    return true;
}

static void printHelp() {
    std::cout << "Thryce - 1990s Bryce-inspired procedural ray tracer\n"
              << "Usage:\n"
              << "  thryce [--preset 0..7] [--width W] [--height H] [--ssaa N]     (interactive editor)\n"
              << "  thryce --headless --preset 0..7 --width W --height H --out file.png\n"
              << "  thryce --headless --preset 0..7 --width W --height H --frames N --fps F --out dir\n"
              << "Options:\n"
              << "  --headless       no window or GL context required\n"
              << "  --preset N       showcase preset 0..7\n"
              << "  --out PATH       output PNG (single) or directory (--frames)\n"
              << "  --ssaa N         supersampling grid NxN (1..4, default 2)\n"
              << "  --scene FILE     load a saved .thryce scene instead of a preset\n"
              << "  --time T         animation time in seconds for a single render\n"
              << "  --scene FILE     load a saved scene (in editor or headless)\n"
              << "  --save-scene F   save the current preset scene to a .thryce text file\n";
}

static std::string frameName(int index) {
    char buf[32];
    std::snprintf(buf, sizeof(buf), "%04d.png", index);
    return std::string(buf);
}

template <class T>
static T median(std::vector<T> v) {
    if (v.empty()) return T{};
    std::sort(v.begin(), v.end());
    size_t n = v.size();
    if (n & 1u) return v[n / 2];
    return (v[n / 2 - 1] + v[n / 2]) * (T)0.5;
}

static int runHeadless(const Options& opt) {
    Scene scene;
    if (!opt.scenePath.empty()) {
        if (!loadScene(scene, opt.scenePath)) {
            std::cerr << "Failed to load scene: " << opt.scenePath << "\n";
            return 1;
        }
    } else {
        scene = makePreset(opt.preset);
    }

    int w = std::max(1, opt.width);
    int h = std::max(1, opt.height);
    int ssaa = std::max(1, std::min(4, opt.ssaa));
    Renderer renderer;

    if (opt.frames > 0) {
        std::string dir = opt.out.empty() ? std::string("frames") : opt.out;
        std::error_code ec;
        std::filesystem::create_directories(dir, ec);
        if (ec) {
            std::cerr << "Failed to create output directory: " << dir << "\n";
            return 1;
        }
        // Tiny warm-up frame primes the thread pool and builds the terrain cache.
        {
            RenderOutput warm;
            renderer.render(scene, animatedCamera(scene, 0.0f), 64, 36, 1, 0.0f, warm, nullptr, false);
        }
        int warmup = opt.frames >= 4 ? 2 : (opt.frames >= 2 ? 1 : 0);
        std::vector<double> rtTimes;
        std::vector<double> ditherTimes;
        for (int i = 0; i < opt.frames; ++i) {
            float t = (float)i / std::max(0.001f, opt.fps);
            Camera cam = animatedCamera(scene, t);
            RenderOutput ro;
            renderer.render(scene, cam, w, h, ssaa, t, ro, nullptr, false);
            std::string path = dir + "/" + frameName(i);
            if (!writePNG(path, w, h, ro.rgb565.data())) {
                std::cerr << "Failed to write " << path << "\n";
                return 1;
            }
            if (i >= warmup) {
                rtTimes.push_back(ro.rtMs);
                ditherTimes.push_back(ro.ditherMs);
            }
        }
        double rt = median(rtTimes);
        double dt = median(ditherTimes);
        std::cout << std::fixed << std::setprecision(3) << "RT: " << rt << " ms | Dither: " << dt
                  << " ms\n";
        return 0;
    }

    std::string path = opt.out.empty() ? std::string("thryce.png") : opt.out;
    Camera cam = scene.camera;
    float t = opt.hasTime ? opt.time : 0.0f;
    if (opt.hasTime) cam = animatedCamera(scene, t);

    // Tiny warm-up render primes the thread pool, caches and terrain grid.
    {
        RenderOutput warm;
        renderer.render(scene, cam, 64, 36, 1, t, warm, nullptr, false);
    }
    RenderOutput ro;
    renderer.render(scene, cam, w, h, ssaa, t, ro, nullptr, false);
    {
        std::error_code ec;
        std::filesystem::path pp(path);
        if (pp.has_parent_path()) std::filesystem::create_directories(pp.parent_path(), ec);
    }
    if (!writePNG(path, w, h, ro.rgb565.data())) {
        std::cerr << "Failed to write " << path << "\n";
        return 1;
    }
    std::cout << std::fixed << std::setprecision(3) << "RT: " << ro.rtMs << " ms | Dither: "
              << ro.ditherMs << " ms\n";
    return 0;
}

int main(int argc, char** argv) {
    Options opt;
    for (int i = 1; i < argc; ++i) {
        const char* a = argv[i];
        auto need = [&](const char* name) -> const char* {
            if (i + 1 >= argc) {
                std::cerr << "Missing value for " << name << "\n";
                return nullptr;
            }
            return argv[++i];
        };
        if (std::strcmp(a, "--headless") == 0) {
            opt.headless = true;
        } else if (std::strcmp(a, "--help") == 0 || std::strcmp(a, "-h") == 0) {
            opt.help = true;
        } else if (std::strcmp(a, "--preset") == 0) {
            const char* v = need(a);
            if (!v || !parseInt(v, opt.preset)) {
                std::cerr << "Invalid preset\n";
                return 2;
            }
            opt.preset = ((opt.preset % 8) + 8) % 8;
        } else if (std::strcmp(a, "--width") == 0) {
            const char* v = need(a);
            if (!v || !parseInt(v, opt.width)) {
                std::cerr << "Invalid width\n";
                return 2;
            }
        } else if (std::strcmp(a, "--height") == 0) {
            const char* v = need(a);
            if (!v || !parseInt(v, opt.height)) {
                std::cerr << "Invalid height\n";
                return 2;
            }
        } else if (std::strcmp(a, "--ssaa") == 0 || std::strcmp(a, "--spp") == 0) {
            const char* v = need(a);
            if (!v || !parseInt(v, opt.ssaa)) {
                std::cerr << "Invalid ssaa\n";
                return 2;
            }
        } else if (std::strcmp(a, "--out") == 0) {
            const char* v = need(a);
            if (!v) return 2;
            opt.out = v;
        } else if (std::strcmp(a, "--frames") == 0) {
            const char* v = need(a);
            if (!v || !parseInt(v, opt.frames)) {
                std::cerr << "Invalid frames\n";
                return 2;
            }
        } else if (std::strcmp(a, "--fps") == 0) {
            const char* v = need(a);
            if (!v || !parseFloat(v, opt.fps)) {
                std::cerr << "Invalid fps\n";
                return 2;
            }
        } else if (std::strcmp(a, "--time") == 0) {
            const char* v = need(a);
            if (!v || !parseFloat(v, opt.time)) {
                std::cerr << "Invalid time\n";
                return 2;
            }
            opt.hasTime = true;
        } else if (std::strcmp(a, "--scene") == 0) {
            const char* v = need(a);
            if (!v) return 2;
            opt.scenePath = v;
        } else if (std::strcmp(a, "--save-scene") == 0) {
            const char* v = need(a);
            if (!v) return 2;
            opt.saveScenePath = v;
        } else {
            std::cerr << "Unknown option: " << a << "\n";
            return 2;
        }
    }
    if (opt.help) {
        printHelp();
        return 0;
    }
    if (!opt.saveScenePath.empty()) {
        Scene s;
        if (!opt.scenePath.empty()) {
            if (!loadScene(s, opt.scenePath)) {
                std::cerr << "Failed to load scene: " << opt.scenePath << "\n";
                return 1;
            }
        } else {
            s = makePreset(opt.preset);
        }
        if (!saveScene(s, opt.saveScenePath)) {
            std::cerr << "Failed to save scene: " << opt.saveScenePath << "\n";
            return 1;
        }
        return 0;
    }
    if (opt.headless) return runHeadless(opt);
    return runEditor(opt.preset);
}
