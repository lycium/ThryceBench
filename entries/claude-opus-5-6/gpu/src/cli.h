// Command line and headless driver, generic over the renderer.
#pragma once
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include "image.h"
#include "scene.h"

struct Options {
  bool headless = false, help = false, validation = false;
  int preset = 0, width = 1280, height = 720, frames = 0, aa = 4, repeat = 9;
  float fps = 24;
  std::string out = "thryce.png", scene;
};
inline Options parseArgs(int argc, char** argv) {
  Options o;
  for (int i = 1; i < argc; ++i) {
    const std::string a = argv[i];
    auto next = [&] { return i + 1 < argc ? argv[++i] : ""; };
    if (a == "--headless") o.headless = true;
    else if (a == "--validation") o.validation = true;
    else if (a == "--preset") o.preset = std::atoi(next());
    else if (a == "--width") o.width = std::clamp(std::atoi(next()), 16, 16384);
    else if (a == "--height") o.height = std::clamp(std::atoi(next()), 16, 16384);
    else if (a == "--frames") o.frames = std::max(0, std::atoi(next()));
    else if (a == "--fps") o.fps = std::max(1.f, float(std::atof(next())));
    else if (a == "--aa") o.aa = std::clamp(std::atoi(next()), 0, 64);
    else if (a == "--repeat") o.repeat = std::clamp(std::atoi(next()), 1, 1000);
    else if (a == "--out") o.out = next();
    else if (a == "--scene") o.scene = next();
    else { if (a != "--help" && a != "-h") std::fprintf(stderr, "unknown option: %s\n", a.c_str()); o.help = true; }
  }
  return o;
}
inline void printHelp(const char* extra) {
  std::printf("Thryce - a 1990s-style procedural landscape ray tracer\n\n"
              "  (no arguments)           interactive editor\n"
              "  --headless               render without a window\n"
              "  --preset <0..%d>          showcase scene\n"
              "  --scene <file.thryce>    render or open a saved scene\n"
              "  --width <W> --height <H> --out <path.png>\n"
              "  --frames <N> --fps <F> --out <dir>   animated sequence 0000.png..\n"
              "  --aa <N>                 extra samples on edge pixels (default 4, 0 = off)\n"
              "  --repeat <N>             timing frames after one warm-up; the median is reported (default 9)\n%s\nPresets:\n",
              presetCount() - 1, extra);
  for (int i = 0; i < presetCount(); ++i) std::printf("  %d  %s\n", i, presetName(i));
}
template <class R> int runHeadless(const Options& o, R& renderer) {
  Scene scene = makePreset(o.preset);
  if (!o.scene.empty() && !loadScene(scene, o.scene)) { std::fprintf(stderr, "cannot load scene %s\n", o.scene.c_str()); return 1; }
  auto median = [](std::vector<float> v) { std::sort(v.begin(), v.end()); return v[v.size() / 2]; };
  std::vector<float> rt, dither;
  auto report = [&](const char* what) {
    std::printf("%s | %dx%d | RT: %.3f ms | Dither: %.3f ms | Terrain: %.2f ms | median of %zu %s\n", scene.name.c_str(), o.width, o.height, double(median(rt)),
                double(median(dither)), double(renderer.timing.terrain), rt.size(), what);
  };
  if (o.frames) {
    std::error_code ec;
    std::filesystem::create_directories(o.out, ec);
    const Camera home = scene.cam;
    for (int i = 0; i < o.frames; ++i) {
      scene.cam = home;
      animateCamera(scene.cam, float(i) / float(o.frames));
      renderer.setScene(scene);
      scene.cam.pos.y = std::max(scene.cam.pos.y, renderer.heightAt(scene.cam.pos.x, scene.cam.pos.z) + 1.5f);
      const auto& px = renderer.render(scene, o.width, o.height, float(i) / o.fps, o.aa);
      rt.push_back(renderer.timing.rt); dither.push_back(renderer.timing.dither);
      char name[32]; std::snprintf(name, sizeof name, "/%04d.png", i);
      if (!writePng(o.out + name, px.data(), o.width, o.height)) { std::fprintf(stderr, "cannot write %s%s\n", o.out.c_str(), name); return 1; }
    }
    report("animation frames");
    return 0;
  }
  const std::vector<uint16_t>* px = nullptr;
  for (int i = 0; i <= o.repeat; ++i) {
    px = &renderer.render(scene, o.width, o.height, 0, o.aa);
    if (i) { rt.push_back(renderer.timing.rt); dither.push_back(renderer.timing.dither); }
  }
  if (!writePng(o.out, px->data(), o.width, o.height)) { std::fprintf(stderr, "cannot write %s\n", o.out.c_str()); return 1; }
  report("frames after warm-up");
  return 0;
}
