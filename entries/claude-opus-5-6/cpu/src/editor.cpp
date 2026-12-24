#include "editor.h"
#include <imgui.h>
#include <cstdio>
#include <random>

namespace {
struct UiVisitor {
  bool changed = false;
  void section(const char* name) { ImGui::SeparatorText(name); }
  void operator()(const char* k, float& f, float d, float lo, float hi) {
    changed |= ImGui::SliderFloat(k, &f, lo, hi, hi - lo <= 1.5f ? "%.3f" : "%.2f", hi - lo > 100 ? ImGuiSliderFlags_Logarithmic * (lo >= 0) : 0);
    reset(k, f, d);
  }
  void operator()(const char* k, int& f, int d, int lo, int hi) { changed |= ImGui::SliderInt(k, &f, lo, hi); reset(k, f, d); }
  void operator()(const char* k, vec3& f, vec3 d, float lo, float hi) { changed |= ImGui::DragFloat3(k, &f.x, .05f, lo, hi, "%.2f"); reset(k, f, d); }
  void color(const char* k, vec3& f, vec3 d) { changed |= ImGui::ColorEdit3(k, &f.x, ImGuiColorEditFlags_NoInputs); reset(k, f, d); }
  void combo(const char* k, int& f, int, const char* items) { changed |= ImGui::Combo(k, &f, items); }
  void flag(const char* k, int& f, int) { bool b = f != 0; if (ImGui::Checkbox(k, &b)) { f = b; changed = true; } }
  template <class T> void reset(const char* k, T& f, T d) {  // right-click restores the default
    ImGui::PushID(k);
    if (ImGui::BeginPopupContextItem("reset")) { if (ImGui::MenuItem("Reset to default")) { f = d; changed = true; } ImGui::EndPopup(); }
    ImGui::PopID();
  }
};
struct Encoder {  // flat numeric image of a scene, for change detection
  std::vector<float> v;
  void section(const char*) {}
  template <class T, class L> void operator()(const char*, T& f, T, L, L) { if constexpr (std::is_same_v<T, vec3>) color("", f, f); else v.push_back(float(f)); }
  void color(const char*, vec3& f, vec3) { v.push_back(f.x); v.push_back(f.y); v.push_back(f.z); }
  void combo(const char*, int& f, int, const char*) { v.push_back(float(f)); }
  void flag(const char*, int& f, int) { v.push_back(float(f)); }
};
std::vector<float> encode(Scene s, bool camera) {
  Encoder e;
  if (camera) visit(e, s.cam);
  visit(e, s.sky); visit(e, s.ter); visit(e, s.wat); visit(e, s.ground);
  e.v.push_back(float(s.mats.size()));
  for (auto& m : s.mats) visit(e, m);
  for (auto& o : s.objs) visit(e, o);
  return e.v;
}
float random(float lo, float hi) { static std::mt19937 rng{std::random_device{}()}; return std::uniform_real_distribution<float>(lo, hi)(rng); }
vec3 randomColor(float lo, float hi) { return {random(lo, hi), random(lo, hi), random(lo, hi)}; }
vec3 blend(vec3 a, vec3 b, float t) { return a + (b - a) * t; }

void randomSky(Sky& s) {
  s.sunAz = random(-180, 180); s.sunEl = random(3, 65); s.sunSize = random(.8f, 4); s.glow = random(.3f, 1.2f);
  const float low = 1 - std::min(s.sunEl / 35.f, 1.f);
  s.sunColor = blend({1, .95f, .85f}, {1, .6f, .3f}, low);
  s.zenith = blend({.1f, .24f, .58f}, randomColor(.02f, .4f), random(0, .8f));
  s.horizon = blend(blend({.6f, .75f, .92f}, {.98f, .58f, .34f}, low), randomColor(.3f, 1), random(0, .4f));
  s.hazeColor = blend(s.horizon, vec3(.85f), .3f); s.haze = random(.05f, .5f); s.hazeHeight = random(6, 40);
  s.ambientColor = blend(s.zenith, vec3(.62f), .65f);
  s.cover = random(.2f, .75f); s.cirrus = random(0, .9f); s.cloudScale = random(.5f, 2); s.cloudSoft = random(.15f, .6f);
  s.cloudLit = blend(vec3(1), s.sunColor, .5f); s.cloudDark = blend(s.zenith, vec3(.5f), .6f);
}
void randomTerrain(Terrain& t) {
  t.type = int(random(0, 4.99f)); t.seed = int(random(0, 9999)); t.freq = random(.008f, .03f); t.height = random(18, 65);
  t.warp = random(0, .8f); t.terrace = random(0, 1) < .3f ? random(.4f, .9f) : 0.f; t.terraces = std::floor(random(4, 12)); t.sharp = random(.7f, 1.8f); t.gain = random(.42f, .58f);
}
Material randomMaterial() {
  Material m = make<Material>();
  m.pattern = int(random(0, 7.99f)); m.a = randomColor(.3f, 1); m.b = randomColor(.1f, .9f); m.c = randomColor(0, .8f);
  m.scale = std::exp2(random(-2, 2)); m.turb = random(.3f, 3); m.contrast = random(.7f, 2); m.bump = random(0, 1) < .4f ? random(0, 1.2f) : 0.f;
  m.reflect_ = random(0, 1) < .5f ? random(.05f, .7f) : 0.f; m.metal = random(0, 1); m.specular = random(0, 1); m.shininess = random(10, 200);
  return m;
}
constexpr ImU32 kAxisColor[3] = {IM_COL32(235, 90, 70, 255), IM_COL32(120, 210, 90, 255), IM_COL32(90, 140, 245, 255)};
vec3 axisDir(int i) { return {i == 0 ? 1.f : 0.f, i == 1 ? 1.f : 0.f, i == 2 ? 1.f : 0.f}; }
}  // namespace

