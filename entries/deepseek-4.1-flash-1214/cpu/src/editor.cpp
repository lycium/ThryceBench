// Dear ImGui + GLFW + OpenGL2 front-end. OpenGL is used strictly to present
// the finished RGB565 framebuffer and the UI; all rendering happens on the CPU.
#include "editor.h"
#include <GLFW/glfw3.h>
#include <imgui.h>
#include <imgui_impl_glfw.h>
#include <imgui_impl_opengl2.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <utility>
#include <vector>
#include "png.h"
#include "render.h"

#ifndef GL_UNSIGNED_SHORT_5_6_5
#define GL_UNSIGNED_SHORT_5_6_5 0x8363
#endif
#ifndef GL_CLAMP_TO_EDGE
#define GL_CLAMP_TO_EDGE 0x812F
#endif

namespace {

bool colorEdit(const char* label, Vec3& v) {
  float c[3] = {v.x, v.y, v.z};
  if (ImGui::ColorEdit3(label, c, ImGuiColorEditFlags_Float | ImGuiColorEditFlags_NoInputs)) {
    v = Vec3(c[0], c[1], c[2]);
    return true;
  }
  return false;
}

bool dragVec3(const char* label, Vec3& v, float speed) {
  float c[3] = {v.x, v.y, v.z};
  if (ImGui::DragFloat3(label, c, speed, 0.0f, 0.0f, "%.2f")) {
    v = Vec3(c[0], c[1], c[2]);
    return true;
  }
  return false;
}

const char* kTexNames[] = {"Solid", "Checker", "Marble", "Granite", "Wood", "Clouds",
                           "Crystal", "Lattice", "Sparkle", "Stripes", "Lava"};
const char* kPrimNames[] = {"Sphere", "Box", "Cylinder", "Cone"};
const char* kOpNames[] = {"Union", "Subtract", "Intersect"};

struct EditorState {
  Scene scene;
  Renderer renderer;
  bool dirty = true;
  bool animate = false;
  float time = 0.0f;
  float resScale = 0.65f;
  int selected = 0;
  int preset = 0;
  char loadPath[256] = "scene.thry";
  char savePath[256] = "scene.thry";
  char status[160] = "Ready";
  float fps = 0.0f;
  unsigned long long frameCounter = 0;
  bool orbiting = false;
  int lastW = 0, lastH = 0;

  explicit EditorState(Scene s, float rs) : scene(std::move(s)), renderer(0), resScale(rs) {
    updateScene(scene);
    renderer.prepare(scene);
  }

  void setStatus(const char* msg) { std::snprintf(status, sizeof status, "%s", msg); }

  void rebuild() {
    updateScene(scene);
    renderer.prepare(scene);
  }

  void cameraBasis(Vec3& fwd, Vec3& right, Vec3& up) const {
    fwd = normalize(scene.cam.target - scene.cam.pos);
    Vec3 cr = cross(fwd, Vec3(0, 1, 0));
    right = length(cr) > 1e-5f ? normalize(cr) : Vec3(1, 0, 0);
    up = cross(right, fwd);
  }

  void moveCamera(float dt) {
    Vec3 fwd, right, up;
    cameraBasis(fwd, right, up);
    float speed = 14.0f * dt;
    if (ImGui::GetIO().KeyShift) speed *= 3.0f;
    Vec3 delta(0, 0, 0);
    if (ImGui::IsKeyDown(ImGuiKey_W)) delta += fwd;
    if (ImGui::IsKeyDown(ImGuiKey_S)) delta -= fwd;
    if (ImGui::IsKeyDown(ImGuiKey_D)) delta += right;
    if (ImGui::IsKeyDown(ImGuiKey_A)) delta -= right;
    if (ImGui::IsKeyDown(ImGuiKey_E)) delta.y += 1.0f;
    if (ImGui::IsKeyDown(ImGuiKey_Q)) delta.y -= 1.0f;
    if (length(delta) > 0.001f) {
      delta = normalize(delta) * speed;
      scene.cam.pos += delta;
      scene.cam.target += delta;
      dirty = true;
    }
  }

