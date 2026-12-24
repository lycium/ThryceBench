// Thryce, GPU entry: Vulkan 1.3 hardware ray queries.
#define GLFW_INCLUDE_NONE
#include <GLFW/glfw3.h>
#include <imgui.h>
#include <imgui_impl_glfw.h>
#include <imgui_impl_vulkan.h>
#include "cli.h"
#include "editor.h"
#include "renderer.h"

namespace {
int runEditor(const Options& opt, GLFWwindow* window) {
  Renderer renderer(window, opt.validation);
  Scene scene = makePreset(opt.preset);
  if (!opt.scene.empty() && !loadScene(scene, opt.scene)) std::fprintf(stderr, "cannot load scene %s\n", opt.scene.c_str());
  Editor editor(scene);
  editor.aa = opt.aa;
  editor.captureName = "thryce_capture.png";
  FrameStats stats; stats.device = renderer.device;
  const char* shot = std::getenv("THRYCE_UI_SHOT");  // UI self-test: dump the window after 90 frames and exit
  int sample = 0, frames = 0;
  while (!glfwWindowShouldClose(window)) {
    if (sample > editor.maxSamples && !editor.animate) glfwWaitEventsTimeout(.1); else glfwPollEvents();
    int fw, fh;
    glfwGetFramebufferSize(window, &fw, &fh);
    if (fw < 1 || fh < 1) { glfwWaitEventsTimeout(.1); continue; }
    ImGui_ImplVulkan_NewFrame(); ImGui_ImplGlfw_NewFrame(); ImGui::NewFrame();
    const int w = std::max(16, int(float(fw) * editor.resolution)), h = std::max(16, int(float(fh) * editor.resolution));
    if (editor.frame(stats, [&](float x, float z) { return renderer.heightAt(x, z); }) || w != renderer.width || h != renderer.height) sample = 0;
    ImGui::Render();
    bool fresh = false;
    if (sample <= editor.maxSamples) {  // adaptive edge AA first, then progressive full-frame accumulation
      renderer.trace(editor.scene, w, h, editor.time, editor.aa, sample ? sample - 1 : -1);
      fresh = sample == 0 || sample > editor.aa;
      stats.rt = renderer.timing.rt; stats.dither = renderer.timing.dither; stats.terrain = renderer.timing.terrain;
      stats.width = w; stats.height = h; stats.samples = std::max(1, sample);
      ++sample;
    }
    if (editor.wantCapture) { writePng(editor.captureName, renderer.readback().data(), w, h); editor.wantCapture = false; }
    std::vector<uint8_t> rgba;
    const bool last = shot && ++frames == 90;
    renderer.present(ImGui::GetDrawData(), fresh, last ? &rgba : nullptr);
    if (last && !rgba.empty()) {
      std::vector<uint16_t> flat(rgba.size() / 4);
      for (size_t i = 0; i < flat.size(); ++i) flat[i] = uint16_t((rgba[i * 4] >> 3) << 11 | (rgba[i * 4 + 1] >> 2) << 5 | rgba[i * 4 + 2] >> 3);
      writePng(shot, flat.data(), fw, fh);
      break;
    }
  }
  return 0;
}
}  // namespace

int main(int argc, char** argv) {
  const Options opt = parseArgs(argc, argv);
  if (opt.help) { printHelp("  --validation             enable the Khronos validation layer\n"); return 0; }
  if (opt.headless) { Renderer renderer(nullptr, opt.validation); return runHeadless(opt, renderer); }
  if (!glfwInit()) { std::fprintf(stderr, "cannot open a display; use --headless\n"); return 1; }
  glfwWindowHint(GLFW_CLIENT_API, GLFW_NO_API);
  GLFWwindow* window = glfwCreateWindow(opt.width, opt.height, "Thryce (Vulkan RT)", nullptr, nullptr);
  if (!window) { std::fprintf(stderr, "cannot create a window; use --headless\n"); glfwTerminate(); return 1; }
  ImGui::CreateContext();
  ImGui::GetIO().IniFilename = nullptr;
  Editor::style();
  const int rc = runEditor(opt, window);
  ImGui::DestroyContext();
  glfwDestroyWindow(window); glfwTerminate();
  return rc;
}
