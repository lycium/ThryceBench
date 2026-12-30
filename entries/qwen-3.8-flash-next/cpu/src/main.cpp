// Thryce - entry point: headless CLI + editor launcher
#include "render.h"
#include "png.h"
#include "scene.h"
#include <cstdio>
#include <cstring>
#include <cstdlib>
#include <string>
#include <vector>
#include <algorithm>
#include <filesystem>
#include <system_error>
#include <sys/stat.h>
#include <sys/types.h>

using namespace th;

namespace th { int runGUI(int argc, char** argv); }

namespace {

double medianOf(std::vector<double> v) {
  if (v.empty()) return 0;
  std::sort(v.begin(), v.end());
  return v[v.size() / 2];
}

void usage() {
  printf("Thryce - 1990s-style procedural world compiler & CPU ray tracer\n");
  printf("usage: thryce [--headless] [options]\n");
  printf("  --preset <0..7>     showcase scene to load\n");
  printf("  --width <W> --height <H>\n");
  printf("  --out <path.png>    render one frame to PNG\n");
  printf("  --frames <N> --fps <F> --out <dir>   animated turntable 0000.png..\n");
  printf("  --ssaa <1..4>       samples per axis (ssaa^2 per pixel)\n");
  printf("  --threads <T>       worker threads (0 = all)\n");
  printf("  --load <file.thry>  load scene file\n");
  printf("  --save <file.thry>  save scene file\n");
  printf("  --fov <deg>         vertical field of view\n");
  printf("  --exposure <e>      exposure multiplier\n");
  printf("  --orbit-deg <deg>   total orbit sweep for animation (default 360/sweep)\n");
  printf("  --headless          no window (default with --out/--frames)\n");
}

} // namespace

int main(int argc, char** argv) {
  bool headless = false;
  int preset = 0;
  int W = 960, H = 540;
  int frames = 0, fps = 24;
  int ssaa = 1, threads = 0;
  float fov = 0, exposure = 1.f, orbitDeg = 0;
  std::string outPath = "thryce.png", loadPath, savePath;

  auto need = [&](int& i) { if (i + 1 >= argc) { fprintf(stderr, "missing value for %s\n", argv[i]); exit(2); } return argv[++i]; };
  for (int i = 1; i < argc; i++) {
    std::string a = argv[i];
    if (a == "--headless") headless = true;
    else if (a == "--glshot") { if (i + 1 < argc) i++; } // consumed by the GUI smoke test
    else if (a == "--preset") preset = atoi(need(i));
    else if (a == "--width") W = atoi(need(i));
    else if (a == "--height") H = atoi(need(i));
    else if (a == "--out") outPath = need(i);
    else if (a == "--frames") frames = atoi(need(i));
    else if (a == "--fps") fps = std::max(1, atoi(need(i)));
    else if (a == "--ssaa") ssaa = atoi(need(i));
    else if (a == "--threads") threads = atoi(need(i));
    else if (a == "--load") { loadPath = need(i); }
    else if (a == "--save") { savePath = need(i); }
    else if (a == "--fov") fov = (float)atof(need(i));
    else if (a == "--exposure") exposure = (float)atof(need(i));
    else if (a == "--orbit-deg") orbitDeg = (float)atof(need(i));
    else if (a == "--help" || a == "-h") { usage(); return 0; }
    else { fprintf(stderr, "unknown option: %s\n", a.c_str()); usage(); return 2; }
  }
  if (frames > 0) headless = true;
  if (!headless) return runGUI(argc, argv);

  if (W < 16 || H < 16) { fprintf(stderr, "resolution too small\n"); return 2; }

  Scene scene;
  loadPreset(scene, preset);
  Camera cam;
  presetCamera(preset, cam);
  if (!loadPath.empty()) {
    if (!loadScene(scene, loadPath)) {
      fprintf(stderr, "failed to load scene %s\n", loadPath.c_str());
      return 2;
    }
    cam = scene.cam; // file carries the framed camera
  }
  if (fov > 0) cam.fov = fov;
  if (!savePath.empty()) {
    scene.cam = cam;
    if (!saveScene(scene, savePath)) {
      fprintf(stderr, "failed to save scene %s\n", savePath.c_str());
      return 2;
    }
  }

  RenderOpts o;
  o.width = W; o.height = H;
  o.ssaa = std::max(1, std::min(4, ssaa));
  o.threads = threads;
  o.exposure = exposure;

  Renderer rend(scene);
  Vec3 target = loadPath.empty() ? presetTarget(preset)
                                 : cam.pos + Vec3{std::cos(cam.pitch) * std::sin(cam.yaw),
                                                 std::sin(cam.pitch),
                                                 std::cos(cam.pitch) * std::cos(cam.yaw)} * 10.f;
  Vec3 off = cam.pos - target;
  float radius = std::max(2.f, std::sqrt(off.x * off.x + off.z * off.z));
  float height = cam.pos.y;
  float startAng = std::atan2(off.x, off.z);
  float totalAng = orbitDeg > 0 ? orbitDeg * 3.14159265f / 180.f : 0.f;
  if (totalAng == 0.f) totalAng = frames > 1 ? 2.f * 3.14159265f * 0.125f : 0.f; // gentle sweep

  if (frames > 0) { // animation output directory is created on demand
    std::error_code ec;
    std::filesystem::create_directories(outPath, ec);
  }

  std::vector<uint16_t> img;
  std::vector<double> rtMs, dtMs;
  int warmup = frames > 3 ? 2 : (frames == 0 ? 1 : 0);

  int totalRender = frames > 0 ? frames : 3; // single image: warm-up renders for steady-state median
  for (int f = 0; f < totalRender; f++) {
    float t = (float)f / (float)fps;
    scene.time = t;
    if (frames > 0 && f > 0) {
      float ang = startAng + totalAng * (float)f / (float)frames;
      cam.pos = target + Vec3{std::sin(ang) * radius, height + std::sin(t * 0.9f) * 0.35f, std::cos(ang) * radius};
      cam.lookAt(target);
    }
    rend.renderFrame(cam, o, img);
    if (f >= warmup) { rtMs.push_back(rend.lastRTms); dtMs.push_back(rend.lastDitherMs); }
    if (frames > 0) {
      char name[512];
      snprintf(name, sizeof name, "%s/%04d.png", outPath.c_str(), f);
      if (!writePng565(img.data(), W, H, name)) { fprintf(stderr, "failed writing %s\n", name); return 2; }
    } else if (f == totalRender - 1) {
      if (!writePng565(img.data(), W, H, outPath)) { fprintf(stderr, "failed writing %s\n", outPath.c_str()); return 2; }
    }
  }
  printf("RT: %.2f ms | Dither: %.2f ms\n", medianOf(rtMs), medianOf(dtMs));
  return 0;
}
