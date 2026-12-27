#include "editor.h"
#include "png.h"
#include "render.h"
#include "scene.h"

#define GLFW_INCLUDE_NONE
#include <GLFW/glfw3.h>
#include <GL/gl.h>

#include "imgui.h"
#include "imgui_impl_glfw.h"
#include "imgui_impl_opengl3.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <vector>

// ---------------------------------------------------------------------------
// Background render bridge: coalesces requests and cancels heavy final renders
// immediately when the user keeps interacting.
// ---------------------------------------------------------------------------
struct BridgeJob {
    Scene scene;
    Camera cam;
    int width = 320;
    int height = 180;
    int ssaa = 1;
    float time = 0.0f;
    uint64_t gen = 0;
    bool final = false;
};

struct BridgeResult {
    RenderOutput out;
    uint64_t gen = 0;
    bool final = false;
};

class RenderBridge {
public:
    RenderBridge() : renderer_(0) {
        worker_ = std::thread([this]() { runLoop(); });
    }

    ~RenderBridge() {
        {
            std::lock_guard<std::mutex> lk(m_);
            stop_ = true;
        }
        cancel_.store(true);
        cv_.notify_all();
        if (worker_.joinable()) worker_.join();
    }

    void submit(BridgeJob job) {
        bool doCancel = job.final || renderingFinal_.load();
        {
            std::lock_guard<std::mutex> lk(m_);
            pending_ = std::move(job);
            busy_.store(true);
            if (doCancel) cancel_.store(true);
        }
        cv_.notify_all();
    }

    bool fetch(BridgeResult& res) {
        std::lock_guard<std::mutex> lk(rm_);
        if (!hasResult_) return false;
        res.out = std::move(resultOut_);
        res.gen = resultGen_;
        res.final = resultFinal_;
        hasResult_ = false;
        return true;
    }

    bool busy() const { return busy_.load(); }

private:
    void runLoop() {
        for (;;) {
            BridgeJob job;
            {
                std::unique_lock<std::mutex> lk(m_);
                cv_.wait(lk, [&]() { return stop_ || pending_.has_value(); });
                if (stop_) break;
                job = std::move(*pending_);
                pending_.reset();
                cancel_.store(false);
                renderingFinal_.store(job.final);
            }
            RenderOutput out;
            renderer_.render(job.scene, job.cam, job.width, job.height, job.ssaa, job.time, out, &cancel_,
                             true);
            bool wasCancelled = cancel_.load();
            if (!wasCancelled) {
                std::lock_guard<std::mutex> lk(rm_);
                resultOut_ = std::move(out);
                resultGen_ = job.gen;
                resultFinal_ = job.final;
                hasResult_ = true;
            }
            renderingFinal_.store(false);
            std::lock_guard<std::mutex> lk(m_);
            if (!pending_.has_value()) busy_.store(false);
        }
    }

    Renderer renderer_;
    std::thread worker_;
    std::mutex m_;
    std::condition_variable cv_;
    std::optional<BridgeJob> pending_;
    std::atomic<bool> cancel_{false};
    std::atomic<bool> renderingFinal_{false};
    std::atomic<bool> busy_{false};
    bool stop_ = false;

    std::mutex rm_;
    RenderOutput resultOut_;
    uint64_t resultGen_ = 0;
    bool resultFinal_ = false;
    bool hasResult_ = false;
};

// ---------------------------------------------------------------------------
// Small ImGui helpers
// ---------------------------------------------------------------------------
static bool colorEdit3(const char* label, Vec3& c) {
    float v[3] = {c.x, c.y, c.z};
    if (ImGui::ColorEdit3(label, v, ImGuiColorEditFlags_Float)) {
        c = {v[0], v[1], v[2]};
        return true;
    }
    return false;
}

static bool dragVec3(const char* label, Vec3& v, float speed, float lo = -1e9f, float hi = 1e9f) {
    float t[3] = {v.x, v.y, v.z};
    if (ImGui::DragFloat3(label, t, speed, lo, hi, "%.2f")) {
        v = {t[0], t[1], t[2]};
        return true;
    }
    return false;
}

static bool sliderF(const char* label, float& v, float lo, float hi, const char* fmt = "%.3f") {
    return ImGui::SliderFloat(label, &v, lo, hi, fmt);
}

static bool sliderI(const char* label, int& v, int lo, int hi) {
    return ImGui::SliderInt(label, &v, lo, hi);
}

static void cameraBasis(const Camera& c, Vec3& fwd, Vec3& right, Vec3& up) {
    fwd = normalize(c.target - c.pos);
    Vec3 wup{0.0f, 1.0f, 0.0f};
    if (std::fabs(dot(fwd, wup)) > 0.999f) wup = {0.0f, 0.0f, 1.0f};
    right = normalize(cross(fwd, wup));
    up = cross(right, fwd);
}

static bool mouseRay(const Camera& cam, const ImVec2& vpPos, const ImVec2& vpSize, const ImVec2& mouse,
                     Vec3& ro, Vec3& rd) {
    float fw = std::max(1.0f, vpSize.x);
    float fh = std::max(1.0f, vpSize.y);
    Vec3 fwd, right, up;
    cameraBasis(cam, fwd, right, up);
    float aspect = fw / fh;
    float halfH = std::tan(radians(clampf(cam.fov, 5.0f, 140.0f)) * 0.5f);
    float halfW = halfH * aspect;
    float sx = (mouse.x - vpPos.x) / fw;
    float sy = (mouse.y - vpPos.y) / fh;
    float ndcX = (2.0f * sx - 1.0f) * halfW;
    float ndcY = (1.0f - 2.0f * sy) * halfH;
    ro = cam.pos;
    rd = normalize(fwd + right * ndcX + up * ndcY);
    return true;
}

static int pickPrimitive(const Scene& sc, const Camera& cam, const ImVec2& vpPos, const ImVec2& vpSize,
                         const ImVec2& mouse) {
    Vec3 ro, rd;
    mouseRay(cam, vpPos, vpSize, mouse, ro, rd);
    int best = -1;
    float bestT = 1e30f;
    for (size_t i = 0; i < sc.prims.size(); ++i) {
        const Primitive& p = sc.prims[i];
        if (!p.visible) continue;
        Vec3 oc = ro - p.pos;
        float b = dot(oc, rd);
        float c = dot(oc, oc) - lengthSq(p.scale) * 1.35f;
        float disc = b * b - c;
        if (disc < 0.0f) continue;
        float s = std::sqrt(disc);
        float t = -b - s;
        if (t < 0.02f) t = -b + s;
        if (t > 0.02f && t < bestT) {
            bestT = t;
            best = (int)i;
        }
    }
    return best;
}

