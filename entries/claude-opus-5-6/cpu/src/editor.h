// Renderer-independent editor: ImGui panels, fly/orbit camera, picking, gizmo, undo, scene files.
#pragma once
#include <deque>
#include <functional>
#include <string>
#include "scene.h"

struct FrameStats { float rt = 0, dither = 0, terrain = 0; int width = 0, height = 0, samples = 0; const char* device = ""; };

class Editor {
 public:
  explicit Editor(Scene s) : scene(std::move(s)), committed_(scene) {}
  // Runs one UI frame between ImGui::NewFrame() and ImGui::Render(). Returns true if the image must restart.
  bool frame(const FrameStats&, const std::function<float(float, float)>& heightAt);
  static void style();

  Scene scene;
  float time = 0;
  bool animate = false, moving = false, wantCapture = false;
  int aa = 4, maxSamples = 64;
  float resolution = 1;
  std::string captureName;

 private:
  void navigate(float dt, const std::function<float(float, float)>&);
  void manipulate();
  void panels(const FrameStats&, const std::function<float(float, float)>&);
  void objectPanel(const std::function<float(float, float)>&);
  void adopt(Scene s);
  void commit();
  void step(std::deque<Scene>& from, std::deque<Scene>& to);
  bool project(vec3 p, float& x, float& y) const;
  vec3 rayThrough(float x, float y) const;

  Scene committed_;
  std::deque<Scene> undo_, redo_;
  int selected_ = -1, material_ = 0, tool_ = 0, axis_ = -1;
  float speed_ = 14;
  bool showUi_ = true, dragging_ = false;
  float grab_ = 0; vec3 grabValue_, grabPoint_;
  char path_[256] = "scene.thryce";
  std::string status_;
};
