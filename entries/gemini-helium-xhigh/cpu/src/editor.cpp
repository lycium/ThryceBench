#include "editor.hpp"
#include "png.hpp"
#include "tracer.hpp"

#include <GLFW/glfw3.h>
#include "imgui.h"
#include "imgui_impl_glfw.h"
#include "imgui_impl_opengl3.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace thryce {

namespace {

void applyBryceTheme() {
    ImGuiStyle& st = ImGui::GetStyle();
    st.WindowRounding = 5.0f;
    st.FrameRounding = 3.0f;
    st.GrabRounding = 3.0f;
    st.TabRounding = 3.0f;
    st.FramePadding = ImVec2(6.0f, 3.0f);
    st.ItemSpacing = ImVec2(6.0f, 4.0f);
    auto* c = st.Colors;
    c[ImGuiCol_WindowBg]         = ImVec4(0.08f, 0.10f, 0.14f, 0.94f);
    c[ImGuiCol_Header]           = ImVec4(0.16f, 0.28f, 0.36f, 0.85f);
    c[ImGuiCol_HeaderHovered]    = ImVec4(0.22f, 0.40f, 0.50f, 0.95f);
    c[ImGuiCol_Button]           = ImVec4(0.16f, 0.30f, 0.38f, 0.90f);
    c[ImGuiCol_ButtonHovered]    = ImVec4(0.24f, 0.46f, 0.56f, 1.00f);
    c[ImGuiCol_ButtonActive]     = ImVec4(0.84f, 0.56f, 0.22f, 1.00f);
    c[ImGuiCol_FrameBg]          = ImVec4(0.12f, 0.16f, 0.22f, 1.00f);
    c[ImGuiCol_FrameBgHovered]   = ImVec4(0.18f, 0.24f, 0.32f, 1.00f);
    c[ImGuiCol_SliderGrab]       = ImVec4(0.88f, 0.62f, 0.26f, 1.00f);
    c[ImGuiCol_SliderGrabActive] = ImVec4(1.00f, 0.74f, 0.34f, 1.00f);
    c[ImGuiCol_CheckMark]        = ImVec4(0.94f, 0.68f, 0.28f, 1.00f);
    c[ImGuiCol_Tab]              = ImVec4(0.11f, 0.16f, 0.22f, 0.92f);
    c[ImGuiCol_TabActive]        = ImVec4(0.20f, 0.36f, 0.46f, 1.00f);
    c[ImGuiCol_TabHovered]       = ImVec4(0.26f, 0.46f, 0.58f, 1.00f);
    c[ImGuiCol_TitleBgActive]    = ImVec4(0.12f, 0.22f, 0.30f, 1.00f);
}

void editColor(const char* label, Vec3& v) {
    ImGui::ColorEdit3(label, &v.x, ImGuiColorEditFlags_Float);
}

} // namespace