void Editor::style() {
  ImGui::StyleColorsDark();
  ImGuiStyle& s = ImGui::GetStyle();
  s.WindowRounding = 10; s.FrameRounding = 6; s.GrabRounding = 8; s.PopupRounding = 6; s.TabRounding = 6; s.FrameBorderSize = 1; s.ScrollbarSize = 11;
  auto set = [&](ImGuiCol c, float r, float g, float b, float a = 1) { s.Colors[c] = ImVec4(r, g, b, a); };
  set(ImGuiCol_WindowBg, .17f, .16f, .19f, .90f); set(ImGuiCol_TitleBgActive, .36f, .27f, .24f); set(ImGuiCol_TitleBg, .24f, .20f, .20f);
  set(ImGuiCol_FrameBg, .10f, .10f, .13f); set(ImGuiCol_FrameBgHovered, .22f, .19f, .22f); set(ImGuiCol_FrameBgActive, .30f, .24f, .24f);
  set(ImGuiCol_Button, .38f, .31f, .29f); set(ImGuiCol_ButtonHovered, .56f, .42f, .33f); set(ImGuiCol_ButtonActive, .72f, .50f, .32f);
  set(ImGuiCol_Header, .40f, .31f, .28f); set(ImGuiCol_HeaderHovered, .54f, .40f, .32f); set(ImGuiCol_HeaderActive, .66f, .46f, .32f);
  set(ImGuiCol_SliderGrab, .86f, .62f, .36f); set(ImGuiCol_SliderGrabActive, 1.f, .76f, .44f); set(ImGuiCol_CheckMark, .95f, .72f, .40f);
  set(ImGuiCol_Tab, .26f, .22f, .22f); set(ImGuiCol_TabSelected, .52f, .38f, .30f); set(ImGuiCol_TabHovered, .62f, .45f, .33f); set(ImGuiCol_Border, .48f, .40f, .36f, .45f);
}

bool Editor::project(vec3 p, float& x, float& y) const {
  const ImVec2 size = ImGui::GetIO().DisplaySize;
  const Frame f = makeFrame(scene, std::max(1, int(size.x)), std::max(1, int(size.y)), 0);
  const vec3 r = p - f.eye;
  const float z = dot(r, f.fwd);
  if (z < .05f) return false;
  x = size.x * .5f + dot(r, f.right) / (z * f.pixel); y = size.y * .5f - dot(r, f.up) / (z * f.pixel);
  return true;
}
vec3 Editor::rayThrough(float x, float y) const {
  const ImVec2 size = ImGui::GetIO().DisplaySize;
  const Frame f = makeFrame(scene, std::max(1, int(size.x)), std::max(1, int(size.y)), 0);
  return normalize(f.fwd + f.right * ((x - size.x * .5f) * f.pixel) + f.up * ((size.y * .5f - y) * f.pixel));
}