  void lookCamera() {
    ImVec2 md = ImGui::GetIO().MouseDelta;
    if (std::fabs(md.x) + std::fabs(md.y) < 0.001f) return;
    Vec3 dir = normalize(scene.cam.target - scene.cam.pos);
    float yaw = std::atan2(dir.x, dir.z);
    float pitch = std::asin(clampf(dir.y, -1.0f, 1.0f));
    yaw -= md.x * 0.004f;
    pitch = clampf(pitch - md.y * 0.0035f, -1.45f, 1.45f);
    Vec3 nd(std::sin(yaw) * std::cos(pitch), std::sin(pitch), std::cos(yaw) * std::cos(pitch));
    scene.cam.target = scene.cam.pos + nd * std::max(1.0f, length(scene.cam.target - scene.cam.pos));
    dirty = true;
  }

  void pickAt(float mx, float my, int winW, int winH) {
    if (!scene.terrain.enabled && scene.objects.empty()) return;
    if (winW < 1 || winH < 1) return;
    Vec3 fwd, right, up;
    cameraBasis(fwd, right, up);
    float aspect = float(winW) / float(winH);
    float tanHalf = std::tan(clampf(scene.cam.fov, 5.0f, 150.0f) * 0.5f * 3.14159265358979323846f / 180.0f);
    float u = (mx / float(winW) * 2.0f - 1.0f) * aspect * tanHalf;
    float v = (1.0f - my / float(winH) * 2.0f) * tanHalf;
    Vec3 dir = normalize(fwd + right * u + up * v);
    float t = 0.0f;
    int hit = renderer.pick(scene, scene.cam.pos, dir, t);
    if (hit >= 0) selected = hit;
  }

  void addObject(int type) {
    Vec3 fwd, right, up;
    cameraBasis(fwd, right, up);
    Vec3 pos = scene.cam.pos + fwd * 10.0f;
    pos.y = std::max(pos.y, 2.0f);
    Group grp;
    grp.op = 0;
    scene.groups.push_back(grp);
    Object ob;
    switch (type) {
      case 0: ob.name = "sphere"; ob.type = PrimType::Sphere; ob.xf.scale = Vec3(1.8f); break;
      case 1: ob.name = "box"; ob.type = PrimType::Box; ob.xf.scale = Vec3(1.6f); break;
      case 2: ob.name = "cylinder"; ob.type = PrimType::Cylinder; ob.xf.scale = Vec3(1.3f, 2.2f, 1.3f); break;
      default: ob.name = "cone"; ob.type = PrimType::Cone; ob.xf.scale = Vec3(1.6f, 2.6f, 1.6f); break;
    }
    ob.xf.pos = pos;
    ob.xf.update();
    ob.group = int(scene.groups.size()) - 1;
    ob.mat = Material();
    ob.mat.colA = Vec3(0.82f, 0.72f, 0.55f);
    ob.mat.colB = Vec3(0.22f, 0.28f, 0.36f);
    ob.mat.tex = int(TexType::Checker);
    ob.mat.texScale = 2.0f;
    ob.mat.specular = 0.5f;
    ob.mat.shininess = 48.0f;
    ob.mat.reflect = 0.15f;
    scene.objects.push_back(ob);
    selected = int(scene.objects.size()) - 1;
    rebuild();
    dirty = true;
    setStatus("Added primitive");
  }

  void deleteSelected() {
    if (selected < 0 || selected >= int(scene.objects.size())) return;
    scene.objects.erase(scene.objects.begin() + selected);
    if (selected >= int(scene.objects.size())) selected = int(scene.objects.size()) - 1;
    rebuild();
    dirty = true;
    setStatus("Deleted object");
  }