// ---------------------------------------------------------------------------
// Material / terrain / sky / water editors
// ---------------------------------------------------------------------------
static const char* kTexNames = "Solid\0Marble\0Wood\0Granite\0Mottled\0Checker\0Strata\0Ridged\0";

static bool materialEditor(Material& m) {
    bool ch = false;
    ch |= colorEdit3("Color 1", m.color1);
    ch |= colorEdit3("Color 2", m.color2);
    ch |= ImGui::Combo("Solid Texture", &m.tex, kTexNames);
    ch |= sliderF("Tex Scale", m.texScale, 0.005f, 1.5f);
    ch |= sliderF("Tex Warp/Amp", m.texAmp, 0.1f, 10.0f);
    ch |= sliderF("Tex Contrast", m.texContrast, 0.1f, 3.0f);
    if (ImGui::TreeNode("Surface")) {
        ch |= sliderF("Diffuse", m.diffuse, 0.0f, 1.5f);
        ch |= sliderF("Ambient", m.ambient, 0.0f, 1.2f);
        ch |= sliderF("Specular", m.specular, 0.0f, 3.0f);
        ch |= sliderF("Shininess", m.shininess, 1.0f, 256.0f, "%.1f");
        ch |= colorEdit3("Spec Color", m.specColor);
        ch |= sliderF("Bump", m.bump, 0.0f, 1.0f);
        ch |= sliderF("Noise Seed Offset", m.seedOffset, -20.0f, 20.0f);
        ImGui::TreePop();
    }
    if (ImGui::TreeNode("Reflection / Refraction")) {
        ch |= sliderF("Reflectivity", m.reflectivity, 0.0f, 1.0f);
        ch |= colorEdit3("Reflect Tint", m.reflectTint);
        ch |= sliderF("Transparency", m.transparency, 0.0f, 1.0f);
        ch |= colorEdit3("Refract Tint", m.refractTint);
        ch |= sliderF("IOR", m.ior, 1.0f, 2.6f);
        ch |= colorEdit3("Glow", m.glow);
        ImGui::TreePop();
    }
    return ch;
}

static bool terrainEditor(TerrainParams& t) {
    bool ch = false;
    ch |= ImGui::Checkbox("Terrain Enabled", &t.enabled);
    ch |= ImGui::DragInt("Seed", &t.seed, 1.0f, 0, 9999);
    ImGui::SameLine();
    if (ImGui::Button("Next Seed")) {
        t.seed = (t.seed * 7919 + 104729) % 99991;
        ch = true;
    }
    ch |= sliderI("Octaves", t.octaves, 1, 10);
    ch |= sliderF("Frequency", t.frequency, 0.003f, 0.045f, "%.4f");
    ch |= sliderF("Lacunarity", t.lacunarity, 1.5f, 3.2f);
    ch |= sliderF("Gain", t.gain, 0.25f, 0.75f);
    ch |= sliderF("Height", t.height, 5.0f, 130.0f, "%.1f");
    ch |= sliderF("Sea Bias", t.offset, 0.15f, 0.65f);
    ch |= sliderF("Ridge Blend", t.ridge, 0.0f, 1.0f);
    ch |= sliderF("Domain Warp", t.warp, 0.0f, 1.5f);
    ch |= sliderF("Terraces", t.terrace, 0.0f, 12.0f, "%.1f");
    ch |= sliderF("Island Falloff", t.island, 0.0f, 1.2f);
    ch |= sliderF("Base Level", t.baseLevel, -20.0f, 20.0f);
    ch |= sliderF("Extent", t.extent, 120.0f, 520.0f, "%.0f");
    int resIdx = t.res >= 512 ? 2 : (t.res >= 256 ? 1 : 0);
    static const char* resItems = "128\000" "256\000" "512\0";
    if (ImGui::Combo("Heightfield Res", &resIdx, resItems)) {
        t.res = resIdx == 2 ? 512 : (resIdx == 1 ? 256 : 128);
        ch = true;
    }
    if (ImGui::TreeNode("Terrain Colors")) {
        ch |= colorEdit3("Low", t.colorLow);
        ch |= colorEdit3("Mid", t.colorMid);
        ch |= colorEdit3("High", t.colorHigh);
        ch |= colorEdit3("Peak", t.colorPeak);
        ch |= sliderF("Detail Scale", t.texScale, 0.01f, 0.5f, "%.3f");
        ch |= sliderF("Color Variation", t.colorVariation, 0.0f, 0.8f);
        ch |= sliderF("Specular", t.specular, 0.0f, 1.0f);
        ch |= sliderF("Shininess", t.shininess, 1.0f, 200.0f, "%.0f");
        ImGui::TreePop();
    }
    return ch;
}

static bool skyEditor(SkyParams& k) {
    bool ch = false;
    if (ImGui::TreeNode("Gradient")) {
        ch |= colorEdit3("Zenith", k.zenith);
        ch |= colorEdit3("Horizon", k.horizon);
        ch |= colorEdit3("Ground", k.ground);
        ch |= colorEdit3("Haze Color", k.hazeColor);
        ImGui::TreePop();
    }
    if (ImGui::TreeNode("Sun / Moon")) {
        ch |= colorEdit3("Sun Color", k.sunColor);
        ch |= sliderF("Sun Azimuth", k.sunAzimuth, 0.0f, 360.0f, "%.1f");
        ch |= sliderF("Sun Elevation", k.sunElevation, -4.0f, 90.0f, "%.1f");
        ch |= sliderF("Sun Size (deg)", k.sunSize, 0.2f, 8.0f, "%.2f");
        ch |= sliderF("Sun Glow", k.sunGlow, 0.0f, 2.0f);
        ch |= sliderF("Glow Power", k.glowPower, 2.0f, 120.0f, "%.0f");
        ch |= ImGui::Checkbox("Second Moon", &k.moonEnabled);
        if (k.moonEnabled) {
            ch |= colorEdit3("Moon Color", k.moonColor);
            ch |= sliderF("Moon Azimuth", k.moonAzimuth, 0.0f, 360.0f, "%.1f");
            ch |= sliderF("Moon Elevation", k.moonElevation, -4.0f, 90.0f, "%.1f");
            ch |= sliderF("Moon Size (deg)", k.moonSize, 0.5f, 10.0f, "%.2f");
        }
        ch |= ImGui::Checkbox("Stars", &k.stars);
        ImGui::TreePop();
    }
    if (ImGui::TreeNode("Clouds")) {
        ch |= ImGui::Checkbox("Clouds Enabled", &k.clouds);
        if (k.clouds) {
            ch |= colorEdit3("Cloud Light", k.cloudLight);
            ch |= colorEdit3("Cloud Dark", k.cloudDark);
            ch |= sliderF("Coverage", k.cloudCover, 0.0f, 1.0f);
            ch |= sliderF("Scale", k.cloudScale, 0.3f, 3.5f);
            ch |= sliderF("Sharpness", k.cloudSharp, 0.04f, 0.8f);
            ch |= sliderF("Drift Speed", k.cloudSpeed, 0.0f, 0.2f, "%.3f");
            ch |= sliderF("Opacity", k.cloudOpacity, 0.0f, 1.0f);
            ch |= sliderI("Octaves", k.cloudOctaves, 2, 8);
        }
        ImGui::TreePop();
    }
    if (ImGui::TreeNode("Atmosphere")) {
        ch |= sliderF("Ambient", k.ambient, 0.0f, 1.2f);
        ch |= sliderF("Haze Density", k.hazeDensity, 0.0f, 0.012f, "%.5f");
        ch |= sliderF("Haze Max", k.hazeMax, 0.0f, 1.0f);
        ImGui::TreePop();
    }
    return ch;
}

