#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <iomanip>
#include <iostream>
#include <string>
#include <vector>
#include "editor.h"
#include "png.h"
#include "render.h"
#include "scene.h"

namespace {

struct Options {
  bool headless = false;
  bool help = false;
  int preset = 0;
  int width = 1280;
  int height = 720;
  int ssaa = 0;
  int frames = 0;
  float fps = 24.0f;
  float orbitDeg = 24.0f;
  float time = 0.0f;
  bool hasTime = false;
  int threads = 0;
  std::string out;
  std::string loadPath;
  std::string saveScenePath;
  float resScale = 0.65f;
};

bool parseInt(const char* s, int& out) {
  if (!s || !*s) return false;
  char* end = nullptr;
  long v = std::strtol(s, &end, 10);
  if (!end || *end != '\0') return false;
  out = int(v);
  return true;
}

bool parseFloat(const char* s, float& out) {
  if (!s || !*s) return false;
  char* end = nullptr;
  float v = std::strtof(s, &end);
  if (!end || *end != '\0') return false;
  out = v;
  return true;
}

void printHelp() {
  std::cout
      << "Thryce - 1990s Bryce-inspired procedural scene editor & CPU ray tracer\n"
      << "Usage:\n"
      << "  thryce [--preset 0..7] [--load scene.thry] [--width W] [--height H]   (editor window)\n"
      << "  thryce --headless --preset N --width W --height H --out frame.png\n"
      << "  thryce --headless --preset N --width W --height H --frames N --fps F --out dir\n"
      << "Options:\n"
      << "  --headless          render without a window or OpenGL context\n"
      << "  --preset N          showcase preset 0..7\n"
      << "  --width W --height H  output size (default 1280x720)\n"
      << "  --out PATH          PNG file for a single frame, directory for --frames\n"
      << "  --frames N --fps F  render an animated flythrough/turntable 0000.png..\n"
      << "  --orbit-deg D       camera orbit sweep for animations (default 24)\n"
      << "  --ssaa N            supersampling grid NxN per pixel (1..4)\n"
      << "  --threads T         worker threads (0 = all cores)\n"
      << "  --time T            animation time in seconds for a single frame\n"
      << "  --load FILE         load a .thry scene\n"
      << "  --save-scene FILE   save the loaded/preset scene as .thry and exit\n"
      << "  --res-scale S       editor viewport resolution scale (default 0.65)\n"
      << "  --help              show this help\n";
}

template <class T>
T median(std::vector<T> v) {
  if (v.empty()) return T{};
  std::sort(v.begin(), v.end());
  size_t n = v.size();
  if (n & 1u) return v[n / 2];
  return (v[n / 2 - 1] + v[n / 2]) * T(0.5);
}

std::string framePath(const std::string& dir, int i) {
  char buf[64];
  std::snprintf(buf, sizeof buf, "%s/%04d.png", dir.c_str(), i);
  return std::string(buf);
}

void ensureParent(const std::string& path) {
  std::filesystem::path p(path);
  if (p.has_parent_path()) {
    std::error_code ec;
    std::filesystem::create_directories(p.parent_path(), ec);
  }
}

Camera animatedCamera(const Scene& sc, int frame, int totalFrames, float orbitDeg) {
  Camera cam = sc.cam;
  if (orbitDeg == 0.0f || totalFrames <= 1) return cam;
  float frac = float(frame) / float(totalFrames);
  float angle = (frac - 0.5f) * orbitDeg * 3.14159265358979323846f / 180.0f;
  Vec3 pivot = sc.cam.target;
  Vec3 off = cam.pos - pivot;
  float c = std::cos(angle), s = std::sin(angle);
  Vec3 rot(off.x * c + off.z * s, off.y, -off.x * s + off.z * c);
  cam.pos = pivot + rot;
  return cam;
}

}  // namespace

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
    if (std::strcmp(a, "--headless") == 0) opt.headless = true;
    else if (std::strcmp(a, "--help") == 0 || std::strcmp(a, "-h") == 0) opt.help = true;
    else if (std::strcmp(a, "--preset") == 0) {
      const char* v = need(a);
      if (!v || !parseInt(v, opt.preset)) { std::cerr << "Invalid preset\n"; return 2; }
      opt.preset = ((opt.preset % kPresetCount) + kPresetCount) % kPresetCount;
    } else if (std::strcmp(a, "--width") == 0) {
      const char* v = need(a);
      if (!v || !parseInt(v, opt.width)) { std::cerr << "Invalid width\n"; return 2; }
    } else if (std::strcmp(a, "--height") == 0) {
      const char* v = need(a);
      if (!v || !parseInt(v, opt.height)) { std::cerr << "Invalid height\n"; return 2; }
    } else if (std::strcmp(a, "--ssaa") == 0 || std::strcmp(a, "--aa") == 0) {
      const char* v = need(a);
      if (!v || !parseInt(v, opt.ssaa)) { std::cerr << "Invalid ssaa\n"; return 2; }
    } else if (std::strcmp(a, "--out") == 0) {
      const char* v = need(a);
      if (!v) return 2;
      opt.out = v;
    } else if (std::strcmp(a, "--frames") == 0) {
      const char* v = need(a);
      if (!v || !parseInt(v, opt.frames)) { std::cerr << "Invalid frames\n"; return 2; }
    } else if (std::strcmp(a, "--fps") == 0) {
      const char* v = need(a);
      if (!v || !parseFloat(v, opt.fps)) { std::cerr << "Invalid fps\n"; return 2; }
    } else if (std::strcmp(a, "--orbit-deg") == 0) {
      const char* v = need(a);
      if (!v || !parseFloat(v, opt.orbitDeg)) { std::cerr << "Invalid orbit\n"; return 2; }
    } else if (std::strcmp(a, "--time") == 0) {
      const char* v = need(a);
      if (!v || !parseFloat(v, opt.time)) { std::cerr << "Invalid time\n"; return 2; }
      opt.hasTime = true;
    } else if (std::strcmp(a, "--threads") == 0) {
      const char* v = need(a);
      if (!v || !parseInt(v, opt.threads)) { std::cerr << "Invalid threads\n"; return 2; }
    } else if (std::strcmp(a, "--load") == 0) {
      const char* v = need(a);
      if (!v) return 2;
      opt.loadPath = v;
    } else if (std::strcmp(a, "--save-scene") == 0) {
      const char* v = need(a);
      if (!v) return 2;
      opt.saveScenePath = v;
    } else if (std::strcmp(a, "--res-scale") == 0) {
      const char* v = need(a);
      if (!v || !parseFloat(v, opt.resScale)) { std::cerr << "Invalid res scale\n"; return 2; }
    } else {
      std::cerr << "Unknown option: " << a << "\n";
      return 2;
    }
  }
  if (opt.help) { printHelp(); return 0; }

  Scene scene = makePreset(opt.preset);
  if (!opt.loadPath.empty()) {
    Scene loaded;
    if (!loadScene(loaded, opt.loadPath)) {
      std::cerr << "Failed to load scene: " << opt.loadPath << "\n";
      return 1;
    }
    scene = loaded;
  }
  if (opt.ssaa > 0) scene.ssaa = std::max(1, std::min(4, opt.ssaa));
  updateScene(scene);

  if (!opt.saveScenePath.empty()) {
    if (!saveScene(scene, opt.saveScenePath)) {
      std::cerr << "Failed to save scene: " << opt.saveScenePath << "\n";
      return 1;
    }
    return 0;
  }

  if (!opt.headless) return runEditor(scene, opt.resScale);

  const int w = std::max(1, opt.width), h = std::max(1, opt.height);
  Renderer renderer(opt.threads);
  renderer.prepare(scene);
  std::cout << std::fixed << std::setprecision(3);

  if (opt.frames > 0) {
    std::string dir = opt.out.empty() ? std::string("frames") : opt.out;
    std::error_code ec;
    std::filesystem::create_directories(dir, ec);
    if (ec) {
      std::cerr << "Failed to create output directory: " << dir << "\n";
      return 1;
    }
    Scene fs = scene;
    // Warm-up frames prime the pool and caches.
    for (int i = 0; i < 2; ++i) {
      fs.cam = animatedCamera(scene, 0, opt.frames, opt.orbitDeg);
      renderer.render(fs, w, h, 0.0f);
    }
    std::vector<double> rts, dts;
    for (int i = 0; i < opt.frames; ++i) {
      float t = float(i) / (opt.fps > 0.01f ? opt.fps : 24.0f);
      fs.cam = animatedCamera(scene, i, opt.frames, opt.orbitDeg);
      const std::vector<uint16_t>& fb = renderer.render(fs, w, h, t);
      rts.push_back(renderer.stats.rtMs);
      dts.push_back(renderer.stats.ditherMs);
      if (!writePng565(framePath(dir, i), fb.data(), w, h)) {
        std::cerr << "Failed to write frame " << i << "\n";
        return 1;
      }
    }
    double rt = median(rts), dt = median(dts);
    std::cout << "RT: " << rt << " ms | Dither: " << dt << " ms\n";
    return 0;
  }

  std::string path = opt.out.empty() ? std::string("thryce.png") : opt.out;
  ensureParent(path);
  Scene fs = scene;
  if (opt.hasTime) fs.cam = animatedCamera(scene, 0, 1, 0.0f);
  // Warm-up renders at the target resolution, then median of three timed frames.
  for (int i = 0; i < 2; ++i) renderer.render(fs, w, h, opt.hasTime ? opt.time : 0.0f);
  std::vector<double> rts, dts;
  const std::vector<uint16_t>* last = nullptr;
  for (int i = 0; i < 3; ++i) {
    last = &renderer.render(fs, w, h, opt.hasTime ? opt.time : 0.0f);
    rts.push_back(renderer.stats.rtMs);
    dts.push_back(renderer.stats.ditherMs);
  }
  if (!writePng565(path, last->data(), w, h)) {
    std::cerr << "Failed to write " << path << "\n";
    return 1;
  }
  double rt = median(rts), dt = median(dts);
  std::cout << "RT: " << rt << " ms | Dither: " << dt << " ms\n";
  return 0;
}