void Editor::navigate(float dt, const std::function<float(float, float)>& heightAt) {
  ImGuiIO& io = ImGui::GetIO();
  Camera& c = scene.cam;
  if (!io.WantCaptureMouse || moving) {
    const float turn = c.fov * .0022f;
    if (ImGui::IsMouseDragging(ImGuiMouseButton_Right, 0)) { c.yaw += io.MouseDelta.x * turn; c.pitch = std::clamp(c.pitch - io.MouseDelta.y * turn, -89.f, 89.f); }
    if (ImGui::IsMouseDragging(ImGuiMouseButton_Middle, 0)) {
      const vec3 f = cameraForward(c), right = normalize(cross(vec3(0, 1, 0), f)), up = cross(f, right);
      if (io.KeyShift) c.pos = c.pos + (right * -io.MouseDelta.x + up * io.MouseDelta.y) * (c.focus * .0015f);
      else {  // orbit around the focus point
        const vec3 pivot = c.pos + f * c.focus;
        c.yaw += io.MouseDelta.x * .25f; c.pitch = std::clamp(c.pitch - io.MouseDelta.y * .25f, -89.f, 89.f);
        c.pos = pivot - cameraForward(c) * c.focus;
      }
    }
  }
  if (!io.WantCaptureMouse && io.MouseWheel != 0) {
    if (ImGui::IsMouseDown(ImGuiMouseButton_Right)) speed_ = std::clamp(speed_ * std::exp2(io.MouseWheel * .3f), 1.f, 200.f);
    else { const float step = c.focus * (1 - std::exp2(-io.MouseWheel * .15f)); c.pos = c.pos + cameraForward(c) * step; c.focus = std::max(2.f, c.focus - step); }
  }
  if (!io.WantTextInput && !io.KeyCtrl) {
    auto axis = [](ImGuiKey a, ImGuiKey b) { return float(ImGui::IsKeyDown(a)) - float(ImGui::IsKeyDown(b)); };
    const vec3 f = cameraForward(c), right = normalize(cross(vec3(0, 1, 0), f));
    const vec3 v = f * axis(ImGuiKey_W, ImGuiKey_S) + right * axis(ImGuiKey_D, ImGuiKey_A) + vec3(0, 1, 0) * axis(ImGuiKey_E, ImGuiKey_Q);
    c.pos = c.pos + v * (speed_ * dt * (io.KeyShift ? 4.f : 1.f));
    if (dot(v, v) > 0) c.pos.y = std::max(c.pos.y, heightAt(c.pos.x, c.pos.z) + .8f);
    if (ImGui::IsKeyPressed(ImGuiKey_1)) tool_ = 0;
    if (ImGui::IsKeyPressed(ImGuiKey_2)) tool_ = 1;
    if (ImGui::IsKeyPressed(ImGuiKey_3)) tool_ = 2;
    if (ImGui::IsKeyPressed(ImGuiKey_Tab)) showUi_ = !showUi_;
    if (ImGui::IsKeyPressed(ImGuiKey_Space)) animate = !animate;
    if (selected_ >= 0 && ImGui::IsKeyPressed(ImGuiKey_F)) {
      const Object& o = scene.objs[size_t(selected_)];
      c.focus = 4.f * std::max({o.scale.x, o.scale.y, o.scale.z}); c.pos = o.pos - f * c.focus;
    }
    if (selected_ >= 0 && ImGui::IsKeyPressed(ImGuiKey_Delete)) { scene.objs.erase(scene.objs.begin() + selected_); selected_ = -1; }
  }
  moving = ImGui::IsMouseDown(ImGuiMouseButton_Right) || ImGui::IsMouseDown(ImGuiMouseButton_Middle);
}