static bool waterEditor(WaterParams& w) {
    bool ch = false;
    ch |= ImGui::Checkbox("Water Enabled", &w.enabled);
    if (!w.enabled) return ch;
    if (ImGui::TreeNode("Surface")) {
        ch |= colorEdit3("Water Color", w.color);
        ch |= colorEdit3("Underwater Tint", w.underwaterTint);
        ch |= colorEdit3("Glow", w.glow);
        ch |= sliderF("Water Level", w.level, -30.0f, 30.0f, "%.1f");
        ch |= sliderF("Reflectivity", w.reflectivity, 0.0f, 1.0f);
        ch |= sliderF("Transparency", w.transparency, 0.0f, 1.0f);
        ch |= sliderF("Depth Absorption", w.depthAbsorb, 0.0f, 1.0f);
        ch |= sliderF("Specular", w.specular, 0.0f, 3.0f);
        ch |= sliderF("Shininess", w.shininess, 4.0f, 500.0f, "%.0f");
        ImGui::TreePop();
    }
    if (ImGui::TreeNode("Ripples")) {
        ch |= sliderF("Ripple Scale", w.rippleScale, 0.2f, 3.5f);
        ch |= sliderF("Ripple Amp", w.rippleAmp, 0.0f, 0.35f, "%.3f");
        ch |= sliderF("Ripple Speed", w.rippleSpeed, 0.0f, 5.0f);
        ImGui::TreePop();
    }
    return ch;
}

// ---------------------------------------------------------------------------
// Editor main
// ---------------------------------------------------------------------------
static const char* kPresetNames[8] = {
    "Grand Canyon Sunrise", "Crystal Lake Morning", "Desert Storm",    "Alien Twin Moons",
    "Island Archipelago",   "Frozen Tundra",       "Volcanic Rift",   "Floating Monoliths",
};

static void gpuUploadTexture(GLuint tex, int& texW, int& texH, int w, int h, const std::vector<uint8_t>& rgba) {
    glBindTexture(GL_TEXTURE_2D, tex);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    if (w != texW || h != texH) {
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, rgba.data());
        texW = w;
        texH = h;
    } else {
        glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, w, h, GL_RGBA, GL_UNSIGNED_BYTE, rgba.data());
    }
}

