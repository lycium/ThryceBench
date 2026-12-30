// Thryce - real-time Bryce-style scene editor (GLFW + Dear ImGui, GL present only)
#include "render.h"
#include "png.h"
#include "scene.h"
#include "noise.h"

#define GLFW_INCLUDE_NONE
#include <GLFW/glfw3.h>
#include "imgui.h"
#include "imgui_impl_glfw.h"
#include "imgui_impl_opengl3.h"
#include "imgui_impl_opengl3_loader.h"

#include <cstdio>
#include <cstring>
#include <cstdint>
#include <cmath>
#include <string>
#include <thread>
#include <vector>
#include <algorithm>

namespace th {

namespace {

struct Editor {
  Scene scene;
  Camera cam;
  Renderer* rend = nullptr;
  RenderOpts opts;
  int presetIdx = 0;

  // UI state
  bool showObjs = true, showMat = true, showTerrain = true, showWater = true, showSky = true, showRender = true;
  bool playing = true;
  float renderScale = 0.5f;
  float flySpeed = 6.f;
  int rw = 640, rh = 360;
  std::vector<uint16_t> img565;
  std::vector<uint8_t> rgba;
  unsigned int glTex = 0;
  int texW = 0, texH = 0;
  std::vector<char> sel;        // multi-select mask over scene.objects
  char filePath[256] = "scene.thry";
  char exportPath[256] = "thryce_export.png";
  int exportW = 1920, exportH = 1080;
  int exportSS = 3;
  bool dirty = true;
  double lastRT = 0, lastDither = 0, fps = 0;
  bool lmbDown = false;
  float lmbX = 0, lmbY = 0, lmbMoved = 0;