int runEditor(Scene initialScene, int width, int height) {
    if (!glfwInit()) {
        std::fprintf(stderr, "Failed to initialize GLFW\n");
        return 1;
    }

    glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 3);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 3);
    glfwWindowHint(GLFW_OPENGL_PROFILE, GLFW_OPENGL_COMPAT_PROFILE);

    GLFWwindow* window = glfwCreateWindow(width, height, "Thryce - Classic CPU Bryce Ray Tracer", nullptr, nullptr);
    if (!window) {
        std::fprintf(stderr, "Failed to create GLFW window\n");
        glfwTerminate();
        return 1;
    }
    glfwMakeContextCurrent(window);
    glfwSwapInterval(1);

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
    applyBryceTheme();
    ImGui_ImplGlfw_InitForOpenGL(window, true);
    ImGui_ImplOpenGL3_Init("#version 130");

    Scene scene = std::move(initialScene);
    RayTracer tracer;
    tracer.syncScene(scene, true);

    Framebuffer fb;
    RenderStats stats;

    GLuint tex = 0;
    int texW = 0, texH = 0;
    glGenTextures(1, &tex);
    glBindTexture(GL_TEXTURE_2D, tex);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);

    int selectedNode = -1;
    int selectedMat = 0;
    float renderScale = 0.75f;
    bool playing = false;
    bool dirtyScene = true;
    bool dirtyTerrain = false;
    bool linearFilter = false;
    bool halfOnDrag = true;
    char filePath[256] = "scene.thryce";
    char exportPath[256] = "thryce_capture.png";
    char statusMsg[160] = "Right-drag: Orbit | Middle-drag: Pan | Scroll: Zoom | WASD/QE: Fly | Click: Pick";

    double lastTime = glfwGetTime();
    bool dragging = false;
    double lastMx = 0.0, lastMy = 0.0;

    while (!glfwWindowShouldClose(window)) {
        glfwPollEvents();
        double now = glfwGetTime();
        float dt = static_cast<float>(std::min(0.1, now - lastTime));
        lastTime = now;

        int winW = 0, winH = 0;
        glfwGetFramebufferSize(window, &winW, &winH);
        if (winW < 64 || winH < 64) continue;

        // Keyboard shortcuts when ImGui isn't capturing text
        if (!io.WantCaptureKeyboard) {
            Vec3 fwd, right, up;
            scene.cam.basis(fwd, right, up);
            float moveSpd = 14.0f * dt;
            Vec3 move{0, 0, 0};
            if (glfwGetKey(window, GLFW_KEY_W) == GLFW_PRESS) move += fwd * moveSpd;
            if (glfwGetKey(window, GLFW_KEY_S) == GLFW_PRESS) move -= fwd * moveSpd;
            if (glfwGetKey(window, GLFW_KEY_D) == GLFW_PRESS) move += right * moveSpd;
            if (glfwGetKey(window, GLFW_KEY_A) == GLFW_PRESS) move -= right * moveSpd;
            if (glfwGetKey(window, GLFW_KEY_E) == GLFW_PRESS) move += up * moveSpd;
            if (glfwGetKey(window, GLFW_KEY_Q) == GLFW_PRESS) move -= up * moveSpd;
            if (lengthSq(move) > 1e-8f) {
                scene.cam.pos += move;
                scene.cam.target += move;
                dirtyScene = true;
                dragging = true;
            }
            for (int k = 0; k < kPresetCount; ++k) {
                if (glfwGetKey(window, GLFW_KEY_1 + k) == GLFW_PRESS && scene.presetId != k) {
                    scene = createPreset(k);
                    dirtyTerrain = true;
                    dirtyScene = true;
                    selectedNode = -1;
                    selectedMat = 0;
                    std::snprintf(statusMsg, sizeof(statusMsg), "Loaded preset %d: %s", k, presetName(k));
                }
            }
            static bool prevSpace = false;
            bool curSpace = glfwGetKey(window, GLFW_KEY_SPACE) == GLFW_PRESS;
            if (curSpace && !prevSpace) playing = !playing;
            prevSpace = curSpace;

            if (glfwGetKey(window, GLFW_KEY_R) == GLFW_PRESS) {
                Scene def = createPreset(scene.presetId);
                scene.cam = def.cam;
                dirtyScene = true;
            }
        }

        // Mouse navigation & left-click ray picking
        if (!io.WantCaptureMouse) {
            double mx, my;
            glfwGetCursorPos(window, &mx, &my);
            float dmx = static_cast<float>(mx - lastMx);
            float dmy = static_cast<float>(my - lastMy);
            bool rDown = glfwGetMouseButton(window, GLFW_MOUSE_BUTTON_RIGHT) == GLFW_PRESS;
            bool mDown = glfwGetMouseButton(window, GLFW_MOUSE_BUTTON_MIDDLE) == GLFW_PRESS;
            bool lDown = glfwGetMouseButton(window, GLFW_MOUSE_BUTTON_LEFT) == GLFW_PRESS;
            bool alt = glfwGetKey(window, GLFW_KEY_LEFT_ALT) == GLFW_PRESS;

            if (rDown || (lDown && alt)) {
                Vec3 off = scene.cam.pos - scene.cam.target;
                float dist = std::max(1.0f, length(off));
                float yaw = std::atan2(off.x, off.z) - dmx * 0.006f;
                float pitch = std::asin(clampf(off.y / dist, -0.98f, 0.98f)) + dmy * 0.006f;
                pitch = clampf(pitch, -1.45f, 1.45f);
                scene.cam.pos = scene.cam.target + Vec3{
                    dist * std::cos(pitch) * std::sin(yaw),
                    dist * std::sin(pitch),
                    dist * std::cos(pitch) * std::cos(yaw),
                };
                dirtyScene = true;
                dragging = true;
            } else if (mDown) {
                Vec3 fwd, right, up;
                scene.cam.basis(fwd, right, up);
                float scale = length(scene.cam.pos - scene.cam.target) * 0.002f;
                Vec3 pan = (-right * dmx + up * dmy) * scale;
                scene.cam.pos += pan;
                scene.cam.target += pan;
                dirtyScene = true;
                dragging = true;
            } else if (dragging) {
                dragging = false;
                dirtyScene = true;
            }

            static bool prevL = false;
            if (lDown && !prevL && !alt) {
                PickResult pk = tracer.pick(scene, static_cast<float>(mx / winW), static_cast<float>(my / winH));
                if (pk.hit && pk.nodeId >= 0) {
                    selectedNode = pk.nodeId;
                    selectedMat = scene.nodes[pk.nodeId].materialId;
                    std::snprintf(statusMsg, sizeof(statusMsg), "Picked: %s (t=%.2f)", scene.nodes[pk.nodeId].name.c_str(), pk.t);
                } else if (pk.hit && pk.nodeId == -2) {
                    std::snprintf(statusMsg, sizeof(statusMsg), "Picked: Water Plane (t=%.2f)", pk.t);
                } else if (pk.hit && pk.nodeId <= -100) {
                    std::snprintf(statusMsg, sizeof(statusMsg), "Picked: Terrain (t=%.2f)", pk.t);
                } else {
                    selectedNode = -1;
                }
            }
            prevL = lDown;

            if (std::fabs(io.MouseWheel) > 0.01f) {
                Vec3 off = scene.cam.pos - scene.cam.target;
                float dist = length(off);
                float newDist = clampf(dist * (io.MouseWheel > 0 ? 0.88f : 1.14f), 2.0f, 180.0f);
                scene.cam.pos = scene.cam.target + normalize(off) * newDist;
                dirtyScene = true;
            }
            lastMx = mx;
            lastMy = my;
        }

        if (playing) {
            scene.applyAnimationTime(scene.time + dt);
            dirtyScene = true;
        }

        if (dirtyTerrain) {
            tracer.syncScene(scene, true);
            dirtyTerrain = false;
            dirtyScene = true;
        }

        float effScale = (dragging && halfOnDrag) ? std::max(0.35f, renderScale * 0.55f) : renderScale;
        int rw = std::max(160, static_cast<int>(winW * effScale));
        int rh = std::max(90, static_cast<int>(winH * effScale));
        if (fb.width != rw || fb.height != rh) dirtyScene = true;

        if (dirtyScene) {
            fb.resize(rw, rh);
            tracer.render(scene, fb, stats, false);
            dirtyScene = false;

            glBindTexture(GL_TEXTURE_2D, tex);
            GLint filter = linearFilter ? GL_LINEAR : GL_NEAREST;
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, filter);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, filter);
            glPixelStorei(GL_UNPACK_ALIGNMENT, 2);
            if (rw != texW || rh != texH) {
                glTexImage2D(GL_TEXTURE_2D, 0, GL_RGB, rw, rh, 0, GL_RGB, GL_UNSIGNED_SHORT_5_6_5, fb.rgb565.data());
                texW = rw;
                texH = rh;
            } else {
                glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, rw, rh, GL_RGB, GL_UNSIGNED_SHORT_5_6_5, fb.rgb565.data());
            }
        }

        // Present native RGB565 texture full-screen
        glViewport(0, 0, winW, winH);
        glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
        glClear(GL_COLOR_BUFFER_BIT);
        glEnable(GL_TEXTURE_2D);
        glBindTexture(GL_TEXTURE_2D, tex);
        glColor3f(1, 1, 1);
        glBegin(GL_QUADS);
        glTexCoord2f(0.0f, 1.0f); glVertex2f(-1.0f, -1.0f);
        glTexCoord2f(1.0f, 1.0f); glVertex2f(1.0f, -1.0f);
        glTexCoord2f(1.0f, 0.0f); glVertex2f(1.0f, 1.0f);
        glTexCoord2f(0.0f, 0.0f); glVertex2f(-1.0f, 1.0f);
        glEnd();
        glDisable(GL_TEXTURE_2D);

        // ImGui Bryce Editor Panels
        ImGui_ImplOpenGL3_NewFrame();
        ImGui_ImplGlfw_NewFrame();
        ImGui::NewFrame();

        ImGui::SetNextWindowPos(ImVec2(12, 12), ImGuiCond_FirstUseEver);
        ImGui::SetNextWindowSize(ImVec2(370, std::min(760, winH - 24)), ImGuiCond_FirstUseEver);
        if (ImGui::Begin("Thryce Studio (CPU RGB565)")) {
            ImGui::TextColored(ImVec4(0.96f, 0.76f, 0.34f, 1.0f), "%s", scene.name.c_str());
            ImGui::Text("Frame: %dx%d | RT %.2f ms | Dither %.2f ms | %dT",
                        fb.width, fb.height, stats.rtMs, stats.ditherMs, stats.threads);
            double totalMs = std::max(0.01, stats.rtMs + stats.ditherMs);
            ImGui::Text("%.1f FPS | %.1fM primary rays/s", 1000.0 / totalMs,
                        static_cast<double>(stats.primaryRays) / (totalMs * 1000.0));

            if (ImGui::Button(playing ? "Pause Flythrough" : "Play Flythrough")) playing = !playing;
            ImGui::SameLine();
            if (ImGui::Button("Reset Cam")) { scene.cam = createPreset(scene.presetId).cam; dirtyScene = true; }
            ImGui::Separator();

            if (ImGui::BeginTabBar("EditorTabs")) {
                if (ImGui::BeginTabItem("Presets")) {
                    for (int i = 0; i < kPresetCount; ++i) {
                        bool act = (scene.presetId == i);
                        if (act) ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.76f, 0.48f, 0.18f, 1.0f));
                        if (ImGui::Button(presetName(i), ImVec2(165, 26))) {
                            scene = createPreset(i);
                            dirtyTerrain = true;
                            dirtyScene = true;
                            selectedNode = -1;
                            selectedMat = 0;
                        }
                        if (act) ImGui::PopStyleColor();
                        if ((i & 1) == 0 && i + 1 < kPresetCount) ImGui::SameLine();
                    }
                    ImGui::Separator();
                    ImGui::InputText("Scene File", filePath, sizeof(filePath));
                    if (ImGui::Button("Save .thryce")) {
                        bool ok = saveScene(scene, filePath);
                        std::snprintf(statusMsg, sizeof(statusMsg), ok ? "Saved %s" : "Failed saving %s", filePath);
                    }
                    ImGui::SameLine();
                    if (ImGui::Button("Load .thryce")) {
                        Scene loaded;
                        if (loadScene(filePath, loaded)) {
                            scene = std::move(loaded);
                            dirtyTerrain = true;
                            dirtyScene = true;
                            std::snprintf(statusMsg, sizeof(statusMsg), "Loaded %s", filePath);
                        } else {
                            std::snprintf(statusMsg, sizeof(statusMsg), "Failed loading %s", filePath);
                        }
                    }
                    ImGui::InputText("PNG Export", exportPath, sizeof(exportPath));
                    if (ImGui::Button("Export Frame PNG")) {
                        bool ok = writePngRGB(exportPath, fb.width, fb.height, fb.rgb8.data(), 3);
                        std::snprintf(statusMsg, sizeof(statusMsg), ok ? "Exported %s" : "Export failed", exportPath);
                    }
                    ImGui::TextWrapped("%s", scene.description.c_str());
                    ImGui::EndTabItem();
                }

                if (ImGui::BeginTabItem("Objects")) {
                    if (ImGui::Button("+ Sphere")) {
                        SceneNode n; n.name = "New Sphere"; n.prim = PrimType::Sphere; n.xform.pos = {0, 2.5f, -5}; n.xform.update();
                        scene.nodes.push_back(n); selectedNode = static_cast<int>(scene.nodes.size()) - 1; scene.updateTransforms(); dirtyScene = true;
                    }
                    ImGui::SameLine();
                    if (ImGui::Button("+ Box")) {
                        SceneNode n; n.name = "New Box"; n.prim = PrimType::Box; n.xform.pos = {2, 2.0f, -5}; n.xform.update();
                        scene.nodes.push_back(n); selectedNode = static_cast<int>(scene.nodes.size()) - 1; scene.updateTransforms(); dirtyScene = true;
                    }
                    ImGui::SameLine();
                    if (ImGui::Button("+ Torus")) {
                        SceneNode n; n.name = "New Torus"; n.prim = PrimType::Torus; n.xform.pos = {-2, 2.5f, -5}; n.xform.update();
                        scene.nodes.push_back(n); selectedNode = static_cast<int>(scene.nodes.size()) - 1; scene.updateTransforms(); dirtyScene = true;
                    }
                    ImGui::SameLine();
                    if (ImGui::Button("+ Pyramid")) {
                        SceneNode n; n.name = "New Pyramid"; n.prim = PrimType::Pyramid; n.xform.pos = {0, 2.0f, -8}; n.xform.update();
                        scene.nodes.push_back(n); selectedNode = static_cast<int>(scene.nodes.size()) - 1; scene.updateTransforms(); dirtyScene = true;
                    }
                    ImGui::BeginChild("ObjList", ImVec2(0, 140), true);
                    for (int i = 0; i < static_cast<int>(scene.nodes.size()); ++i) {
                        const auto& n = scene.nodes[i];
                        char lbl[96];
                        std::snprintf(lbl, sizeof(lbl), "%s[%d] %s (%s)", n.isRoot ? "" : "  - ", i, n.name.c_str(),
                                      n.csgOp == CSGOp::Solid ? primTypeName(n.prim) : csgOpName(n.csgOp));
                        if (ImGui::Selectable(lbl, selectedNode == i)) {
                            selectedNode = i;
                            selectedMat = n.materialId;
                        }
                    }
                    ImGui::EndChild();

                    if (selectedNode >= 0 && selectedNode < static_cast<int>(scene.nodes.size())) {
                        SceneNode& n = scene.nodes[selectedNode];
                        bool ch = false;
                        ch |= ImGui::Checkbox("Visible", &n.visible);
                        ImGui::SameLine();
                        ch |= ImGui::Checkbox("Shadow", &n.castShadow);
                        int op = static_cast<int>(n.csgOp);
                        const char* ops[] = {"Solid", "Union", "Intersect", "Subtract"};
                        if (ImGui::Combo("CSG Op", &op, ops, 4)) { n.csgOp = static_cast<CSGOp>(op); ch = true; }
                        if (n.csgOp == CSGOp::Solid) {
                            int pr = static_cast<int>(n.prim);
                            const char* prs[] = {"Sphere", "Box", "Cylinder", "Cone", "Torus", "Pyramid", "Plane"};
                            if (ImGui::Combo("Primitive", &pr, prs, 7)) { n.prim = static_cast<PrimType>(pr); ch = true; }
                            if (n.prim == PrimType::Torus) ch |= ImGui::SliderFloat("Minor R", &n.torusMinor, 0.05f, 0.90f);
                            ch |= ImGui::SliderInt("Material", &n.materialId, 0, static_cast<int>(scene.materials.size()) - 1);
                            ch |= ImGui::DragFloat3("Position", &n.xform.pos.x, 0.1f);
                            ch |= ImGui::DragFloat3("Rotation", &n.xform.rotDeg.x, 1.0f);
                            ch |= ImGui::DragFloat3("Scale", &n.xform.scale.x, 0.05f, 0.05f, 40.0f);
                        } else {
                            ch |= ImGui::SliderInt("Child A", &n.childA, -1, static_cast<int>(scene.nodes.size()) - 1);
                            ch |= ImGui::SliderInt("Child B", &n.childB, -1, static_cast<int>(scene.nodes.size()) - 1);
                            ch |= ImGui::Checkbox("Use Cutter Mat", &n.useCutterMat);
                        }
                        if (ch) { scene.updateTransforms(); dirtyScene = true; }
                    }
                    ImGui::EndTabItem();
                }

                if (ImGui::BeginTabItem("Materials")) {
                    selectedMat = std::clamp(selectedMat, 0, static_cast<int>(scene.materials.size()) - 1);
                    if (ImGui::BeginCombo("Active Mat", scene.materials[selectedMat].name.c_str())) {
                        for (int i = 0; i < static_cast<int>(scene.materials.size()); ++i) {
                            if (ImGui::Selectable(scene.materials[i].name.c_str(), selectedMat == i)) selectedMat = i;
                        }
                        ImGui::EndCombo();
                    }
                    Material& m = scene.materials[selectedMat];
                    bool ch = false;
                    int pat = static_cast<int>(m.pattern);
                    const char* pats[] = {"Solid","Checker 3D","Marble","Wood","Granite","Strata","Agate","Turbulence","Alpine Splat","Voronoi","Brick"};
                    if (ImGui::Combo("Pattern", &pat, pats, static_cast<int>(TexPattern::Count))) { m.pattern = static_cast<TexPattern>(pat); ch = true; }
                    ch |= ImGui::ColorEdit3("Color A", &m.colorA.x);
                    ch |= ImGui::ColorEdit3("Color B", &m.colorB.x);
                    ch |= ImGui::ColorEdit3("Color C", &m.colorC.x);
                    ch |= ImGui::ColorEdit3("Color D", &m.colorD.x);
                    ch |= ImGui::SliderFloat("Scale", &m.scale, 0.05f, 8.0f);
                    ch |= ImGui::SliderInt("Octaves", &m.octaves, 1, 7);
                    ch |= ImGui::SliderFloat("Turbulence", &m.turb, 0.0f, 3.0f);
                    ch |= ImGui::SliderFloat("Bump", &m.bumpStrength, 0.0f, 0.8f);
                    ch |= ImGui::SliderFloat("Bump Freq", &m.bumpFreq, 0.2f, 8.0f);
                    ch |= ImGui::Checkbox("Object Space", &m.objectSpace);
                    ImGui::Separator();
                    ch |= ImGui::SliderFloat("Ambient", &m.ambient, 0.0f, 1.0f);
                    ch |= ImGui::SliderFloat("Diffuse", &m.diffuse, 0.0f, 1.5f);
                    ch |= ImGui::SliderFloat("Specular", &m.specular, 0.0f, 2.0f);
                    ch |= ImGui::SliderFloat("Shininess", &m.shininess, 4.0f, 512.0f);
                    ch |= ImGui::ColorEdit3("Spec Color", &m.specColor.x);
                    ch |= ImGui::SliderFloat("Reflectivity", &m.reflectivity, 0.0f, 1.0f);
                    ch |= ImGui::SliderFloat("Transparency", &m.transparency, 0.0f, 1.0f);
                    ch |= ImGui::SliderFloat("IOR", &m.ior, 1.0f, 2.5f);
                    ch |= ImGui::ColorEdit3("Absorb Tint", &m.absorbColor.x);
                    ch |= ImGui::SliderFloat("Emissive", &m.emissive, 0.0f, 2.5f);
                    if (m.pattern == TexPattern::Alpine) {
                        ImGui::Separator();
                        ch |= ImGui::SliderFloat("Shore H", &m.shoreHeight, -2.0f, 6.0f);
                        ch |= ImGui::SliderFloat("Grass H", &m.grassHeight, 0.0f, 24.0f);
                        ch |= ImGui::SliderFloat("Snow H", &m.snowHeight, 2.0f, 36.0f);
                        ch |= ImGui::SliderFloat("Snow Slope", &m.snowSlope, 0.1f, 0.98f);
                    }
                    if (ch) dirtyScene = true;
                    ImGui::EndTabItem();
                }

                if (ImGui::BeginTabItem("Terrain")) {
                    if (scene.terrains.empty()) {
                        ImGui::Text("No terrain in this preset.");
                    } else {
                        TerrainDef& t = scene.terrains[0];
                        bool ch = false;
                        ch |= ImGui::Checkbox("Enabled", &t.enabled);
                        int ty = static_cast<int>(t.type);
                        const char* types[] = {"Perlin fBm","Ridged Multifractal","Hetero Terrain","Hybrid Multifractal","Terraced Canyon","Crater & Dunes"};
                        if (ImGui::Combo("Algorithm", &ty, types, static_cast<int>(TerrainType::Count))) { t.type = static_cast<TerrainType>(ty); ch = true; }
                        int sd = static_cast<int>(t.seed);
                        if (ImGui::DragInt("Seed", &sd, 1, 0, 99999)) { t.seed = static_cast<uint32_t>(std::max(0, sd)); ch = true; }
                        ch |= ImGui::SliderInt("Octaves", &t.octaves, 1, 9);
                        ch |= ImGui::SliderFloat("Freq", &t.freq, 0.5f, 8.0f);
                        ch |= ImGui::SliderFloat("Height Scale", &t.heightScale, 2.0f, 65.0f);
                        ch |= ImGui::SliderFloat("Height Offset", &t.heightOffset, -16.0f, 16.0f);
                        ch |= ImGui::SliderFloat("Lacunarity", &t.lacunarity, 1.5f, 3.0f);
                        ch |= ImGui::SliderFloat("Gain", &t.gain, 0.25f, 0.85f);
                        ch |= ImGui::SliderFloat("Sharpness", &t.sharpness, 0.5f, 4.0f);
                        ch |= ImGui::SliderFloat("Terrace Steps", &t.terraceSteps, 2.0f, 16.0f);
                        ch |= ImGui::SliderInt("Smooth Passes", &t.smoothPasses, 0, 4);
                        ch |= ImGui::SliderFloat("Basin Radius", &t.basinRadius, 0.0f, 0.55f);
                        ch |= ImGui::SliderFloat("Basin Depth", &t.basinDepth, 0.0f, 22.0f);
                        if (ch) { dirtyTerrain = true; dirtyScene = true; }
                    }
                    ImGui::EndTabItem();
                }

                if (ImGui::BeginTabItem("Sky & Fog")) {
                    SkyDef& sk = scene.sky;
                    bool ch = false;
                    ch |= ImGui::DragFloat3("Sun Dir", &sk.sunDir.x, 0.02f, -1.0f, 1.0f);
                    editColor("Sun Color", sk.sunColor); ch |= ImGui::IsItemEdited();
                    ch |= ImGui::SliderFloat("Sun Size", &sk.sunSize, 0.005f, 0.12f);
                    ch |= ImGui::SliderFloat("Sun Glow", &sk.sunGlow, 0.0f, 2.0f);
                    ch |= ImGui::ColorEdit3("Zenith", &sk.zenithColor.x);
                    ch |= ImGui::ColorEdit3("Mid Sky", &sk.midColor.x);
                    ch |= ImGui::ColorEdit3("Horizon", &sk.horizonColor.x);
                    ch |= ImGui::ColorEdit3("Ambient", &sk.ambientLight.x);
                    ImGui::Separator();
                    ch |= ImGui::Checkbox("Clouds", &sk.cloudsEnabled);
                    ch |= ImGui::SliderFloat("Coverage", &sk.cloudCoverage, 0.0f, 1.0f);
                    ch |= ImGui::SliderFloat("Density", &sk.cloudDensity, 0.0f, 1.0f);
                    ch |= ImGui::SliderFloat("Cloud Scale", &sk.cloudScale, 0.001f, 0.012f);
                    ch |= ImGui::ColorEdit3("Cloud Lit", &sk.cloudColor.x);
                    ch |= ImGui::ColorEdit3("Cloud Shade", &sk.cloudShadowColor.x);
                    ch |= ImGui::Checkbox("Cirrus", &sk.cirrusEnabled);
                    ImGui::Separator();
                    ch |= ImGui::SliderFloat("Haze", &sk.hazeDensity, 0.0f, 0.03f, "%.4f");
                    ch |= ImGui::ColorEdit3("Haze Color", &sk.hazeColor.x);
                    ch |= ImGui::SliderFloat("Valley Fog", &sk.valleyFogDensity, 0.0f, 0.18f, "%.3f");
                    ch |= ImGui::SliderFloat("Fog Height", &sk.valleyFogHeight, 0.0f, 16.0f);
                    ch |= ImGui::ColorEdit3("Fog Color", &sk.valleyFogColor.x);
                    ImGui::Separator();
                    ch |= ImGui::Checkbox("Stars", &sk.stars);
                    ch |= ImGui::Checkbox("Sky Planet", &sk.planet.enabled);
                    if (sk.planet.enabled) {
                        ch |= ImGui::SliderFloat("Planet Size", &sk.planet.angularRadius, 0.04f, 0.35f);
                        ch |= ImGui::Checkbox("Planet Rings", &sk.planet.hasRings);
                        ch |= ImGui::SliderFloat("Ring Tilt", &sk.planet.ringTiltDeg, -60.0f, 60.0f);
                    }
                    if (ch) dirtyScene = true;
                    ImGui::EndTabItem();
                }

                if (ImGui::BeginTabItem("Water & RT")) {
                    WaterDef& w = scene.water;
                    RenderSettings& rs = scene.settings;
                    bool ch = false;
                    ch |= ImGui::Checkbox("Water Enabled", &w.enabled);
                    ch |= ImGui::SliderFloat("Water Level", &w.level, -6.0f, 6.0f);
                    ch |= ImGui::SliderFloat("Ripple Amp", &w.rippleAmp, 0.0f, 0.2f, "%.3f");
                    ch |= ImGui::SliderFloat("Ripple Freq", &w.rippleFreq, 0.1f, 2.5f);
                    ch |= ImGui::SliderFloat("Reflectivity", &w.reflectivity, 0.0f, 1.0f);
                    ch |= ImGui::SliderFloat("Transparency", &w.transparency, 0.0f, 1.0f);
                    ch |= ImGui::ColorEdit3("Shallow Tint", &w.shallowColor.x);
                    ch |= ImGui::ColorEdit3("Deep Tint", &w.deepColor.x);
                    ch |= ImGui::SliderFloat("Foam Depth", &w.foamDepth, 0.0f, 2.0f);
                    ImGui::Separator();
                    ch |= ImGui::SliderInt("Bounce Depth", &rs.maxDepth, 1, 8);
                    const char* aaNames[] = {"1x Crisp", "Adaptive 4x", "2x2 SSAA", "3x3 SSAA"};
                    ch |= ImGui::Combo("Anti-Aliasing", &rs.aaMode, aaNames, 4);
                    const char* dithNames[] = {"RGB565 BN ErrDiff", "RGB565 Ordered BN", "RGB565 Floyd-Steinberg", "24-bit Off"};
                    ch |= ImGui::Combo("Dither Mode", &rs.ditherMode, dithNames, 4);
                    ch |= ImGui::SliderFloat("Blue-Noise Amt", &rs.blueNoiseStrength, 0.0f, 1.2f);
                    ch |= ImGui::SliderFloat("Error Damping", &rs.errorDamping, 0.0f, 1.0f);
                    ch |= ImGui::Checkbox("Shadows", &rs.enableShadows);
                    ImGui::SameLine(); ch |= ImGui::Checkbox("Reflect", &rs.enableReflections);
                    ImGui::SameLine(); ch |= ImGui::Checkbox("Refract", &rs.enableRefractions);
                    ch |= ImGui::Checkbox("Render Clouds", &rs.enableClouds);
                    ImGui::SameLine(); ch |= ImGui::Checkbox("Render Fog", &rs.enableFog);
                    ch |= ImGui::SliderFloat("Res Scale", &renderScale, 0.35f, 1.5f);
                    ch |= ImGui::Checkbox("Half-Res While Drag", &halfOnDrag);
                    ImGui::SameLine(); ch |= ImGui::Checkbox("Linear Filter", &linearFilter);
                    ch |= ImGui::SliderFloat("Cam FOV", &scene.cam.fovDeg, 22.0f, 90.0f);
                    if (ch) dirtyScene = true;
                    ImGui::EndTabItem();
                }
                ImGui::EndTabBar();
            }
            ImGui::Separator();
            ImGui::TextWrapped("%s", statusMsg);
        }
        ImGui::End();

        ImGui::Render();
        ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
        glfwSwapBuffers(window);
    }

    glDeleteTextures(1, &tex);
    ImGui_ImplOpenGL3_Shutdown();
    ImGui_ImplGlfw_Shutdown();
    ImGui::DestroyContext();
    glfwDestroyWindow(window);
    glfwTerminate();
    return 0;
}

} // namespace thryce