void Editor::manipulate() {
  ImGuiIO& io = ImGui::GetIO();
  ImDrawList* draw = ImGui::GetBackgroundDrawList();
  int hover = -1;
  if (selected_ >= int(scene.objs.size())) selected_ = -1;
  float cx = 0, cy = 0;
  if (selected_ >= 0 && project(scene.objs[size_t(selected_)].pos, cx, cy)) {
    Object& o = scene.objs[size_t(selected_)];
    const float arm = length(o.pos - scene.cam.pos) * scene.cam.fov * .0028f;
    float best = 12;
    for (int i = 0; i < 3; ++i) {
      float x, y;
      if (!project(o.pos + axisDir(i) * arm, x, y)) continue;
      const float dx = x - cx, dy = y - cy, len2 = dx * dx + dy * dy, s = len2 > 1 ? std::clamp(((io.MousePos.x - cx) * dx + (io.MousePos.y - cy) * dy) / len2, .15f, 1.1f) : 0;
      const float dist = std::hypot(io.MousePos.x - cx - dx * s, io.MousePos.y - cy - dy * s);
      if (dist < best && axis_ < 0) { best = dist; hover = i; }
    }
    if (dragging_ && axis_ >= 0) {
      const vec3 a = axisDir(axis_), d = rayThrough(io.MousePos.x, io.MousePos.y), w = grabPoint_ - scene.cam.pos;
      const float b = dot(a, d), den = std::max(1 - b * b, 1e-3f), along = (b * dot(w, d) - dot(w, a)) / den;  // closest point on the axis line
      if (grab_ > 1e8f) grab_ = along;
      const float delta = along - grab_;
      if (tool_ == 0) o.pos[axis_] = grabValue_[axis_] + delta;
      else if (tool_ == 1) o.rot[axis_] = grabValue_[axis_] + delta * 90.f / arm;
      else if (io.KeyShift) for (int i = 0; i < 3; ++i) o.scale[i] = std::max(.02f, grabValue_[i] * std::exp2(delta / arm));
      else o.scale[axis_] = std::max(.02f, grabValue_[axis_] * std::exp2(delta / arm));
    }
    for (int i = 0; i < 3; ++i) {
      float x, y;
      if (!project(o.pos + axisDir(i) * arm, x, y)) continue;
      const bool hot = i == hover || i == axis_;
      const ImU32 col = hot ? IM_COL32(255, 220, 110, 255) : kAxisColor[i];
      draw->AddLine({cx, cy}, {x, y}, IM_COL32(0, 0, 0, 140), 6); draw->AddLine({cx, cy}, {x, y}, col, 3);
      if (tool_ == 0) draw->AddCircleFilled({x, y}, 7, col); else if (tool_ == 1) draw->AddCircle({x, y}, 8, col, 0, 3); else draw->AddRectFilled({x - 6, y - 6}, {x + 6, y + 6}, col);
    }
    draw->AddCircleFilled({cx, cy}, 5, IM_COL32(255, 235, 200, 255));
  }
  if (!io.WantCaptureMouse && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
    dragging_ = true; axis_ = hover;
    if (hover < 0) selected_ = pickObject(scene, scene.cam.pos, rayThrough(io.MousePos.x, io.MousePos.y));
    if (selected_ >= 0) {
      const Object& o = scene.objs[size_t(selected_)];
      grab_ = 1e9f; grabPoint_ = o.pos; grabValue_ = tool_ == 0 ? o.pos : tool_ == 1 ? o.rot : o.scale; material_ = o.mat;
    }
  }
  if (dragging_ && axis_ < 0 && selected_ >= 0 && ImGui::IsMouseDragging(ImGuiMouseButton_Left, 4)) {  // free drag on the horizontal plane
    const vec3 d = rayThrough(io.MousePos.x, io.MousePos.y), a = rayThrough(io.MouseClickedPos[0].x, io.MouseClickedPos[0].y);
    const float h = grabPoint_.y - scene.cam.pos.y;
    if (d.y * h > 1e-3f && a.y * h > 1e-3f) {
      const vec3 move = d * std::min(h / d.y, 400.f) - a * std::min(h / a.y, 400.f);
      Object& o = scene.objs[size_t(selected_)];
      o.pos.x = grabPoint_.x + move.x; o.pos.z = grabPoint_.z + move.z;
    }
  }
  if (!ImGui::IsMouseDown(ImGuiMouseButton_Left)) { dragging_ = false; axis_ = -1; }
}

void Editor::adopt(Scene s) { scene = std::move(s); selected_ = -1; material_ = 0; }

void Editor::commit() {  // called when no widget or drag is active: snapshot finished edits
  if (encode(scene, false) == encode(committed_, false)) { committed_.cam = scene.cam; return; }
  undo_.push_back(std::move(committed_));
  if (undo_.size() > 100) undo_.pop_front();
  redo_.clear();
  committed_ = scene;
}

void Editor::step(std::deque<Scene>& from, std::deque<Scene>& to) {  // undo or redo, keeping the current view
  const Camera cam = scene.cam;
  to.push_back(scene); scene = from.back(); from.pop_back();
  scene.cam = cam; committed_ = scene;
}