  void loadPreset(int idx) {
    preset = ((idx % kPresetCount) + kPresetCount) % kPresetCount;
    scene = makePreset(preset);
    selected = scene.objects.empty() ? -1 : 0;
    rebuild();
    dirty = true;
    std::snprintf(status, sizeof status, "Loaded preset %d: %s", preset, presetName(preset));
  }
};

void drawScenePanel(EditorState& st, bool& changed, bool& rebuildNeeded) {
  if (!ImGui::Begin("Scene")) { ImGui::End(); return; }
  ImGui::TextUnformatted("Objects");
  ImGui::BeginChild("objlist", ImVec2(0, 120), true);
  for (int i = 0; i < int(st.scene.objects.size()); ++i) {
    const Object& ob = st.scene.objects[i];
    char label[128];
    std::snprintf(label, sizeof label, "%d: %s [%s] g%d", i, ob.name.c_str(),
                  kPrimNames[std::clamp(int(ob.type), 0, 3)], ob.group);
    if (ImGui::Selectable(label, st.selected == i)) st.selected = i;
  }
  ImGui::EndChild();
  if (ImGui::Button("+Sphere")) st.addObject(0);
  ImGui::SameLine();
  if (ImGui::Button("+Box")) st.addObject(1);
  ImGui::SameLine();
  if (ImGui::Button("+Cyl")) st.addObject(2);
  ImGui::SameLine();
  if (ImGui::Button("+Cone")) st.addObject(3);
  if (st.selected >= 0 && st.selected < int(st.scene.objects.size())) {
    Object& ob = st.scene.objects[st.selected];
    ImGui::Separator();
    char nameBuf[64];
    std::snprintf(nameBuf, sizeof nameBuf, "%s", ob.name.c_str());
    if (ImGui::InputText("Name", nameBuf, sizeof nameBuf)) {
      ob.name = nameBuf;
      changed = true;
    }
    int ty = int(ob.type);
    if (ImGui::Combo("Primitive", &ty, kPrimNames, 4)) {
      ob.type = PrimType(ty);
      changed = true;
    }
    if (dragVec3("Position", ob.xf.pos, 0.05f)) { ob.xf.update(); changed = true; }
    if (dragVec3("Rotation", ob.xf.rot, 0.5f)) { ob.xf.update(); changed = true; }
    if (dragVec3("Scale", ob.xf.scale, 0.03f)) { ob.xf.update(); changed = true; }
    if (ImGui::Button("Drop to terrain")) {
      if (st.scene.terrain.enabled) {
        float r = std::max(std::fabs(ob.xf.scale.x), std::fabs(ob.xf.scale.z));
        ob.xf.pos.y = st.renderer.heightAt(ob.xf.pos.x, ob.xf.pos.z) + std::fabs(ob.xf.scale.y) * (ob.type == PrimType::Cone ? 1.0f : 0.8f) + r * 0.05f;
        ob.xf.update();
        changed = true;
      }
    }
    ImGui::SameLine();
    bool wantDelete = ImGui::Button("Delete");
    if (!wantDelete) {
    if (ob.group >= 0 && ob.group < int(st.scene.groups.size())) {
      int op = st.scene.groups[ob.group].op;
      if (ImGui::Combo("CSG group op", &op, kOpNames, 3)) {
        st.scene.groups[ob.group].op = op;
        changed = true;
      }
    }
    ImGui::Separator();
    ImGui::TextUnformatted("Material");
    Material& m = ob.mat;
    changed |= colorEdit("Color A", m.colA);
    changed |= colorEdit("Color B", m.colB);
    changed |= ImGui::Combo("Texture", &m.tex, kTexNames, int(sizeof(kTexNames) / sizeof(kTexNames[0])));
    changed |= ImGui::SliderFloat("Tex scale", &m.texScale, 0.2f, 12.0f, "%.2f");
    changed |= ImGui::SliderFloat("Diffuse", &m.diffuse, 0.0f, 2.0f);
    changed |= ImGui::SliderFloat("Ambient", &m.ambient, 0.0f, 2.0f);
    changed |= ImGui::SliderFloat("Specular", &m.specular, 0.0f, 2.0f);
    changed |= ImGui::SliderFloat("Shininess", &m.shininess, 1.0f, 256.0f);
    changed |= ImGui::SliderFloat("Reflect", &m.reflect, 0.0f, 1.0f);
    changed |= ImGui::SliderFloat("Refract", &m.refract, 0.0f, 1.0f);
    changed |= ImGui::SliderFloat("IOR", &m.ior, 1.0f, 2.5f);
    changed |= ImGui::SliderFloat("Glow", &m.glow, 0.0f, 3.0f);
    changed |= ImGui::SliderFloat("Bump", &m.bump, 0.0f, 1.5f);
    changed |= ImGui::SliderFloat("Translucency", &m.translucency, 0.0f, 1.0f);
    } else {
      st.deleteSelected();
      changed = true;
    }
  }
  rebuildNeeded = changed;
  ImGui::End();
}

void drawWorldPanel(EditorState& st, bool& changed, bool& rebuildNeeded) {
  if (!ImGui::Begin("World")) { ImGui::End(); return; }
  Scene& sc = st.scene;
  if (ImGui::CollapsingHeader("Terrain", ImGuiTreeNodeFlags_DefaultOpen)) {
    Terrain& t = sc.terrain;
    changed |= ImGui::Checkbox("Enabled##terrain", &t.enabled);
    changed |= ImGui::DragInt("Seed", &t.seed, 0.5f, 0, 9999);
    changed |= ImGui::SliderFloat("Size", &t.size, 60.0f, 400.0f);
    changed |= ImGui::SliderFloat("Height", &t.height, 2.0f, 80.0f);
    changed |= ImGui::SliderFloat("Frequency", &t.freq, 0.002f, 0.04f, "%.4f");
    changed |= ImGui::SliderInt("Octaves", &t.octaves, 1, 8);
    changed |= ImGui::SliderFloat("Lacunarity", &t.lacunarity, 1.5f, 3.0f);
    changed |= ImGui::SliderFloat("Gain", &t.gain, 0.25f, 0.75f);
    changed |= ImGui::SliderFloat("Offset", &t.offset, 0.1f, 0.95f);
    changed |= ImGui::SliderFloat("Ridged", &t.ridged, 0.0f, 1.0f);
    changed |= ImGui::SliderFloat("Warp", &t.warp, 0.0f, 1.5f);
    changed |= ImGui::SliderFloat("Terrace", &t.terrace, 0.0f, 1.0f);
    changed |= ImGui::SliderInt("Terrace steps", &t.terraceSteps, 2, 24);
    changed |= ImGui::SliderFloat("Island", &t.island, 0.0f, 1.0f);
    changed |= ImGui::SliderFloat("Island start", &t.islandStart, 0.0f, 0.9f);
    changed |= ImGui::SliderFloat("Island end", &t.islandEnd, 0.2f, 1.2f);
    changed |= ImGui::SliderFloat("Lake radius", &t.lakeRadius, 0.0f, 80.0f);
    changed |= ImGui::SliderFloat("Lake depth", &t.lakeDepth, 0.0f, 1.5f);
    changed |= ImGui::SliderFloat("Lake X", &t.lakeX, -80.0f, 80.0f);
    changed |= ImGui::SliderFloat("Lake Z", &t.lakeZ, -80.0f, 80.0f);
    changed |= ImGui::SliderFloat("Texture scale", &t.texScale, 0.01f, 0.5f);
    changed |= colorEdit("Shore color", t.colLow);
    changed |= colorEdit("Mid color", t.colMid);
    changed |= colorEdit("Peak color", t.colHigh);
    changed |= colorEdit("Rock color", t.colRock);
    changed |= ImGui::SliderFloat("Shore line", &t.grassLine, 0.0f, 0.5f, "%.3f");
    changed |= ImGui::SliderFloat("Snow line", &t.snowLine, 0.0f, 1.0f, "%.3f");
    changed |= ImGui::SliderFloat("Rock slope", &t.rockSlope, 0.05f, 1.0f);
  }
  if (ImGui::CollapsingHeader("Sky & Clouds", ImGuiTreeNodeFlags_DefaultOpen)) {
    Sky& k = sc.sky;
    changed |= colorEdit("Zenith", k.zenith);
    changed |= colorEdit("Horizon", k.horizon);
    changed |= colorEdit("Sun color", k.sunColor);
    changed |= ImGui::SliderFloat("Sun elevation", &k.sunElev, -15.0f, 90.0f);
    changed |= ImGui::SliderFloat("Sun azimuth", &k.sunAzim, -180.0f, 180.0f);
    changed |= ImGui::SliderFloat("Sun size", &k.sunSize, 0.2f, 10.0f);
    changed |= ImGui::SliderFloat("Sun glow", &k.sunGlow, 0.0f, 2.0f);
    changed |= ImGui::SliderFloat("Haze", &k.haze, 0.0f, 0.03f, "%.4f");
    changed |= ImGui::SliderFloat("Ambient", &k.ambient, 0.0f, 1.5f);
    changed |= ImGui::SliderFloat("Cloud cover", &k.cloudCoverage, 0.0f, 1.0f);
    changed |= ImGui::SliderFloat("Cloud scale", &k.cloudScale, 0.3f, 3.0f);
    changed |= ImGui::SliderFloat("Cloud density", &k.cloudDensity, 0.0f, 2.0f);
    changed |= ImGui::SliderFloat("Cloud thickness", &k.cloudThickness, 0.0f, 1.0f);
    changed |= ImGui::SliderFloat("Cloud speed", &k.cloudSpeed, 0.0f, 0.2f, "%.3f");
    changed |= colorEdit("Cloud lit", k.cloudLit);
    changed |= colorEdit("Cloud shade", k.cloudShade);
    changed |= ImGui::SliderFloat("Stars", &k.stars, 0.0f, 1.0f);
  }
  if (ImGui::CollapsingHeader("Water", ImGuiTreeNodeFlags_DefaultOpen)) {
    Water& w = sc.water;
    changed |= ImGui::Checkbox("Enabled##water", &w.enabled);
    changed |= ImGui::SliderFloat("Level", &w.level, -30.0f, 60.0f);
    changed |= colorEdit("Water color", w.color);
    changed |= ImGui::SliderFloat("Reflectivity", &w.reflect, 0.0f, 1.0f);
    changed |= ImGui::SliderFloat("Ripple amp", &w.rippleAmp, 0.0f, 1.5f);
    changed |= ImGui::SliderFloat("Ripple scale", &w.rippleScale, 0.05f, 3.0f);
    changed |= ImGui::SliderFloat("Ripple speed", &w.rippleSpeed, 0.0f, 4.0f);
    changed |= ImGui::SliderFloat("Turbidity", &w.turbidity, 0.0f, 2.0f);
    changed |= ImGui::SliderFloat("Water specular", &w.specular, 0.0f, 3.0f);
    changed |= ImGui::SliderFloat("Glow (lava)", &w.glow, 0.0f, 3.0f);
  }
  if (ImGui::CollapsingHeader("Camera & Render", ImGuiTreeNodeFlags_DefaultOpen)) {
    changed |= dragVec3("Camera pos", sc.cam.pos, 0.1f);
    changed |= dragVec3("Camera target", sc.cam.target, 0.1f);
    changed |= ImGui::SliderFloat("FOV", &sc.cam.fov, 10.0f, 120.0f);
    changed |= ImGui::SliderFloat("Exposure", &sc.exposure, 0.2f, 3.0f);
    int ss = std::clamp(sc.ssaa, 1, 4);
    if (ImGui::SliderInt("Supersample", &ss, 1, 4)) {
      sc.ssaa = ss;
      changed = true;
    }
    changed |= ImGui::SliderInt("Max bounces", &sc.maxDepth, 1, 10);
  }
  rebuildNeeded = changed;
  ImGui::End();
}

}  // namespace