int runEditor(int presetIndex) {
    using Clock = std::chrono::steady_clock;

    if (!glfwInit()) {
        std::fprintf(stderr, "Failed to initialize GLFW\n");
        return 1;
    }
    glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 3);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 3);
    glfwWindowHint(GLFW_OPENGL_PROFILE, GLFW_OPENGL_CORE_PROFILE);
    glfwWindowHint(GLFW_SAMPLES, 0);
    GLFWwindow* window = glfwCreateWindow(1440, 860, "Thryce - Bryce-style Procedural Ray Tracer", nullptr, nullptr);
    const char* glslVersion = "#version 330";
    if (!window) {
        glfwDefaultWindowHints();
        glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 3);
        glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 0);
        window = glfwCreateWindow(1440, 860, "Thryce - Bryce-style Procedural Ray Tracer", nullptr, nullptr);
        glslVersion = "#version 130";
    }
    if (!window) {
        std::fprintf(stderr, "Failed to create OpenGL window\n");
        glfwTerminate();
        return 1;
    }
    glfwMakeContextCurrent(window);
    glfwSwapInterval(1);

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
    ImGui::StyleColorsDark();
    ImGuiStyle& style = ImGui::GetStyle();
    style.WindowRounding = 0.0f;
    style.ChildRounding = 0.0f;
    style.FrameRounding = 3.0f;
    style.GrabRounding = 2.0f;
    style.WindowBorderSize = 0.0f;
    style.Colors[ImGuiCol_WindowBg] = ImVec4(0.085f, 0.090f, 0.105f, 1.0f);
    style.Colors[ImGuiCol_ChildBg] = ImVec4(0.075f, 0.080f, 0.094f, 1.0f);
    style.Colors[ImGuiCol_FrameBg] = ImVec4(0.16f, 0.17f, 0.20f, 1.0f);
    style.Colors[ImGuiCol_FrameBgHovered] = ImVec4(0.24f, 0.22f, 0.20f, 1.0f);
    style.Colors[ImGuiCol_FrameBgActive] = ImVec4(0.32f, 0.24f, 0.16f, 1.0f);
    style.Colors[ImGuiCol_Button] = ImVec4(0.22f, 0.20f, 0.17f, 1.0f);
    style.Colors[ImGuiCol_ButtonHovered] = ImVec4(0.46f, 0.32f, 0.16f, 1.0f);
    style.Colors[ImGuiCol_ButtonActive] = ImVec4(0.64f, 0.40f, 0.15f, 1.0f);
    style.Colors[ImGuiCol_Header] = ImVec4(0.26f, 0.22f, 0.17f, 1.0f);
    style.Colors[ImGuiCol_HeaderHovered] = ImVec4(0.42f, 0.31f, 0.17f, 1.0f);
    style.Colors[ImGuiCol_HeaderActive] = ImVec4(0.55f, 0.38f, 0.16f, 1.0f);
    style.Colors[ImGuiCol_SliderGrab] = ImVec4(0.84f, 0.52f, 0.20f, 1.0f);
    style.Colors[ImGuiCol_SliderGrabActive] = ImVec4(1.00f, 0.68f, 0.30f, 1.0f);
    style.Colors[ImGuiCol_CheckMark] = ImVec4(1.00f, 0.68f, 0.30f, 1.0f);
    style.Colors[ImGuiCol_Text] = ImVec4(0.90f, 0.89f, 0.86f, 1.0f);
    style.Colors[ImGuiCol_PopupBg] = ImVec4(0.08f, 0.085f, 0.10f, 0.96f);

    ImGui_ImplGlfw_InitForOpenGL(window, true);
    ImGui_ImplOpenGL3_Init(glslVersion);

    Scene scene = makePreset(presetIndex);
    int selectedPreset = ((presetIndex % 8) + 8) % 8;
    int selectedPrim = scene.prims.empty() ? -1 : 0;

    // Render / editor settings
    float finalScale = 1.0f;
    int finalSsaa = 2;
    bool idleRefine = true;
    bool animate = false;
    float animTime = 0.0f;
    double lastAnimSubmit = 0.0;
    char sceneFile[256] = "scene.thryce";
    char pngFile[256] = "render.png";
    std::string fileStatus = "Ready";
    uint64_t requestGen = 1;
    bool finalRequested = false;
    bool finalDone = false;
    double lastChange = 0.0;
    bool lastResultFinal = false;
    double lastRtMs = 0.0;
    double lastDitherMs = 0.0;
    int lastRenderW = 0, lastRenderH = 0;
    std::vector<uint16_t> lastImage;

    int lastVpW = 0, lastVpH = 0;
    bool dragPrimActive = false;
    Vec3 dragStartPos;
    Vec3 dragStartHit;
    float dragStartMouseY = 0.0f;
    int dragPrimIndex = -1;
    ImVec2 lmbStartPos(0.0f, 0.0f);
    bool lmbDown = false;

    RenderBridge bridge;
    GLuint tex = 0;
    glGenTextures(1, &tex);
    int texW = 0, texH = 0;

    auto nowSeconds = []() {
        return std::chrono::duration<double>(Clock::now().time_since_epoch()).count();
    };
    double now = nowSeconds();
    lastChange = now - 1.0;

    auto touch = [&]() {
        ++requestGen;
        finalRequested = false;
        finalDone = false;
        lastChange = nowSeconds();
    };

    auto loadPreset = [&](int idx) {
        idx = ((idx % 8) + 8) % 8;
        scene = makePreset(idx);
        selectedPreset = idx;
        selectedPrim = scene.prims.empty() ? -1 : 0;
        finalRequested = false;
        finalDone = false;
        ++requestGen;
        lastChange = nowSeconds();
    };

    auto submitPreview = [&]() {
        if (lastVpW < 8 || lastVpH < 8) return;
        float aspect = (float)lastVpH / (float)lastVpW;
        float ps = 0.42f;
        int pw = std::max(64, (int)((float)lastVpW * ps));
        int ph = std::max(36, (int)((float)pw * aspect));
        BridgeJob job;
        job.scene = scene;
        job.cam = animate ? animatedCamera(scene, animTime) : scene.camera;
        job.width = pw;
        job.height = ph;
        job.ssaa = 1;
        job.time = animate ? animTime : 0.0f;
        job.gen = requestGen;
        job.final = false;
        bridge.submit(std::move(job));
    };

    auto submitFinal = [&]() {
        if (lastVpW < 8 || lastVpH < 8) return;
        float aspect = (float)lastVpH / (float)lastVpW;
        int fw = std::max(128, (int)((float)lastVpW * finalScale));
        if (fw > 1920) fw = 1920;
        int fh = std::max(72, (int)((float)fw * aspect));
        if (fh > 1200) fh = 1200;
        BridgeJob job;
        job.scene = scene;
        job.cam = animate ? animatedCamera(scene, animTime) : scene.camera;
        job.width = fw;
        job.height = fh;
        job.ssaa = std::max(1, std::min(4, finalSsaa));
        job.time = animate ? animTime : 0.0f;
        job.gen = requestGen;
        job.final = true;
        bridge.submit(std::move(job));
    };

    auto refreshTextureFromBridge = [&]() {
        BridgeResult br;
        if (bridge.fetch(br)) {
            if (br.out.width > 0 && br.out.height > 0 && !br.out.rgba8.empty()) {
                gpuUploadTexture(tex, texW, texH, br.out.width, br.out.height, br.out.rgba8);
                lastImage = std::move(br.out.rgb565);
                lastRtMs = br.out.rtMs;
                lastDitherMs = br.out.ditherMs;
                lastRenderW = br.out.width;
                lastRenderH = br.out.height;
                lastResultFinal = br.final;
                if (br.final && br.gen == requestGen) finalDone = true;
            }
        }
    };

    while (!glfwWindowShouldClose(window)) {
        glfwPollEvents();
        now = nowSeconds();

        refreshTextureFromBridge();

        ImGui_ImplOpenGL3_NewFrame();
        ImGui_ImplGlfw_NewFrame();
        ImGui::NewFrame();

        bool anyChange = false;
        bool animStep = false;
        bool requestRefineNow = false;

        ImVec2 displaySize = io.DisplaySize;
        ImGui::SetNextWindowPos(ImVec2(0.0f, 0.0f));
        ImGui::SetNextWindowSize(displaySize);
        ImGui::Begin("ThryceMain", nullptr,
                     ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove |
                         ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoSavedSettings |
                         ImGuiWindowFlags_MenuBar | ImGuiWindowFlags_NoBringToFrontOnFocus);

        if (ImGui::BeginMenuBar()) {
            if (ImGui::BeginMenu("Presets")) {
                for (int i = 0; i < 8; ++i) {
                    char label[96];
                    std::snprintf(label, sizeof(label), "%d  %s", i, kPresetNames[i]);
                    if (ImGui::MenuItem(label, nullptr, selectedPreset == i)) {
                        loadPreset(i);
                        anyChange = true;
                    }
                }
                ImGui::EndMenu();
            }
            if (ImGui::BeginMenu("Render")) {
                if (ImGui::MenuItem("Refine Now")) requestRefineNow = true;
                if (ImGui::MenuItem("Animate Water/Sky/Camera", nullptr, animate)) {
                    animate = !animate;
                    lastAnimSubmit = now;
                    anyChange = true;
                }
                if (ImGui::MenuItem("Clear Pending")) {
                    requestGen++;
                    finalRequested = false;
                    finalDone = false;
                }
                ImGui::EndMenu();
            }
            if (ImGui::BeginMenu("Help")) {
                ImGui::MenuItem("LMB drag: orbit camera", nullptr, false, false);
                ImGui::MenuItem("RMB/MMB drag: pan camera", nullptr, false, false);
                ImGui::MenuItem("Wheel: dolly in/out", nullptr, false, false);
                ImGui::MenuItem("WASD / QE: fly navigation", nullptr, false, false);
                ImGui::MenuItem("Alt+drag: move selected primitive", nullptr, false, false);
                ImGui::MenuItem("Alt+Shift+drag: move vertically", nullptr, false, false);
                ImGui::EndMenu();
            }
            ImGui::TextColored(ImVec4(1.0f, 0.66f, 0.28f, 1.0f), "  THRYCE  //  1990s procedural ray tracer");
            ImGui::EndMenuBar();
        }

        const float panelWidth = 392.0f;
        ImGui::BeginChild("ControlPanel", ImVec2(panelWidth, 0.0f), ImGuiChildFlags_Borders);

        // -------------------- Presets --------------------
        if (ImGui::CollapsingHeader("Showcase Presets", ImGuiTreeNodeFlags_DefaultOpen)) {
            static const char* comboItems =
                "0  Grand Canyon Sunrise\0" "1  Crystal Lake Morning\0" "2  Desert Storm\0" "3  Alien Twin Moons\0"
                "4  Island Archipelago\0" "5  Frozen Tundra\0" "6  Volcanic Rift\0" "7  Floating Monoliths\0";
            int comboIdx = selectedPreset;
            if (ImGui::Combo("Preset", &comboIdx, comboItems)) {
                loadPreset(comboIdx);
                anyChange = true;
            }
            if (ImGui::Button("Previous")) {
                loadPreset(selectedPreset - 1);
                anyChange = true;
            }
            ImGui::SameLine();
            if (ImGui::Button("Next")) {
                loadPreset(selectedPreset + 1);
                anyChange = true;
            }
            ImGui::SameLine();
            if (ImGui::Button("Reload Preset")) {
                loadPreset(selectedPreset);
                anyChange = true;
            }
            ImGui::TextDisabled("Scene: %s", scene.name.c_str());
        }

        // -------------------- Scene / Primitives list --------------------
        if (ImGui::CollapsingHeader("Scene Objects & CSG", ImGuiTreeNodeFlags_DefaultOpen)) {
            if (ImGui::Button("+ Sphere")) {
                int maxG = -1;
                for (const auto& p : scene.prims) {
                    if (p.group > maxG) maxG = p.group;
                }
                Primitive np;
                np.type = PrimType::Sphere;
                np.group = maxG + 1;
                np.op = PrimOp::Add;
                np.pos = {scene.camera.target.x + 3.0f, scene.camera.target.y + 3.0f, scene.camera.target.z};
                np.scale = {5.0f, 5.0f, 5.0f};
                np.name = "New Sphere";
                np.mat.color1 = {0.65f, 0.45f, 0.26f};
                np.mat.color2 = {0.26f, 0.16f, 0.08f};
                np.mat.tex = (int)TexType::Marble;
                np.mat.texScale = 0.10f;
                scene.prims.push_back(np);
                selectedPrim = (int)scene.prims.size() - 1;
                anyChange = true;
            }
            ImGui::SameLine();
            if (ImGui::Button("+ Box")) {
                int maxG = -1;
                for (const auto& p : scene.prims) {
                    if (p.group > maxG) maxG = p.group;
                }
                Primitive np;
                np.type = PrimType::Box;
                np.group = maxG + 1;
                np.pos = {scene.camera.target.x + 3.0f, scene.camera.target.y + 4.0f, scene.camera.target.z};
                np.scale = {4.0f, 6.0f, 4.0f};
                np.name = "New Box";
                np.mat.color1 = {0.60f, 0.52f, 0.40f};
                np.mat.color2 = {0.26f, 0.22f, 0.16f};
                np.mat.tex = (int)TexType::Strata;
                scene.prims.push_back(np);
                selectedPrim = (int)scene.prims.size() - 1;
                anyChange = true;
            }
            ImGui::SameLine();
            if (ImGui::Button("+ Cyl")) {
                int maxG = -1;
                for (const auto& p : scene.prims) {
                    if (p.group > maxG) maxG = p.group;
                }
                Primitive np;
                np.type = PrimType::Cylinder;
                np.group = maxG + 1;
                np.pos = {scene.camera.target.x + 3.0f, scene.camera.target.y + 5.0f, scene.camera.target.z};
                np.scale = {3.5f, 8.0f, 3.5f};
                np.name = "New Cylinder";
                np.mat.color1 = {0.62f, 0.38f, 0.20f};
                np.mat.color2 = {0.24f, 0.13f, 0.06f};
                np.mat.tex = (int)TexType::Marble;
                scene.prims.push_back(np);
                selectedPrim = (int)scene.prims.size() - 1;
                anyChange = true;
            }
            ImGui::SameLine();
            if (ImGui::Button("+ Cone")) {
                int maxG = -1;
                for (const auto& p : scene.prims) {
                    if (p.group > maxG) maxG = p.group;
                }
                Primitive np;
                np.type = PrimType::Cone;
                np.group = maxG + 1;
                np.pos = {scene.camera.target.x + 3.0f, scene.camera.target.y + 6.0f, scene.camera.target.z};
                np.scale = {5.0f, 9.0f, 5.0f};
                np.name = "New Cone";
                np.mat.color1 = {0.58f, 0.42f, 0.23f};
                np.mat.color2 = {0.22f, 0.15f, 0.08f};
                np.mat.tex = (int)TexType::Ridged;
                scene.prims.push_back(np);
                selectedPrim = (int)scene.prims.size() - 1;
                anyChange = true;
            }
            if (selectedPrim >= 0 && selectedPrim < (int)scene.prims.size()) {
                if (ImGui::Button("Duplicate")) {
                    Primitive np = scene.prims[(size_t)selectedPrim];
                    int maxG = -1;
                    for (const auto& p : scene.prims) {
                        if (p.group > maxG) maxG = p.group;
                    }
                    np.group = maxG + 1;
                    np.pos.x += 6.0f;
                    np.name += " Copy";
                    scene.prims.push_back(np);
                    selectedPrim = (int)scene.prims.size() - 1;
                    anyChange = true;
                }
                ImGui::SameLine();
                if (ImGui::Button("Delete")) {
                    scene.prims.erase(scene.prims.begin() + selectedPrim);
                    if (scene.prims.empty())
                        selectedPrim = -1;
                    else if (selectedPrim >= (int)scene.prims.size())
                        selectedPrim = (int)scene.prims.size() - 1;
                    anyChange = true;
                }
            }
            ImGui::Separator();
            for (size_t i = 0; i < scene.prims.size(); ++i) {
                Primitive& p = scene.prims[i];
                ImGui::PushID((int)i);
                char row[160];
                const char* tn = p.type == PrimType::Sphere ? "Sphere" :
                                 (p.type == PrimType::Box ? "Box" : (p.type == PrimType::Cylinder ? "Cyl" : "Cone"));
                const char* on = p.op == PrimOp::Add ? "U" : (p.op == PrimOp::Subtract ? "-" : "&");
                std::snprintf(row, sizeof(row), "%s  [%s %s g%d]", p.name.c_str(), on, tn, p.group);
                if (ImGui::Selectable(row, selectedPrim == (int)i)) selectedPrim = (int)i;
                ImGui::PopID();
            }
            if (scene.prims.empty()) ImGui::TextDisabled("No primitives yet - add one above.");
        }

        // -------------------- Selected primitive --------------------
        if (ImGui::CollapsingHeader("Selected Primitive", ImGuiTreeNodeFlags_DefaultOpen)) {
            if (selectedPrim >= 0 && selectedPrim < (int)scene.prims.size()) {
                Primitive& p = scene.prims[(size_t)selectedPrim];
                anyChange |= ImGui::Checkbox("Visible", &p.visible);
                int type = (int)p.type;
                static const char* typeItems = "Sphere\0Box\0Cylinder\0Cone\0";
                if (ImGui::Combo("Type", &type, typeItems)) {
                    p.type = (PrimType)type;
                    anyChange = true;
                }
                int op = (int)p.op;
                static const char* opItems = "Union (Add)\0Subtract\0Intersect\0";
                if (ImGui::Combo("CSG Operation", &op, opItems)) {
                    p.op = (PrimOp)op;
                    anyChange = true;
                }
                if (ImGui::DragInt("CSG Group", &p.group, 1.0f, 0, 64)) anyChange = true;
                ImGui::TextDisabled("Consecutive same-group primitives combine as CSG.");
                anyChange |= dragVec3("Position", p.pos, 0.15f, -400.0f, 400.0f);
                anyChange |= dragVec3("Rotation (deg)", p.rot, 0.5f, -720.0f, 720.0f);
                if (dragVec3("Scale", p.scale, 0.08f, 0.05f, 150.0f)) {
                    p.scale.x = std::max(0.05f, p.scale.x);
                    p.scale.y = std::max(0.05f, p.scale.y);
                    p.scale.z = std::max(0.05f, p.scale.z);
                    anyChange = true;
                }
                if (ImGui::TreeNodeEx("Material (3D Solid Texture)", ImGuiTreeNodeFlags_DefaultOpen)) {
                    anyChange |= materialEditor(p.mat);
                    ImGui::TreePop();
                }
                if (ImGui::CollapsingHeader("Rename")) {
                    char buf[96];
                    std::snprintf(buf, sizeof(buf), "%s", p.name.c_str());
                    if (ImGui::InputText("Name", buf, sizeof(buf))) {
                        p.name = buf;
                        anyChange = true;
                    }
                }
            } else {
                ImGui::TextDisabled("Select a primitive in the list or click one in the viewport.");
            }
        }

        // -------------------- Terrain --------------------
        if (ImGui::CollapsingHeader("Procedural Terrain (Musgrave)")) {
            anyChange |= terrainEditor(scene.terrain);
        }

        // -------------------- Sky --------------------
        if (ImGui::CollapsingHeader("Sky, Sun, Clouds & Haze")) {
            anyChange |= skyEditor(scene.sky);
        }

        // -------------------- Water --------------------
        if (ImGui::CollapsingHeader("Water & Ripples")) {
            anyChange |= waterEditor(scene.water);
        }

        // -------------------- Camera --------------------
        if (ImGui::CollapsingHeader("Camera & Animation")) {
            anyChange |= dragVec3("Camera Pos", scene.camera.pos, 0.2f, -600.0f, 600.0f);
            anyChange |= dragVec3("Camera Target", scene.camera.target, 0.2f, -600.0f, 600.0f);
            anyChange |= sliderF("Field of View", scene.camera.fov, 10.0f, 120.0f, "%.1f");
            int mode = (int)scene.anim.mode;
            static const char* modeItems = "Turntable\0Flythrough\0";
            if (ImGui::Combo("Anim Mode", &mode, modeItems)) {
                scene.anim.mode = (AnimMode)mode;
                anyChange = true;
            }
            anyChange |= sliderF("Anim Speed", scene.anim.speed, 0.01f, 0.5f, "%.3f");
            if (scene.anim.mode == AnimMode::Turntable) {
                anyChange |= dragVec3("Turntable Center", scene.anim.center, 0.2f, -400.0f, 400.0f);
                anyChange |= sliderF("Turntable Radius", scene.anim.radius, 10.0f, 400.0f, "%.0f");
                anyChange |= sliderF("Anim Height", scene.anim.height, -10.0f, 200.0f, "%.1f");
                anyChange |= sliderF("Anim Bob", scene.anim.bob, 0.0f, 30.0f, "%.1f");
                anyChange |= sliderF("Base Angle", scene.anim.baseAngle, -180.0f, 360.0f, "%.0f");
            } else {
                anyChange |= dragVec3("Flythrough Look Target", scene.anim.lookTarget, 0.2f, -400.0f, 400.0f);
                if (ImGui::Button("Add Path Point")) {
                    scene.anim.path.push_back({0.0f, 40.0f, 0.0f});
                    anyChange = true;
                }
                ImGui::SameLine();
                if (ImGui::Button("Remove Path Point") && !scene.anim.path.empty()) {
                    scene.anim.path.pop_back();
                    anyChange = true;
                }
                for (size_t i = 0; i < scene.anim.path.size(); ++i) {
                    ImGui::PushID((int)i + 1000);
                    char pl[32];
                    std::snprintf(pl, sizeof(pl), "Path %d", (int)i);
                    anyChange |= dragVec3(pl, scene.anim.path[i], 0.3f, -600.0f, 600.0f);
                    ImGui::PopID();
                }
            }
        }

        // -------------------- File I/O --------------------
        if (ImGui::CollapsingHeader("Save / Load")) {
            ImGui::InputText("Scene File", sceneFile, sizeof(sceneFile));
            if (ImGui::Button("Save Scene")) {
                if (saveScene(scene, sceneFile))
                    fileStatus = std::string("Saved ") + sceneFile;
                else
                    fileStatus = "Save failed";
            }
            ImGui::SameLine();
            if (ImGui::Button("Load Scene")) {
                Scene loaded;
                if (loadScene(loaded, sceneFile)) {
                    scene = std::move(loaded);
                    selectedPrim = scene.prims.empty() ? -1 : 0;
                    anyChange = true;
                    fileStatus = std::string("Loaded ") + sceneFile;
                } else {
                    fileStatus = "Load failed";
                }
            }
            ImGui::InputText("PNG File", pngFile, sizeof(pngFile));
            if (ImGui::Button("Save Rendered PNG")) {
                if (!lastImage.empty() && lastRenderW > 0 && lastRenderH > 0) {
                    if (writePNG(pngFile, lastRenderW, lastRenderH, lastImage.data()))
                        fileStatus = std::string("PNG saved: ") + pngFile;
                    else
                        fileStatus = "PNG save failed";
                } else {
                    fileStatus = "Nothing rendered yet";
                }
            }
            ImGui::TextDisabled("%s", fileStatus.c_str());
        }

        // -------------------- Render settings --------------------
        if (ImGui::CollapsingHeader("Render & Quality", ImGuiTreeNodeFlags_DefaultOpen)) {
            anyChange |= sliderF("Final Resolution Scale", finalScale, 0.4f, 1.5f, "%.2f");
            anyChange |= sliderI("Final SSAA (NxN)", finalSsaa, 1, 4);
            anyChange |= ImGui::Checkbox("Idle HQ Refine", &idleRefine);
            if (ImGui::Checkbox("Animate (time)", &animate)) {
                lastAnimSubmit = now;
                anyChange = true;
            }
            if (animate) {
                if (sliderF("Anim Time", animTime, 0.0f, 40.0f, "%.2f")) anyChange = true;
            }
            anyChange |= sliderF("Exposure", scene.exposure, 0.25f, 2.5f, "%.2f");
            anyChange |= sliderI("Max Bounce Depth", scene.maxDepth, 1, 7);
            if (ImGui::Button("Refine Now")) requestRefineNow = true;
            ImGui::SameLine();
            ImGui::TextDisabled("%s", bridge.busy() ? "Renderer busy" : "Renderer idle");
            ImGui::Text("Last: %dx%d %s", lastRenderW, lastRenderH, lastResultFinal ? "(HQ)" : "(preview)");
            if (lastRenderW > 0) {
                ImGui::Text("RT: %.2f ms | Dither: %.2f ms", lastRtMs, lastDitherMs);
            }
        }
        ImGui::EndChild();

        ImGui::SameLine();
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
        ImGui::BeginChild("Viewport", ImVec2(0.0f, 0.0f), ImGuiChildFlags_None,
                          ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);

        ImVec2 vpPos = ImGui::GetCursorScreenPos();
        ImVec2 vpSize = ImGui::GetContentRegionAvail();
        if (vpSize.x < 8.0f) vpSize.x = 8.0f;
        if (vpSize.y < 8.0f) vpSize.y = 8.0f;
        int vpW = (int)vpSize.x;
        int vpH = (int)vpSize.y;
        if (vpW != lastVpW || vpH != lastVpH) {
            lastVpW = vpW;
            lastVpH = vpH;
            anyChange = true;
        }

        ImDrawList* vdl = ImGui::GetWindowDrawList();
        if (texW > 0 && texH > 0) {
            ImGui::Image((ImTextureID)(uintptr_t)tex, vpSize);
        } else {
            ImGui::Dummy(vpSize);
            vdl->AddRectFilled(vpPos, ImVec2(vpPos.x + vpSize.x, vpPos.y + vpSize.y), IM_COL32(18, 20, 26, 255));
            const char* msg = "Rendering first frame...";
            ImVec2 ts = ImGui::CalcTextSize(msg);
            vdl->AddText(ImVec2(vpPos.x + (vpSize.x - ts.x) * 0.5f, vpPos.y + (vpSize.y - ts.y) * 0.5f),
                         IM_COL32(220, 210, 190, 255), msg);
        }

        ImGui::SetCursorScreenPos(vpPos);
        ImGui::InvisibleButton("##viewport_input", vpSize,
                               ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonRight |
                                   ImGuiButtonFlags_MouseButtonMiddle);
        bool hovered = ImGui::IsItemHovered();
        bool active = ImGui::IsItemActive();
        bool over = hovered || active;

        // Viewport navigation / primitive manipulation.
        if (over && !animate) {
            bool alt = io.KeyAlt;
            Vec3 fwd, right, up;
            cameraBasis(scene.camera, fwd, right, up);
            Vec3 offset = scene.camera.pos - scene.camera.target;
            float dist = std::max(1.0f, length(offset));
            float yaw = std::atan2(offset.x, offset.z);
            float pitch = std::asin(clampf(offset.y / dist, -1.0f, 1.0f));

            if (io.MouseWheel != 0.0f && hovered) {
                dist *= std::exp(-io.MouseWheel * 0.14f);
                dist = clampf(dist, 2.0f, 1400.0f);
                Vec3 dir{std::sin(yaw) * std::cos(pitch), std::sin(pitch), std::cos(yaw) * std::cos(pitch)};
                scene.camera.pos = scene.camera.target + dir * dist;
                anyChange = true;
            }

            if (io.MouseDown[0]) {
                if (alt && selectedPrim >= 0 && selectedPrim < (int)scene.prims.size()) {
                    if (!dragPrimActive) {
                        Vec3 ro, rd;
                        mouseRay(scene.camera, vpPos, vpSize, io.MousePos, ro, rd);
                        float py = scene.prims[(size_t)selectedPrim].pos.y;
                        if (std::fabs(rd.y) > 1e-4f) {
                            float tt = (py - ro.y) / rd.y;
                            if (tt > 0.0f) {
                                dragStartHit = ro + rd * tt;
                                dragStartPos = scene.prims[(size_t)selectedPrim].pos;
                                dragStartMouseY = io.MousePos.y;
                                dragPrimActive = true;
                                dragPrimIndex = selectedPrim;
                            }
                        }
                    }
                    if (dragPrimActive && dragPrimIndex == selectedPrim) {
                        Primitive& pr = scene.prims[(size_t)dragPrimIndex];
                        if (io.KeyShift) {
                            pr.pos = dragStartPos;
                            pr.pos.y = dragStartPos.y - (io.MousePos.y - dragStartMouseY) * dist * 0.0022f;
                            anyChange = true;
                        } else {
                            Vec3 ro, rd;
                            mouseRay(scene.camera, vpPos, vpSize, io.MousePos, ro, rd);
                            if (std::fabs(rd.y) > 1e-4f) {
                                float tt = (dragStartPos.y - ro.y) / rd.y;
                                if (tt > 0.0f) {
                                    Vec3 hit = ro + rd * tt;
                                    Vec3 d = hit - dragStartHit;
                                    pr.pos = dragStartPos;
                                    pr.pos.x += d.x;
                                    pr.pos.z += d.z;
                                    anyChange = true;
                                }
                            }
                        }
                    }
                } else if (!alt && (io.MouseDelta.x != 0.0f || io.MouseDelta.y != 0.0f)) {
                    yaw -= io.MouseDelta.x * 0.006f;
                    pitch += io.MouseDelta.y * 0.006f;
                    pitch = clampf(pitch, -1.35f, 1.42f);
                    Vec3 dir{std::sin(yaw) * std::cos(pitch), std::sin(pitch), std::cos(yaw) * std::cos(pitch)};
                    scene.camera.pos = scene.camera.target + dir * dist;
                    anyChange = true;
                }
            } else {
                dragPrimActive = false;
            }

            if ((io.MouseDown[1] || io.MouseDown[2]) && !alt) {
                float s = dist * 0.0013f;
                Vec3 delta = right * (-io.MouseDelta.x * s) + up * (io.MouseDelta.y * s);
                scene.camera.pos += delta;
                scene.camera.target += delta;
                anyChange = true;
            }

            // Fly navigation with WASD/QE.
            if (!io.WantTextInput && !io.KeyAlt) {
                float mvF = (ImGui::IsKeyDown(ImGuiKey_W) ? 1.0f : 0.0f) - (ImGui::IsKeyDown(ImGuiKey_S) ? 1.0f : 0.0f);
                float mvR = (ImGui::IsKeyDown(ImGuiKey_D) ? 1.0f : 0.0f) - (ImGui::IsKeyDown(ImGuiKey_A) ? 1.0f : 0.0f);
                float mvU = (ImGui::IsKeyDown(ImGuiKey_E) ? 1.0f : 0.0f) - (ImGui::IsKeyDown(ImGuiKey_Q) ? 1.0f : 0.0f);
                if (mvF != 0.0f || mvR != 0.0f || mvU != 0.0f) {
                    float dt = clampf((float)io.DeltaTime, 0.0f, 0.05f);
                    float speed = dist * 0.65f * dt * ((io.KeyShift) ? 2.5f : 1.0f);
                    Vec3 fh{fwd.x, 0.0f, fwd.z};
                    if (dot(fh, fh) < 1e-6f) fh = fwd;
                    fh = normalize(fh);
                    Vec3 rh{right.x, 0.0f, right.z};
                    if (dot(rh, rh) < 1e-6f) rh = right;
                    rh = normalize(rh);
                    Vec3 delta = fh * (mvF * speed) + rh * (mvR * speed) + Vec3{0.0f, mvU * speed, 0.0f};
                    scene.camera.pos += delta;
                    scene.camera.target += delta;
                    anyChange = true;
                }
            }

            // Click (no drag) picks a primitive.
            if (hovered && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
                lmbStartPos = io.MousePos;
                lmbDown = true;
            }
            if (lmbDown && ImGui::IsMouseReleased(ImGuiMouseButton_Left)) {
                float dx = io.MousePos.x - lmbStartPos.x;
                float dy = io.MousePos.y - lmbStartPos.y;
                if (!alt && dx * dx + dy * dy < 16.0f) {
                    int picked = pickPrimitive(scene, scene.camera, vpPos, vpSize, io.MousePos);
                    if (picked >= 0) {
                        selectedPrim = picked;
                    }
                }
                lmbDown = false;
            }
        } else {
            dragPrimActive = false;
            if (hovered && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) lmbDown = true;
            if (lmbDown && ImGui::IsMouseReleased(ImGuiMouseButton_Left)) lmbDown = false;
        }

        // Viewport overlay text.
        {
            char l1[192];
            std::snprintf(l1, sizeof(l1), "%s  |  %dx%d %s", scene.name.c_str(), lastRenderW, lastRenderH,
                          lastResultFinal ? "HQ" : "live preview");
            char l2[192];
            if (lastRenderW > 0) {
                std::snprintf(l2, sizeof(l2), "RT: %.2f ms | Dither: %.2f ms%s", lastRtMs, lastDitherMs,
                              finalDone ? "" : "  (refining...)");
            } else {
                std::snprintf(l2, sizeof(l2), "Rendering...");
            }
            const char* hint = "LMB orbit  RMB pan  Wheel zoom  WASD/QE fly  Alt+drag move  Alt+Shift vertical  Click select";
            auto textShadow = [&](const ImVec2& p, ImU32 col, const char* txt) {
                vdl->AddText(ImVec2(p.x + 1.5f, p.y + 1.5f), IM_COL32(0, 0, 0, 190), txt);
                vdl->AddText(p, col, txt);
            };
            textShadow(ImVec2(vpPos.x + 12.0f, vpPos.y + 10.0f), IM_COL32(255, 224, 170, 255), l1);
            textShadow(ImVec2(vpPos.x + 12.0f, vpPos.y + 28.0f), IM_COL32(230, 230, 220, 230), l2);
            if (selectedPrim >= 0 && selectedPrim < (int)scene.prims.size()) {
                char sel[160];
                std::snprintf(sel, sizeof(sel), "Selected: %s", scene.prims[(size_t)selectedPrim].name.c_str());
                textShadow(ImVec2(vpPos.x + 12.0f, vpPos.y + 46.0f), IM_COL32(180, 230, 255, 230), sel);
            }
            ImVec2 hs = ImGui::CalcTextSize(hint);
            textShadow(ImVec2(vpPos.x + 12.0f, vpPos.y + vpSize.y - hs.y - 10.0f), IM_COL32(210, 210, 210, 210),
                       hint);
        }
        ImGui::EndChild();
        ImGui::PopStyleVar();

        ImGui::End();

        // Submit render work.
        if (animate) {
            if (now - lastAnimSubmit > 0.06) {
                float dtA = (float)std::min(0.25, now - lastAnimSubmit);
                lastAnimSubmit = now;
                animTime = std::fmod(animTime + dtA, 40.0f);
                animStep = true;
            }
        }
        if (anyChange || animStep) {
            touch();
            submitPreview();
        }
        if (requestRefineNow) {
            finalRequested = false;
            finalDone = false;
            lastChange = now - 10.0;
            if (!animate) {
                touch();
                submitFinal();
                finalRequested = true;
            }
        } else if (!animate && idleRefine && !finalRequested && !finalDone && lastVpW > 0 &&
                   now - lastChange > 0.30) {
            submitFinal();
            finalRequested = true;
        }

        // Render UI + present.
        ImGui::Render();
        int displayW = 0, displayH = 0;
        glfwGetFramebufferSize(window, &displayW, &displayH);
        glViewport(0, 0, displayW, displayH);
        glClearColor(0.05f, 0.055f, 0.065f, 1.0f);
        glClear(GL_COLOR_BUFFER_BIT);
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
