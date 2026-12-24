// Thryce, CPU entry: OpenGL is used only to present the finished RGB565 framebuffer and the UI.
#include <GLFW/glfw3.h>
#include <imgui.h>
#include <imgui_impl_glfw.h>
#include <imgui_impl_opengl2.h>
#include "cli.h"
#include "editor.h"
#include "render.h"
#include "simd.h"

#ifndef GL_UNSIGNED_SHORT_5_6_5
#define GL_UNSIGNED_SHORT_5_6_5 0x8363
#endif
#ifndef GL_CLAMP_TO_EDGE
#define GL_CLAMP_TO_EDGE 0x812F
#endif

int main(int argc, char** argv) {
  const Options opt = parseArgs(argc, argv);
  if (opt.help) { printHelp(""); return 0; }
  Renderer renderer;
  if (opt.headless) return runHeadless(opt, renderer);

  if (!glfwInit()) { std::fprintf(stderr, "cannot open a display; use --headless\n"); return 1; }
  GLFWwindow* window = glfwCreateWindow(opt.width, opt.height, "Thryce (CPU)", nullptr, nullptr);
  if (!window) { std::fprintf(stderr, "cannot create an OpenGL window; use --headless\n"); glfwTerminate(); return 1; }
  glfwMakeContextCurrent(window);
  glfwSwapInterval(1);
  ImGui::CreateContext();
  ImGui::GetIO().IniFilename = nullptr;
  Editor::style();
  ImGui_ImplGlfw_InitForOpenGL(window, true);
  ImGui_ImplOpenGL2_Init();

  Scene scene = makePreset(opt.preset);
  if (!opt.scene.empty() && !loadScene(scene, opt.scene)) std::fprintf(stderr, "cannot load scene %s\n", opt.scene.c_str());
  Editor editor(scene);
  editor.aa = opt.aa;
  editor.captureName = "thryce_capture.png";
  char device[64]; std::snprintf(device, sizeof device, "CPU, %d threads x %d SIMD lanes", int(std::thread::hardware_concurrency()), W);
  FrameStats stats; stats.device = device;
  GLuint texture = 0;
  glGenTextures(1, &texture);
  const std::vector<uint16_t>* image = nullptr;
  int sample = 0, lastW = 0, lastH = 0, frames = 0;

  while (!glfwWindowShouldClose(window)) {
    if (sample >= editor.maxSamples && !editor.animate) glfwWaitEventsTimeout(.1); else glfwPollEvents();
    int fw, fh;
    glfwGetFramebufferSize(window, &fw, &fh);
    if (fw < 1 || fh < 1) { glfwWaitEventsTimeout(.1); continue; }
    ImGui_ImplOpenGL2_NewFrame(); ImGui_ImplGlfw_NewFrame(); ImGui::NewFrame();
    const int w = std::max(16, int(float(fw) * editor.resolution)), h = std::max(16, int(float(fh) * editor.resolution));
    if (editor.frame(stats, [&](float x, float z) { return renderer.heightAt(x, z); }) || w != lastW || h != lastH) sample = 0;
    ImGui::Render();

    // First frame after a change: adaptive edge AA. Then accumulate jittered full-frame samples.
    if (sample <= editor.maxSamples) {
      image = &renderer.render(editor.scene, w, h, editor.time, editor.aa, sample ? sample - 1 : -1);
      if (sample == 0 || sample > editor.aa) {  // keep the clean first image until accumulation overtakes it
        glBindTexture(GL_TEXTURE_2D, texture);
        glPixelStorei(GL_UNPACK_ALIGNMENT, 2); glPixelStorei(GL_UNPACK_ROW_LENGTH, 0);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE); glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGB, w, h, 0, GL_RGB, GL_UNSIGNED_SHORT_5_6_5, image->data());
      }
      stats.rt = renderer.timing.rt; stats.dither = renderer.timing.dither; stats.terrain = renderer.timing.terrain;
      stats.width = w; stats.height = h; stats.samples = std::max(1, sample);
      ++sample;
    }
    if (editor.wantCapture && image) { writePng(editor.captureName, image->data(), w, h); editor.wantCapture = false; }
    lastW = w; lastH = h;
    glViewport(0, 0, fw, fh);
    glMatrixMode(GL_PROJECTION); glLoadIdentity(); glMatrixMode(GL_MODELVIEW); glLoadIdentity();
    glEnable(GL_TEXTURE_2D); glDisable(GL_BLEND); glBindTexture(GL_TEXTURE_2D, texture); glColor3f(1, 1, 1);
    glBegin(GL_TRIANGLE_STRIP);
    glTexCoord2f(0, 1); glVertex2f(-1, -1); glTexCoord2f(1, 1); glVertex2f(1, -1); glTexCoord2f(0, 0); glVertex2f(-1, 1); glTexCoord2f(1, 0); glVertex2f(1, 1);
    glEnd();
    ImGui_ImplOpenGL2_RenderDrawData(ImGui::GetDrawData());
    if (const char* shot = std::getenv("THRYCE_UI_SHOT"); shot && ++frames == 90) {  // UI self-test: dump the window and exit
      std::vector<uint8_t> rgb(size_t(fw) * size_t(fh) * 3);
      glPixelStorei(GL_PACK_ALIGNMENT, 1); glReadPixels(0, 0, fw, fh, GL_RGB, GL_UNSIGNED_BYTE, rgb.data());
      std::vector<uint16_t> flat(size_t(fw) * size_t(fh));
      for (int y = 0; y < fh; ++y) for (int x = 0; x < fw; ++x) { const uint8_t* p = &rgb[size_t((fh - 1 - y) * fw + x) * 3]; flat[size_t(y * fw + x)] = uint16_t((p[0] >> 3) << 11 | (p[1] >> 2) << 5 | p[2] >> 3); }
      writePng(shot, flat.data(), fw, fh);
      break;
    }
    glfwSwapBuffers(window);
  }
  ImGui_ImplOpenGL2_Shutdown(); ImGui_ImplGlfw_Shutdown(); ImGui::DestroyContext();
  glfwDestroyWindow(window); glfwTerminate();
  return 0;
}