int runEditor(Scene scene, float resScale) {
  if (!glfwInit()) {
    std::fprintf(stderr, "Cannot open a display; use --headless for rendering.\n");
    return 1;
  }
  GLFWwindow* window = glfwCreateWindow(1440, 900, "Thryce - Bryce-style procedural ray tracer (CPU)", nullptr, nullptr);
  if (!window) {
    std::fprintf(stderr, "Cannot create an OpenGL window; use --headless for rendering.\n");
    glfwTerminate();
    return 1;
  }
  glfwMakeContextCurrent(window);
  glfwSwapInterval(1);
  ImGui::CreateContext();
  ImGui::GetIO().IniFilename = nullptr;
  ImGui::StyleColorsDark();
  ImGui::GetStyle().WindowRounding = 5.0f;
  ImGui_ImplGlfw_InitForOpenGL(window, true);
  ImGui_ImplOpenGL2_Init();

  EditorState st(std::move(scene), resScale);
  if (!st.scene.objects.empty()) st.selected = 0;
  GLuint tex = 0;
  glGenTextures(1, &tex);
  glBindTexture(GL_TEXTURE_2D, tex);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
  double lastFrame = glfwGetTime();

  while (!glfwWindowShouldClose(window)) {
    if (st.animate || st.dirty) glfwPollEvents();
    else glfwWaitEventsTimeout(0.05);

    ImGui_ImplOpenGL2_NewFrame();
    ImGui_ImplGlfw_NewFrame();
    ImGui::NewFrame();
    ImGuiIO& io = ImGui::GetIO();
    double nowT = glfwGetTime();
    float dt = float(std::min(0.1, nowT - lastFrame));
    lastFrame = nowT;

    int winW = 0, winH = 0, fbW = 0, fbH = 0;
    glfwGetWindowSize(window, &winW, &winH);
    glfwGetFramebufferSize(window, &fbW, &fbH);

    // Menu bar
    if (ImGui::BeginMainMenuBar()) {
      if (ImGui::BeginMenu("File")) {
        ImGui::InputText("Scene file", st.savePath, sizeof st.savePath);
        if (ImGui::MenuItem("Save scene")) {
          if (saveScene(st.scene, st.savePath)) st.setStatus("Scene saved");
          else st.setStatus("Save failed");
        }
        if (ImGui::MenuItem("Load scene")) {
          Scene loaded;
          if (loadScene(loaded, st.loadPath)) {
            st.scene = loaded;
            updateScene(st.scene);
            st.selected = st.scene.objects.empty() ? -1 : 0;
            st.dirty = true;
            st.setStatus("Scene loaded");
          } else st.setStatus("Load failed");
        }
        ImGui::InputText("Load path", st.loadPath, sizeof st.loadPath);
        ImGui::EndMenu();
      }
      if (ImGui::BeginMenu("Presets")) {
        for (int i = 0; i < kPresetCount; ++i) {
          char label[64];
          std::snprintf(label, sizeof label, "%d  %s", i, presetName(i));
          if (ImGui::MenuItem(label, nullptr, st.preset == i)) st.loadPreset(i);
        }
        ImGui::EndMenu();
      }
      ImGui::Text(" | RT %.1f ms | Dither %.2f ms | %.0f fps | %dx%d | %s", st.renderer.stats.rtMs,
                  st.renderer.stats.ditherMs, st.fps, st.lastW, st.lastH, st.status);
      ImGui::EndMainMenuBar();
    }

    // Viewport mouse interaction
    bool viewportHover = !io.WantCaptureMouse;
    if (ImGui::IsMouseClicked(ImGuiMouseButton_Right) && viewportHover) st.orbiting = true;
    if (!ImGui::IsMouseDown(ImGuiMouseButton_Right)) st.orbiting = false;
    if (st.orbiting) st.lookCamera();
    if (viewportHover && ImGui::IsMouseClicked(ImGuiMouseButton_Left) && !st.orbiting) {
      st.pickAt(io.MousePos.x, io.MousePos.y, winW, winH);
    }
    if (viewportHover && std::fabs(io.MouseWheel) > 0.001f) {
      Vec3 dir = normalize(st.scene.cam.target - st.scene.cam.pos);
      float dist = length(st.scene.cam.target - st.scene.cam.pos);
      float step = clampf(io.MouseWheel * 2.5f, -dist + 1.0f, 20.0f);
      st.scene.cam.pos += dir * step;
      st.dirty = true;
    }
    if (!io.WantTextInput) st.moveCamera(dt);
    if (st.animate) {
      st.time += dt;
      st.dirty = true;
    }

    bool changed = false;
    bool rebuildNeeded = false;
    ImGui::SetNextWindowPos(ImVec2(8, 28), ImGuiCond_FirstUseEver);
    ImGui::SetNextWindowSize(ImVec2(360, float(std::max(240, winH - 44))), ImGuiCond_FirstUseEver);
    drawScenePanel(st, changed, rebuildNeeded);
    ImGui::SetNextWindowPos(ImVec2(float(std::max(380, winW - 412)), 28), ImGuiCond_FirstUseEver);
    ImGui::SetNextWindowSize(ImVec2(404, float(std::max(240, winH - 44))), ImGuiCond_FirstUseEver);
    drawWorldPanel(st, changed, rebuildNeeded);
    if (changed) {
      updateScene(st.scene);
      st.renderer.prepare(st.scene);
      st.dirty = true;
    }
    ImGui::Render();

    int rw = std::max(64, int(float(std::max(fbW, 1)) * clampf(st.resScale, 0.1f, 1.0f)));
    int rh = std::max(36, int(float(std::max(fbH, 1)) * clampf(st.resScale, 0.1f, 1.0f)));
    if (st.dirty) {
      const std::vector<uint16_t>& fb = st.renderer.render(st.scene, rw, rh, st.time);
      glBindTexture(GL_TEXTURE_2D, tex);
      glPixelStorei(GL_UNPACK_ALIGNMENT, 2);
      glTexImage2D(GL_TEXTURE_2D, 0, GL_RGB, rw, rh, 0, GL_RGB, GL_UNSIGNED_SHORT_5_6_5, fb.data());
      st.lastW = rw;
      st.lastH = rh;
      st.dirty = false;
      st.frameCounter++;
      if (dt > 1e-4f) st.fps = st.fps * 0.85f + (1.0f / dt) * 0.15f;
    }

    glViewport(0, 0, fbW, fbH);
    glClearColor(0.05f, 0.05f, 0.06f, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT);
    glMatrixMode(GL_PROJECTION);
    glLoadIdentity();
    glMatrixMode(GL_MODELVIEW);
    glLoadIdentity();
    glEnable(GL_TEXTURE_2D);
    glBindTexture(GL_TEXTURE_2D, tex);
    glColor4f(1.0f, 1.0f, 1.0f, 1.0f);
    glBegin(GL_QUADS);
    glTexCoord2f(0, 1); glVertex2f(-1, -1);
    glTexCoord2f(1, 1); glVertex2f(1, -1);
    glTexCoord2f(1, 0); glVertex2f(1, 1);
    glTexCoord2f(0, 0); glVertex2f(-1, 1);
    glEnd();
    glDisable(GL_TEXTURE_2D);
    ImGui_ImplOpenGL2_RenderDrawData(ImGui::GetDrawData());
    static int uiFrames = 0;
    if (const char* shot = std::getenv("THRYCE_UI_SHOT")) {
      if (++uiFrames == 12) {
        std::vector<uint8_t> rgb(size_t(fbW) * size_t(fbH) * 3);
        glPixelStorei(GL_PACK_ALIGNMENT, 1);
        glReadPixels(0, 0, fbW, fbH, GL_RGB, GL_UNSIGNED_BYTE, rgb.data());
        std::vector<uint16_t> flat(size_t(fbW) * size_t(fbH));
        for (int y = 0; y < fbH; ++y) {
          for (int x = 0; x < fbW; ++x) {
            const uint8_t* p = &rgb[size_t((fbH - 1 - y) * fbW + x) * 3];
            flat[size_t(y * fbW + x)] = uint16_t(((p[0] >> 3) << 11) | ((p[1] >> 2) << 5) | (p[2] >> 3));
          }
        }
        writePng565(shot, flat.data(), fbW, fbH);
        glfwSetWindowShouldClose(window, 1);
      }
    }
    glfwSwapBuffers(window);
  }

  ImGui_ImplOpenGL2_Shutdown();
  ImGui_ImplGlfw_Shutdown();
  ImGui::DestroyContext();
  glDeleteTextures(1, &tex);
  glfwDestroyWindow(window);
  glfwTerminate();
  return 0;
}