void Editor::objectPanel(const std::function<float(float, float)>& heightAt) {
  ImGui::TextDisabled("Create");
  for (int i = 0; i < PrimTypes; ++i) {
    if (i % 3) ImGui::SameLine();
    if (!ImGui::Button(kPrimNames[i], {86, 0})) continue;
    Object o = make<Object>();
    o.type = i; o.pos = scene.cam.pos + cameraForward(scene.cam) * std::min(scene.cam.focus, 30.f); o.mat = std::clamp(material_, 0, int(scene.mats.size()) - 1);
    scene.objs.push_back(o); selected_ = int(scene.objs.size()) - 1;
  }
  ImGui::RadioButton("Move (1)", &tool_, 0); ImGui::SameLine(); ImGui::RadioButton("Rotate (2)", &tool_, 1); ImGui::SameLine(); ImGui::RadioButton("Scale (3)", &tool_, 2);
  if (ImGui::BeginListBox("##objects", {-1, 130})) {
    for (int i = 0; i < int(scene.objs.size()); ++i) {
      const Object& o = scene.objs[size_t(i)];
      char label[96], group[24] = "";
      if (o.group) std::snprintf(group, sizeof group, "  [%c group %d]", "+-x"[o.op], o.group);
      std::snprintf(label, sizeof label, "%02d %s%s", i, kPrimNames[o.type], group);
      if (ImGui::Selectable(label, i == selected_)) { selected_ = i; material_ = o.mat; }
    }
    ImGui::EndListBox();
  }
  if (selected_ < 0 || selected_ >= int(scene.objs.size())) { ImGui::TextWrapped("Click an object in the view to select it. Give objects the same group number to combine them: negatives carve positives, intersects trim them."); return; }
  if (ImGui::Button("Duplicate")) { Object o = scene.objs[size_t(selected_)]; o.pos.x += o.scale.x * 2; scene.objs.push_back(o); selected_ = int(scene.objs.size()) - 1; }
  ImGui::SameLine();
  if (ImGui::Button("Land")) {
    Object& o = scene.objs[size_t(selected_)];
    float ground = std::max(heightAt(o.pos.x, o.pos.z), scene.ground.mat >= -1 ? scene.ground.level : -1e9f);
    if (scene.wat.enabled) ground = std::max(ground, scene.wat.level);
    if (ground > -1e8f) o.pos.y = ground + o.scale.y;
  }
  ImGui::SameLine();
  if (ImGui::Button("Delete")) { scene.objs.erase(scene.objs.begin() + selected_); selected_ = -1; return; }
  UiVisitor v;
  Object& o = scene.objs[size_t(selected_)];
  visit(v, o);
  o.mat = std::clamp(o.mat, 0, int(scene.mats.size()) - 1);
}