  int selCount() const { int n = 0; for (char c : sel) n += c != 0; return n; }
  int firstSel() const { for (size_t i = 0; i < sel.size(); i++) if (sel[i]) return (int)i; return -1; }
};

Vec3 unpack(uint32_t c) {
  return {((c >> 16) & 255) / 255.f, ((c >> 8) & 255) / 255.f, (c & 255) / 255.f};
}
uint32_t pack(Vec3 v) {
  auto q = [](float f) { int i = (int)lroundf(clampf(f, 0.f, 1.f) * 255.f); return i; };
  return (uint32_t)((q(v.x) << 16) | (q(v.y) << 8) | q(v.z));
}

bool color3(const char* label, uint32_t& col) {
  float c[3];
  Vec3 v = unpack(col);
  c[0] = v.x; c[1] = v.y; c[2] = v.z;
  bool e = ImGui::ColorEdit3(label, c, ImGuiColorEditFlags_NoInputs);
  if (e) col = pack({c[0], c[1], c[2]});
  return e;
}

void setupTheme() {
  ImGui::StyleColorsDark();
  ImGuiStyle& st = ImGui::GetStyle();
  st.WindowRounding = 0.f;
  st.FrameRounding = 0.f;
  st.GrabRounding = 0.f;
  st.ScrollbarSize = 14.f;
  ImVec4* c = st.Colors;
  c[ImGuiCol_WindowBg] = ImVec4(0.10f, 0.12f, 0.18f, 0.94f);
  c[ImGuiCol_TitleBg] = ImVec4(0.16f, 0.20f, 0.32f, 1.f);
  c[ImGuiCol_TitleBgActive] = ImVec4(0.22f, 0.32f, 0.55f, 1.f);
  c[ImGuiCol_Button] = ImVec4(0.20f, 0.28f, 0.44f, 1.f);
  c[ImGuiCol_ButtonHovered] = ImVec4(0.30f, 0.45f, 0.70f, 1.f);
  c[ImGuiCol_ButtonActive] = ImVec4(0.45f, 0.65f, 0.95f, 1.f);
  c[ImGuiCol_SliderGrab] = ImVec4(0.45f, 0.70f, 1.f, 1.f);
  c[ImGuiCol_Header] = ImVec4(0.22f, 0.32f, 0.52f, 1.f);
  c[ImGuiCol_CheckMark] = ImVec4(0.55f, 0.85f, 1.f, 1.f);
  c[ImGuiCol_FrameBg] = ImVec4(0.08f, 0.10f, 0.16f, 1.f);
}

void materialPanel(Material& m) {
  const char* texItems[] = {"Solid", "Checker", "Stripes", "Marble", "Granite",
                            "Wood", "Cloud", "Lattice", "Sparkle", "Terrain Layers"};
  int tex = (int)m.tex;
  if (ImGui::Combo("Texture", &tex, texItems, TEX_COUNT)) m.tex = (TexType)tex;
  color3("Color A", m.colA);
  color3("Color B", m.colB);
  ImGui::DragFloat("Tex Scale", &m.texScale, 0.01f, 0.001f, 50.f, "%.3f");
  if (m.tex == TEX_MARBLE || m.tex == TEX_GRANITE || m.tex == TEX_WOOD) {
    ImGui::DragFloat("Turbulence", &m.turb, 0.01f, 0.f, 2.f, "%.2f");
    ImGui::SliderInt("Noise Oct", &m.oct, 1, 8);
  }
  ImGui::SeparatorText("Surface");
  ImGui::DragFloat("Diffuse", &m.diff, 0.01f, 0.f, 2.f);
  ImGui::DragFloat("Ambient", &m.amb, 0.01f, 0.f, 1.f);
  ImGui::DragFloat("Specular", &m.spec, 0.01f, 0.f, 3.f);
  ImGui::DragFloat("Spec Power", &m.specPow, 1.f, 2.f, 500.f, "%.0f");
  ImGui::DragFloat("Reflect", &m.refl, 0.01f, 0.f, 1.f);
  ImGui::DragFloat("Refract", &m.refr, 0.01f, 0.f, 1.f);
  if (m.refr > 0.001f) {
    ImGui::DragFloat("IOR", &m.ior, 0.01f, 1.01f, 3.f);
    color3("Filter", m.refrCol);
  }
  ImGui::DragFloat("Glow", &m.glow, 0.05f, 0.f, 5.f);
  ImGui::DragFloat("Bump", &m.bump, 0.01f, 0.f, 2.f);
  ImGui::DragFloat("Translucy", &m.translucy, 0.01f, 0.f, 1.f);
  ImGui::Checkbox("Cast Shadows", &m.shadow);
}

void addObject(Editor& ed, PrimType t, const char* name) {
  Object o;
  o.type = t;
  o.name = name;
  Vec3 d = ed.cam.dir();
  Vec3 p = ed.cam.pos + d * 8.f;
  float ground = terrainHeightAt(ed.scene, p.x, p.z);
  if (ed.scene.water.enabled) ground = std::max(ground, ed.scene.water.level);
  p.y = std::max(p.y, ground + 1.2f);
  if (t == PRIM_PLANE) { p = {ed.cam.pos.x, ground + 0.01f, ed.cam.pos.z}; o.scale = {4, 1, 4}; }
  o.m.colA = 0xC8C8C8; o.m.colB = 0x303030;
  ed.scene.addObject(o);
  ed.sel.assign(ed.scene.objects.size(), 0);
  ed.sel.back() = 1;
}

void objectsWindow(Editor& ed) {
  ImGui::SetNextWindowSize(ImVec2(320, 460), ImGuiCond_FirstUseEver);
  ImGui::Begin("Objects");
  if (ImGui::Button("Sphere")) addObject(ed, PRIM_SPHERE, "Sphere");
  ImGui::SameLine();
  if (ImGui::Button("Box")) addObject(ed, PRIM_BOX, "Box");
  ImGui::SameLine();
  if (ImGui::Button("Plane")) addObject(ed, PRIM_PLANE, "Ground");
  ImGui::Separator();
  ImGui::Text("Scene objects");
  ImGui::BeginChild("objlist", ImVec2(0, 180), true);
  ed.sel.resize(ed.scene.objects.size(), 0);
  for (size_t i = 0; i < ed.scene.objects.size(); i++) {
    char label[96];
    const Object& o = ed.scene.objects[i];
    const char* tn = o.type == PRIM_SPHERE ? "Sph" : (o.type == PRIM_BOX ? "Box" : "Gnd");
    snprintf(label, sizeof label, "%s  %s%s", tn, o.name.empty() ? "object" : o.name.c_str(),
             o.visible ? "" : " (hidden)");
    bool s = ed.sel[i] != 0;
    if (ImGui::Selectable(label, s, ImGuiSelectableFlags_AllowDoubleClick)) {
      ImGuiIO& io = ImGui::GetIO();
      bool ctrl = ImGui::IsKeyDown(ImGuiKey_LeftCtrl) || ImGui::IsKeyDown(ImGuiKey_RightCtrl) || io.KeyCtrl;
      if (!ctrl) std::fill(ed.sel.begin(), ed.sel.end(), (char)0);
      ed.sel[i] = ctrl && s ? 0 : 1;
    }
  }
  ImGui::EndChild();

  int nSel = ed.selCount();
  if (nSel >= 1 && ImGui::Button("Delete")) {
    for (int i = (int)ed.scene.objects.size() - 1; i >= 0; i--) {
      if (!ed.sel[i]) continue;
      ed.scene.objects.erase(ed.scene.objects.begin() + i);
      for (auto& c : ed.scene.csg) {
        if (c.a == i) c.a = -999;
        if (c.b == i) c.b = -999;
        if (c.a >= 0 && c.a > i) c.a--;
        if (c.b >= 0 && c.b > i) c.b--;
      }
    }
    auto& v = ed.scene.csg;
    v.erase(std::remove_if(v.begin(), v.end(),
                           [](const CSGItem& c) { return c.a == -999 || (c.b >= 0 && c.b == -999); }), v.end());
    ed.sel.clear();
  }
  if (nSel == 2) {
    int a = -1, b = -1;
    for (size_t i = 0; i < ed.sel.size(); i++) if (ed.sel[i]) { if (a < 0) a = (int)i; else b = (int)i; }
    ImGui::SameLine();
    if (ImGui::Button("A Union B")) { ed.scene.csg.push_back({a, b, CSG_UNION}); std::fill(ed.sel.begin(), ed.sel.end(), (char)0); }
    ImGui::SameLine();
    if (ImGui::Button("A - B")) { ed.scene.csg.push_back({a, b, CSG_SUB}); std::fill(ed.sel.begin(), ed.sel.end(), (char)0); }
    ImGui::SameLine();
    if (ImGui::Button("A Int B")) { ed.scene.csg.push_back({a, b, CSG_INTER}); std::fill(ed.sel.begin(), ed.sel.end(), (char)0); }
  }
  if (nSel == 1) {
    Object& o = ed.scene.objects[ed.firstSel()];
    ImGui::SeparatorText("Transform");
    float p[3] = {o.pos.x, o.pos.y, o.pos.z};
    if (ImGui::DragFloat3("Position", p, 0.1f)) o.pos = {p[0], p[1], p[2]};
    float r[3] = {o.rotDeg.x, o.rotDeg.y, o.rotDeg.z};
    if (ImGui::DragFloat3("Rotation", r, 0.5f)) o.rotDeg = {r[0], r[1], r[2]};
    float s[3] = {o.scale.x, o.scale.y, o.scale.z};
    if (ImGui::DragFloat3("Scale", s, 0.05f, 0.01f)) o.scale = {std::max(0.01f, s[0]), std::max(0.01f, s[1]), std::max(0.01f, s[2])};
    if (ImGui::Button("Drop to Terrain")) {
      o.pos.y = terrainHeightAt(ed.scene, o.pos.x, o.pos.z) + (o.type == PRIM_PLANE ? 0.02f : o.scale.y * 0.5f + 0.02f);
    }
    char nm[128] = {};
    snprintf(nm, sizeof nm, "%s", o.name.c_str());
    if (ImGui::InputText("Name", nm, sizeof nm)) o.name = nm;
    ImGui::Checkbox("Visible", &o.visible);
  }
  ImGui::End();
}

void materialWindow(Editor& ed) {
  ImGui::SetNextWindowSize(ImVec2(330, 470), ImGuiCond_FirstUseEver);
  ImGui::Begin("Material (selection)");
  int i = ed.firstSel();
  if (i < 0) ImGui::Text("(select an object)");
  else materialPanel(ed.scene.objects[i].m);
  ImGui::End();
}

void terrainWindow(Editor& ed) {
  ImGui::SetNextWindowSize(ImVec2(300, 330), ImGuiCond_FirstUseEver);
  ImGui::Begin("Terrain");
  TerrainParams& t = ed.scene.terrain;
  ImGui::Checkbox("Enabled", &t.enabled);
  ImGui::DragFloat("Seed", &t.seed, 0.1f, 0.f, 1000.f, "%.1f");
  ImGui::DragFloat("Height", &t.height, 0.1f, 0.1f, 50.f);
  ImGui::DragFloat("Frequency", &t.freq, 0.001f, 0.002f, 0.3f, "%.4f");
  ImGui::SliderInt("Octaves", &t.oct, 1, 8);
  ImGui::SliderFloat("Ridged", &t.ridged, 0.f, 1.f);
  ImGui::DragFloat("Exponent", &t.exponent, 0.05f, 0.2f, 4.f);
  ImGui::DragFloat("Offset", &t.offset, 0.05f, -20.f, 20.f);
  ImGui::SliderFloat("Domain Warp", &t.warp, 0.f, 1.f);
  ImGui::SliderFloat("Terraces", &t.terrace, 0.f, 1.f);
  ImGui::SliderFloat("Layer Colors", &t.colorMix, 0.f, 1.f);
  ImGui::SeparatorText("Surface colors (low / high)");
  color3("Low", t.m.colA);
  color3("High", t.m.colB);
  if (ImGui::Button("Raise water to shore")) ed.scene.water.level = terrainHeightAt(ed.scene, 0, 0) - 0.05f;
  ImGui::End();
}

void waterWindow(Editor& ed) {
  ImGui::SetNextWindowSize(ImVec2(300, 210), ImGuiCond_FirstUseEver);
  ImGui::Begin("Water");
  WaterParams& w = ed.scene.water;
  ImGui::Checkbox("Enabled", &w.enabled);
  ImGui::DragFloat("Level", &w.level, 0.05f, -30.f, 30.f);
  color3("Color", w.color);
  color3("Sky Reflect", w.skyReflect);
  ImGui::SliderFloat("Reflectivity", &w.refl, 0.f, 1.f);
  ImGui::SliderFloat("Ripples", &w.ripple, 0.f, 1.f);
  ImGui::DragFloat("Ripple Scale", &w.rippleScale, 0.01f, 0.02f, 5.f);
  ImGui::DragFloat("Flow", &w.flow, 0.01f, 0.f, 4.f);
  ImGui::SliderFloat("Turbidity", &w.turbidity, 0.f, 1.f);
  ImGui::End();
}

void skyWindow(Editor& ed) {
  ImGui::SetNextWindowSize(ImVec2(300, 350), ImGuiCond_FirstUseEver);
  ImGui::Begin("Sky & Atmosphere");
  SkyParams& s = ed.scene.sky;
  color3("Zenith", s.zenith);
  color3("Horizon", s.horizon);
  color3("Sun Color", s.sunCol);
  ImGui::DragFloat("Sun Azimuth", &s.sunAzimuth, 0.5f, 0.f, 360.f, "%.1f");
  ImGui::SliderFloat("Sun Elevation", &s.sunElevation, -10.f, 90.f);
  ImGui::DragFloat("Sun Intensity", &s.sunIntensity, 0.01f, 0.f, 4.f);
  ImGui::SliderFloat("Atmo Glow", &s.glow, 0.f, 1.5f);
  ImGui::SliderFloat("Haze", &s.haze, 0.f, 1.5f);
  color3("Ambient Color", s.ambientCol);
  ImGui::SliderFloat("Sky Ambient", &s.skyAmbient, 0.f, 1.5f);
  ImGui::SeparatorText("Volumetric Clouds");
  ImGui::Checkbox("Clouds", &s.clouds);
  ImGui::SliderFloat("Coverage", &s.cloudCover, 0.f, 1.f);
  ImGui::DragFloat("Altitude", &s.cloudAlt, 0.5f, 2.f, 120.f);
  ImGui::DragFloat("Thickness", &s.cloudThick, 0.5f, 1.f, 60.f);
  ImGui::DragFloat("Density", &s.cloudDensity, 0.05f, 0.1f, 4.f);
  ImGui::DragFloat("Scale", &s.cloudScale, 0.001f, 0.001f, 0.1f, "%.4f");
  ImGui::DragFloat("Drift", &s.cloudDrift, 0.01f, 0.f, 3.f);
  color3("Cloud Light", s.cloudLight);
  color3("Cloud Dark", s.cloudDark);
  ImGui::End();
}

void renderWindow(Editor& ed) {
  ImGui::SetNextWindowSize(ImVec2(300, 260), ImGuiCond_FirstUseEver);
  ImGui::Begin("Render & Performance");
  ImGui::SliderFloat("Resolution Scale", &ed.renderScale, 0.25f, 1.f, "%.2f");
  const char* ssItems[] = {"1x (no AA)", "2x2", "3x3", "4x4"};
  int ss = ed.opts.ssaa;
  if (ImGui::Combo("Supersample", &ss, ssItems, 4)) ed.opts.ssaa = ss;
  ImGui::DragFloat("Exposure", &ed.opts.exposure, 0.01f, 0.2f, 3.f);
  ImGui::Checkbox("Clouds (volumetric)", &ed.opts.clouds);
  ImGui::DragFloat("Fly Speed", &ed.flySpeed, 0.5f, 0.5f, 100.f);
  ImGui::SeparatorText("Performance");
  ImGui::Text("%.1f fps", ed.fps);
  ImGui::Text("RT %.1f ms   Dither %.1f ms", ed.lastRT, ed.lastDither);
  ImGui::Text("Buffer %dx%d  Threads %d", ed.rw, ed.rh, (int)std::thread::hardware_concurrency());
  ImGui::SeparatorText("Export PNG");
  ImGui::InputText("Path", ed.exportPath, sizeof ed.exportPath);
  ImGui::DragInt2("Size", &ed.exportW, 10, 64, 7680);
  ImGui::Combo("Samples", &ed.exportSS, ssItems, 4);
  if (ImGui::Button("Export!")) {
    RenderOpts eo = ed.opts;
    eo.width = std::max(16, ed.exportW);
    eo.height = std::max(16, ed.exportH);
    eo.ssaa = ed.exportSS;
    std::vector<uint16_t> out;
    ed.rend->renderFrame(ed.cam, eo, out);
    if (!writePng565(out.data(), eo.width, eo.height, ed.exportPath))
      ImGui::Text("(write failed)");
  }
  ImGui::End();
}

void updateCamera(Editor& ed, GLFWwindow* win, double dt) {
  ImGuiIO& io = ImGui::GetIO();
  bool overViewport = !io.WantCaptureMouse;
  if (overViewport && ImGui::IsMouseDown(ImGuiMouseButton_Right)) {
    ed.cam.yaw += io.MouseDelta.x * 0.0032f;
    ed.cam.pitch = clampf(ed.cam.pitch - io.MouseDelta.y * 0.0032f, -1.55f, 1.55f);
  }
  float sp = ed.flySpeed * (float)dt * (glfwGetKey(win, GLFW_KEY_LEFT_SHIFT) == GLFW_PRESS ? 4.f : 1.f);
  Vec3 f = ed.cam.dir();
  Vec3 r = normalize(cross(f, {0, 1, 0}));
  if (glfwGetKey(win, GLFW_KEY_W) == GLFW_PRESS) ed.cam.pos += f * sp;
  if (glfwGetKey(win, GLFW_KEY_S) == GLFW_PRESS) ed.cam.pos -= f * sp;
  if (glfwGetKey(win, GLFW_KEY_A) == GLFW_PRESS) ed.cam.pos -= r * sp;
  if (glfwGetKey(win, GLFW_KEY_D) == GLFW_PRESS) ed.cam.pos += r * sp;
  if (glfwGetKey(win, GLFW_KEY_E) == GLFW_PRESS) ed.cam.pos.y += sp;
  if (glfwGetKey(win, GLFW_KEY_Q) == GLFW_PRESS) ed.cam.pos.y -= sp;
  if (overViewport && io.MouseWheel != 0) ed.cam.pos += f * (io.MouseWheel * sp * 1.5f);

  // click-to-select
  if (overViewport && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
    ed.lmbDown = true; ed.lmbX = io.MousePos.x; ed.lmbY = io.MousePos.y; ed.lmbMoved = 0;
  }
  if (ed.lmbDown && ImGui::IsMouseDown(ImGuiMouseButton_Left))
    ed.lmbMoved = std::max(ed.lmbMoved, std::fabs(io.MousePos.x - ed.lmbX) + std::fabs(io.MousePos.y - ed.lmbY));
  if (ed.lmbDown && ImGui::IsMouseReleased(ImGuiMouseButton_Left)) {
    ed.lmbDown = false;
    if (ed.lmbMoved < 5.f && overViewport) {
      ImVec2 mp = io.MousePos;
      int px = (int)(mp.x / std::max(1, (int)io.DisplaySize.x) * ed.rw);
      int py = (int)(mp.y / std::max(1, (int)io.DisplaySize.y) * ed.rh);
      PickResult pr = ed.rend->pick(ed.cam, ed.rw, ed.rh, px, py);
      ed.sel.assign(ed.scene.objects.size(), 0);
      if (pr.objIdx >= 0 && pr.objIdx < (int)ed.sel.size()) ed.sel[pr.objIdx] = 1;
    }
  }
}

void drawMenuBar(Editor& ed) {
  if (ImGui::BeginMainMenuBar()) {
    if (ImGui::BeginMenu("File")) {
      if (ImGui::MenuItem("New Scene")) { ed.scene.clear(); ed.sel.clear(); }
      ImGui::Separator();
      if (ImGui::MenuItem("Quit")) glfwSetWindowShouldClose(glfwGetCurrentContext(), 1);
      ImGui::EndMenu();
    }
    if (ImGui::BeginMenu("Presets")) {
      for (int i = 0; i < presetCount(); i++) {
        char lbl[64];
        snprintf(lbl, sizeof lbl, "%d - %s", i, presetName(i));
        if (ImGui::MenuItem(lbl)) {
          loadPreset(ed.scene, i);
          presetCamera(i, ed.cam);
          ed.presetIdx = i;
          ed.sel.clear();
        }
      }
      ImGui::EndMenu();
    }
    if (ImGui::BeginMenu("View")) {
      ImGui::MenuItem("Objects", nullptr, &ed.showObjs);
      ImGui::MenuItem("Material", nullptr, &ed.showMat);
      ImGui::MenuItem("Terrain", nullptr, &ed.showTerrain);
      ImGui::MenuItem("Water", nullptr, &ed.showWater);
      ImGui::MenuItem("Sky", nullptr, &ed.showSky);
      ImGui::MenuItem("Render", nullptr, &ed.showRender);
      ImGui::EndMenu();
    }
    ImGui::Text("  Thryce - press RMB+drag look | WASD/QE fly | wheel dolly | LMB pick");
    ImGui::EndMainMenuBar();
  }
}

} // namespace

int runGUI(int argc, char** argv) {
  std::string glshot; // internal smoke test: render one UI frame offscreen, dump PNG, exit
  for (int i = 1; i < argc; i++)
    if (std::string(argv[i]) == "--glshot" && i + 1 < argc) glshot = argv[++i];
  if (!glfwInit()) { fprintf(stderr, "glfw init failed (headless box? use --headless)\n"); return 1; }
  if (!glshot.empty()) glfwWindowHint(GLFW_VISIBLE, GLFW_FALSE);
  glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 3);
  glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 3);
  glfwWindowHint(GLFW_OPENGL_PROFILE, GLFW_OPENGL_CORE_PROFILE);
  GLFWwindow* win = glfwCreateWindow(1440, 900, "Thryce", nullptr, nullptr);
  if (!win) { fprintf(stderr, "window creation failed (headless box? use --headless)\n"); glfwTerminate(); return 1; }
  if (glshot.empty()) {
    glfwMaximizeWindow(win); // WM-less X servers still honour this
    glfwFocusWindow(win);
  }
  glfwMakeContextCurrent(win);
  glfwSwapInterval(1);

  Editor ed;
  Noise::init(1337u);
  loadPreset(ed.scene, 0);
  presetCamera(0, ed.cam);
  ed.rend = new Renderer(ed.scene);
  ed.opts.threads = 0;

  ImGui::CreateContext();
  ImGuiIO& io = ImGui::GetIO();
  if (!glshot.empty()) io.IniFilename = nullptr;  // smoke test must not touch/pollute layout
  io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
  setupTheme();
  ImGui_ImplGlfw_InitForOpenGL(win, true);
  ImGui_ImplOpenGL3_Init("#version 330");

  double prev = glfwGetTime();
  int shotFrame = 0;
  while (!glfwWindowShouldClose(win)) {
    glfwPollEvents();
    double now = glfwGetTime();
    double dt = std::min(0.1, now - prev);
    prev = now;
    ed.fps = ed.fps * 0.9 + (dt > 0 ? 1.0 / dt : 0) * 0.1;
    if (ed.playing) ed.scene.time += (float)dt;

    updateCamera(ed, win, dt);

    // size render buffer to viewport * scale
    int ww = (int)io.DisplaySize.x, wh = (int)io.DisplaySize.y;
    int rw = std::max(160, (int)(ww * ed.renderScale));
    int rh = std::max(90, (int)(wh * ed.renderScale));
    if (rw != ed.rw || rh != ed.rh) { ed.rw = rw; ed.rh = rh; ed.dirty = true; }

    ed.opts.width = rw; ed.opts.height = rh;
    ed.rend->renderFrame(ed.cam, ed.opts, ed.img565);
    ed.lastRT = ed.rend->lastRTms;
    ed.lastDither = ed.rend->lastDitherMs;

    // RGB565 -> RGBA8 for presentation (keeps exact 565 levels)
    ed.rgba.resize((size_t)rw * rh * 4);
    for (size_t i = 0; i < (size_t)rw * rh; i++) {
      uint16_t v = ed.img565[i];
      uint32_t r5 = (v >> 11) & 31, g6 = (v >> 5) & 63, b5 = v & 31;
      ed.rgba[i * 4] = (uint8_t)((r5 << 3) | (r5 >> 2));
      ed.rgba[i * 4 + 1] = (uint8_t)((g6 << 2) | (g6 >> 4));
      ed.rgba[i * 4 + 2] = (uint8_t)((b5 << 3) | (b5 >> 2));
      ed.rgba[i * 4 + 3] = 255;
    }
    if (ed.glTex == 0) glGenTextures(1, &ed.glTex);
    glBindTexture(GL_TEXTURE_2D, ed.glTex);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, rw, rh, 0, GL_RGBA, GL_UNSIGNED_BYTE, ed.rgba.data());
    ed.texW = rw; ed.texH = rh;

    ImGui_ImplOpenGL3_NewFrame();
    ImGui_ImplGlfw_NewFrame();
    ImGui::NewFrame();

    // viewport background
    ImGui::GetBackgroundDrawList()->AddImage((ImTextureID)(intptr_t)ed.glTex, ImVec2(0, 0),
                                             ImVec2(io.DisplaySize.x, io.DisplaySize.y));

    drawMenuBar(ed);

    static bool positioned = false;
    if (!positioned) {
      positioned = true;
      ImGui::SetNextWindowPos(ImVec2(10, 40), ImGuiCond_FirstUseEver);
      ImGui::SetNextWindowBgAlpha(0.92f);
    }
    // do not create windows until the viewport has a real size (first frame reports 0)
    if (ww >= 400 && wh >= 300) {
    if (ed.showObjs) objectsWindow(ed);
    if (ed.showMat) { ImGui::SetNextWindowPos(ImVec2(10, 510), ImGuiCond_FirstUseEver); materialWindow(ed); }
    if (ed.showTerrain) { ImGui::SetNextWindowPos(ImVec2(ww - 330, 40), ImGuiCond_FirstUseEver); terrainWindow(ed); }
    if (ed.showWater) { ImGui::SetNextWindowPos(ImVec2(ww - 330, 400), ImGuiCond_FirstUseEver); waterWindow(ed); }
    if (ed.showSky) { ImGui::SetNextWindowPos(ImVec2(ww - 670, 40), ImGuiCond_FirstUseEver); skyWindow(ed); }
    if (ed.showRender) { ImGui::SetNextWindowPos(ImVec2(ww - 670, 410), ImGuiCond_FirstUseEver); renderWindow(ed); }

    // scene file panel
    ImGui::SetNextWindowPos(ImVec2(ww - 360, wh - 170), ImGuiCond_FirstUseEver);
    ImGui::SetNextWindowSize(ImVec2(350, 110), ImGuiCond_FirstUseEver);
    ImGui::Begin("Scene File");
    ImGui::InputText("Path", ed.filePath, sizeof ed.filePath);
    if (ImGui::Button("Save")) { ed.scene.cam = ed.cam; saveScene(ed.scene, ed.filePath); }
    ImGui::SameLine();
    if (ImGui::Button("Load")) {
      if (loadScene(ed.scene, ed.filePath)) { ed.sel.clear(); ed.cam = ed.scene.cam; }
    }
    ImGui::SameLine();
    if (ImGui::Button("Animate")) ed.playing = !ed.playing;
    ImGui::SameLine();
    ImGui::Text("t=%.1fs", ed.scene.time);
    ImGui::End();
    } // panels gate

    ImGui::Render();
    int fbw, fbh;
    glfwGetFramebufferSize(win, &fbw, &fbh);
    glViewport(0, 0, fbw, fbh);
    glClearColor(0.f, 0.f, 0.f, 1.f);
    glClear(GL_COLOR_BUFFER_BIT);
    ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
    glfwSwapBuffers(win);

    if (!glshot.empty() && ++shotFrame >= 3) {
      int fbw2, fbh2;
      glfwGetFramebufferSize(win, &fbw2, &fbh2);
      std::vector<uint8_t> px((size_t)fbw2 * fbh2 * 4);
      glPixelStorei(GL_PACK_ALIGNMENT, 1);
      glReadPixels(0, 0, fbw2, fbh2, GL_RGBA, GL_UNSIGNED_BYTE, px.data());
      std::vector<uint8_t> flip((size_t)fbw2 * fbh2 * 4);
      for (int y = 0; y < fbh2; y++)
        memcpy(&flip[(size_t)y * fbw2 * 4], &px[(size_t)(fbh2 - 1 - y) * fbw2 * 4], (size_t)fbw2 * 4);
      if (writePngRGBA8(flip.data(), fbw2, fbh2, glshot))
        fprintf(stderr, "glshot: wrote %s (%dx%d)\n", glshot.c_str(), fbw2, fbh2);
      else
        fprintf(stderr, "glshot: FAILED to write %s\n", glshot.c_str());
      glfwSetWindowShouldClose(win, 1);
    }
  }

  ImGui_ImplOpenGL3_Shutdown();
  ImGui_ImplGlfw_Shutdown();
  ImGui::DestroyContext();
  delete ed.rend;
  glfwDestroyWindow(win);
  glfwTerminate();
  return 0;
}

} // namespace th