void Editor::panels(const FrameStats& st, const std::function<float(float, float)>& heightAt) {
  ImGui::SetNextWindowPos({12, 12}, ImGuiCond_FirstUseEver);
  ImGui::SetNextWindowSize({352, 660}, ImGuiCond_FirstUseEver);
  if (ImGui::Begin("Thryce")) {
    ImGui::Text("RT %.2f ms   Dither %.2f ms", double(st.rt), double(st.dither));
    ImGui::TextDisabled("%s", st.device);
    ImGui::TextDisabled("%dx%d RGB565, %d spp, terrain %.1f ms", st.width, st.height, st.samples, double(st.terrain));
    ImGui::PushItemWidth(150);
    if (ImGui::BeginTabBar("labs")) {
      UiVisitor v;
      if (ImGui::BeginTabItem("Scene")) {
        ImGui::SeparatorText("Showcase");
        for (int i = 0; i < presetCount(); ++i) { if (i % 2) ImGui::SameLine(); if (ImGui::Button(presetName(i), {150, 0})) adopt(makePreset(i)); }
        ImGui::SeparatorText("File");
        ImGui::InputText("path", path_, sizeof path_);
        if (ImGui::Button("Save (Ctrl+S)")) status_ = saveScene(scene, path_) ? "saved" : "could not write the file";
        ImGui::SameLine();
        if (ImGui::Button("Load (Ctrl+O)")) { Scene s; if (loadScene(s, path_)) { adopt(std::move(s)); status_ = "loaded"; } else status_ = "not a readable Thryce scene"; }
        ImGui::SameLine();
        if (ImGui::Button("PNG")) { wantCapture = true; status_ = "image written to " + captureName; }
        if (!status_.empty()) ImGui::TextDisabled("%s", status_.c_str());
        ImGui::BeginDisabled(undo_.empty()); if (ImGui::Button("Undo")) step(undo_, redo_); ImGui::EndDisabled();
        ImGui::SameLine();
        ImGui::BeginDisabled(redo_.empty()); if (ImGui::Button("Redo")) step(redo_, undo_); ImGui::EndDisabled();
        ImGui::SeparatorText("View");
        ImGui::Checkbox("animate water & clouds (Space)", &animate);
        ImGui::SliderInt("edge samples", &aa, 0, 16); ImGui::SliderInt("still samples", &maxSamples, 1, 256); ImGui::SliderFloat("resolution", &resolution, .25f, 2.f, "%.2fx");
        ImGui::SliderFloat("fly speed", &speed_, 1, 200, "%.1f", ImGuiSliderFlags_Logarithmic);
        visit(v, scene.cam);
        ImGui::TextWrapped("Right-drag look, WASD/QE fly (Shift fast), middle-drag orbit (Shift pan), wheel dolly. Left-click selects, drag moves. F frames, Del deletes, Tab hides panels. Right-click a slider to reset it.");
        ImGui::EndTabItem();
      }
      if (ImGui::BeginTabItem("Sky")) { if (ImGui::Button("Surprise me", {-1, 0})) randomSky(scene.sky); visit(v, scene.sky); ImGui::EndTabItem(); }
      if (ImGui::BeginTabItem("Terrain")) {
        if (ImGui::Button("New seed", {145, 0})) scene.ter.seed = int(random(0, 9999));
        ImGui::SameLine(); if (ImGui::Button("Surprise me", {145, 0})) randomTerrain(scene.ter);
        visit(v, scene.ter); ImGui::EndTabItem();
      }
      if (ImGui::BeginTabItem("Water")) {
        visit(v, scene.wat);
        ImGui::SeparatorText("Infinite ground"); ImGui::PushID("ground"); visit(v, scene.ground); ImGui::PopID();
        scene.ground.mat = std::min(scene.ground.mat, int(scene.mats.size()) - 1);
        ImGui::TextDisabled("material -2: none, -1: terrain shading"); ImGui::EndTabItem();
      }
      if (ImGui::BeginTabItem("Objects")) { objectPanel(heightAt); ImGui::EndTabItem(); }
      if (ImGui::BeginTabItem("Materials")) {
        material_ = std::clamp(material_, 0, int(scene.mats.size()) - 1);
        ImGui::SliderInt("edit", &material_, 0, int(scene.mats.size()) - 1, "material %d");
        if (ImGui::Button("New") && scene.mats.size() < 64) { scene.mats.push_back(make<Material>()); material_ = int(scene.mats.size()) - 1; }
        ImGui::SameLine(); if (ImGui::Button("Copy") && scene.mats.size() < 64) { scene.mats.push_back(Material(scene.mats[size_t(material_)])); material_ = int(scene.mats.size()) - 1; }
        ImGui::SameLine(); if (ImGui::Button("Surprise me")) scene.mats[size_t(material_)] = randomMaterial();
        if (selected_ >= 0 && selected_ < int(scene.objs.size())) { ImGui::SameLine(); if (ImGui::Button("Assign")) scene.objs[size_t(selected_)].mat = material_; }
        visit(v, scene.mats[size_t(material_)]); ImGui::EndTabItem();
      }
      ImGui::EndTabBar();
    }
    ImGui::PopItemWidth();
  }
  ImGui::End();
}

bool Editor::frame(const FrameStats& st, const std::function<float(float, float)>& heightAt) {
  const Scene before = scene;
  ImGuiIO& io = ImGui::GetIO();
  if (scene.mats.empty()) scene.mats.push_back(make<Material>());
  navigate(std::min(io.DeltaTime, .1f), heightAt);
  manipulate();
  if (showUi_) panels(st, heightAt);
  if (io.KeyCtrl && !io.WantTextInput) {
    if (ImGui::IsKeyPressed(ImGuiKey_S)) status_ = saveScene(scene, path_) ? "saved" : "could not write the file";
    if (ImGui::IsKeyPressed(ImGuiKey_O)) { Scene s; if (loadScene(s, path_)) { adopt(std::move(s)); status_ = "loaded"; } }
    if (ImGui::IsKeyPressed(ImGuiKey_Z) && !undo_.empty() && !io.KeyShift) step(undo_, redo_);
    else if ((ImGui::IsKeyPressed(ImGuiKey_Y) || (io.KeyShift && ImGui::IsKeyPressed(ImGuiKey_Z))) && !redo_.empty()) step(redo_, undo_);
  }
  if (!ImGui::IsAnyItemActive() && !dragging_) commit();
  if (animate) time += io.DeltaTime;
  const bool changed = encode(before, true) != encode(scene, true);
  return changed || animate;
}
