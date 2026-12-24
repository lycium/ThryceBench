#include "image.hpp"
#include "renderer.hpp"
#include "scene.hpp"

#ifndef __APPLE__
#define GL_GLEXT_PROTOTYPES
#endif
#include <GLFW/glfw3.h>
#include "imgui.h"
#include "backends/imgui_impl_glfw.h"
#include "backends/imgui_impl_opengl3.h"

#include <algorithm>
#include <array>
#include <cerrno>
#include <charconv>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <iomanip>
#include <iostream>
#include <limits>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

namespace {

using namespace thryce;

struct Options {
    bool headless = false;
    int preset = 0;
    int width = 640;
    int height = 360;
    int frames = 1;
    int samples = 1;
    float fps = 30.0f;
    std::string out = "thryce.png";
    std::string loadPath;
    std::string savePath;
};

void printUsage(const char* executable) {
    std::cout << "Thryce - classic CPU procedural scene renderer\n\n"
              << "Usage:\n"
              << "  " << executable << " --headless [--preset 0..7] [--width W] [--height H]\n"
              << "      [--samples 1|4] [--out path.png]\n"
              << "  " << executable << " --headless --frames N --fps F --out directory\n"
              << "  " << executable << " [--load scene.thryce] [--save scene.thryce]\n\n"
              << "Animation frames are written as 0000.png, 0001.png, ...\n";
}

bool parseInt(const char* text, int& value) {
    if (text == nullptr || *text == '\0') {
        return false;
    }
    const char* end = text + std::strlen(text);
    const auto result = std::from_chars(text, end, value);
    return result.ec == std::errc{} && result.ptr == end;
}

bool parseFloat(const char* text, float& value) {
    if (text == nullptr || *text == '\0') {
        return false;
    }
    char* end = nullptr;
    errno = 0;
    value = std::strtof(text, &end);
    return errno == 0 && end != text && *end == '\0' && std::isfinite(value);
}

bool parseOptions(int argc, char** argv, Options& options, bool& help) {
    help = false;
    bool renderOption = false;
    for (int i = 1; i < argc; ++i) {
        const std::string argument = argv[i];
        auto nextValue = [&](const char*& value) -> bool {
            if (i + 1 >= argc) {
                return false;
            }
            value = argv[++i];
            return true;
        };
        if (argument == "--help" || argument == "-h") {
            help = true;
            return true;
        } else if (argument == "--headless") {
            options.headless = true;
        } else if (argument == "--preset") {
            const char* value = nullptr;
            if (!nextValue(value) || !parseInt(value, options.preset) || options.preset < 0
                || options.preset >= PRESET_COUNT) {
                std::cerr << "Invalid preset (expected 0..7).\n";
                return false;
            }
            renderOption = true;
        } else if (argument == "--width" || argument == "--height") {
            const char* value = nullptr;
            int parsed = 0;
            if (!nextValue(value) || !parseInt(value, parsed) || parsed <= 0 || parsed > 8192) {
                std::cerr << "Invalid image dimension.\n";
                return false;
            }
            if (argument == "--width") {
                options.width = parsed;
            } else {
                options.height = parsed;
            }
            renderOption = true;
        } else if (argument == "--out") {
            const char* value = nullptr;
            if (!nextValue(value) || *value == '\0') {
                std::cerr << "--out requires a path.\n";
                return false;
            }
            options.out = value;
            renderOption = true;
        } else if (argument == "--frames") {
            const char* value = nullptr;
            if (!nextValue(value) || !parseInt(value, options.frames) || options.frames <= 0
                || options.frames > 100000) {
                std::cerr << "Invalid frame count.\n";
                return false;
            }
            renderOption = true;
        } else if (argument == "--fps") {
            const char* value = nullptr;
            if (!nextValue(value) || !parseFloat(value, options.fps) || options.fps <= 0.0f) {
                std::cerr << "Invalid frame rate.\n";
                return false;
            }
            renderOption = true;
        } else if (argument == "--samples") {
            const char* value = nullptr;
            if (!nextValue(value) || !parseInt(value, options.samples)
                || (options.samples != 1 && options.samples != 4)) {
                std::cerr << "Samples must be 1 or 4.\n";
                return false;
            }
            renderOption = true;
        } else if (argument == "--load" || argument == "--save") {
            const char* value = nullptr;
            if (!nextValue(value) || *value == '\0') {
                std::cerr << argument << " requires a path.\n";
                return false;
            }
            if (argument == "--load") {
                options.loadPath = value;
            } else {
                options.savePath = value;
            }
            renderOption = true;
        } else {
            std::cerr << "Unknown argument: " << argument << "\n";
            return false;
        }
    }
    options.headless = options.headless || renderOption;
    return true;
}

double median(std::vector<double> values) {
    if (values.empty()) {
        return 0.0;
    }
    std::sort(values.begin(), values.end());
    const size_t middle = values.size() / 2;
    if ((values.size() & 1u) != 0u) {
        return values[middle];
    }
    return (values[middle - 1] + values[middle]) * 0.5;
}

void animationCamera(Scene& scene, float time) {
    scene.camera.target = {std::sin(time * 0.17f) * 0.8f, 1.2f, 0.0f};
    scene.camera.yaw = -1.25f + time * 0.32f;
    scene.camera.pitch = 0.27f + std::sin(time * 0.41f) * 0.06f;
    scene.camera.distance = 13.5f + std::sin(time * 0.23f) * 1.5f;
}

std::filesystem::path sequencePath(const Options& options, int frame) {
    std::filesystem::path directory(options.out);
    std::filesystem::create_directories(directory);
    std::ostringstream name;
    name << std::setw(4) << std::setfill('0') << frame << ".png";
    return directory / name.str();
}

int runHeadless(const Options& options) {
    Scene scene = makePreset(options.preset);
    if (!options.loadPath.empty() && !loadScene(options.loadPath, scene)) {
        std::cerr << "Could not load scene: " << options.loadPath << "\n";
        return 1;
    }
    Renderer renderer(scene);
    const bool sequence = options.frames > 1
                          || !std::filesystem::path(options.out).has_extension();
    const int warmups = sequence ? 2 : 1;
    std::vector<double> renderTimes;
    std::vector<double> ditherTimes;
    renderTimes.reserve(static_cast<size_t>(options.frames));
    ditherTimes.reserve(static_cast<size_t>(options.frames));

    auto drawFrame = [&](int frame, bool save) -> bool {
        const float time = sequence ? static_cast<float>(frame) / options.fps : 0.0f;
        if (sequence) {
            animationCamera(scene, time);
        }
        const auto renderStart = std::chrono::steady_clock::now();
        RenderImage image = renderer.render(options.width, options.height, options.samples, time);
        const auto renderEnd = std::chrono::steady_clock::now();
        const auto ditherStart = std::chrono::steady_clock::now();
        std::vector<uint16_t> pixels = ditherRGB565(image.pixels, image.width, image.height);
        const auto ditherEnd = std::chrono::steady_clock::now();
        if (pixels.empty()) {
            std::cerr << "Could not allocate the framebuffer.\n";
            return false;
        }
        if (save) {
            const std::filesystem::path path = sequence ? sequencePath(options, frame)
                                                        : std::filesystem::path(options.out);
            const std::filesystem::path parent = path.parent_path();
            if (!parent.empty()) {
                std::filesystem::create_directories(parent);
            }
            if (!writePNG(path.string(), image.width, image.height, pixels)) {
                std::cerr << "Could not write PNG: " << path << "\n";
                return false;
            }
        }
        renderTimes.push_back(std::chrono::duration<double, std::milli>(renderEnd - renderStart).count());
        ditherTimes.push_back(std::chrono::duration<double, std::milli>(ditherEnd - ditherStart).count());
        return true;
    };

    for (int warmup = 0; warmup < warmups; ++warmup) {
        // Warm-up frames are intentionally not timed or written.
        const float time = 0.0f;
        if (sequence) {
            animationCamera(scene, time);
        }
        RenderImage image = renderer.render(options.width, options.height, options.samples, time);
        std::vector<uint16_t> pixels = ditherRGB565(image.pixels, image.width, image.height);
        if (pixels.empty()) {
            std::cerr << "Could not allocate the framebuffer.\n";
            return 1;
        }
    }
    for (int frame = 0; frame < options.frames; ++frame) {
        if (!drawFrame(frame, true)) {
            return 1;
        }
    }
    if (!options.savePath.empty() && !saveScene(options.savePath, scene)) {
        std::cerr << "Could not save scene: " << options.savePath << "\n";
        return 1;
    }
    std::cout << "RT: " << std::fixed << std::setprecision(3) << median(renderTimes)
              << " ms | Dither: " << median(ditherTimes) << " ms\n";
    return 0;
}

struct Presentation {
    GLuint texture = 0;
    GLuint program = 0;
    GLuint vao = 0;
    GLuint buffer = 0;
    int textureWidth = 0;
    int textureHeight = 0;

    static GLuint compileShader(GLenum type, const char* source) {
        const GLuint shader = glCreateShader(type);
        glShaderSource(shader, 1, &source, nullptr);
        glCompileShader(shader);
        GLint compiled = GL_FALSE;
        glGetShaderiv(shader, GL_COMPILE_STATUS, &compiled);
        if (compiled != GL_TRUE) {
            char log[1024]{};
            glGetShaderInfoLog(shader, static_cast<GLsizei>(sizeof(log)), nullptr, log);
            std::cerr << "Shader compilation failed: " << log << "\n";
            glDeleteShader(shader);
            return 0;
        }
        return shader;
    }

    bool initialize() {
        static constexpr char vertexSource[] =
            "#version 330 core\n"
            "layout(location=0) in vec2 aPosition;\n"
            "layout(location=1) in vec2 aUV;\n"
            "out vec2 vUV;\n"
            "void main(){ vUV=aUV; gl_Position=vec4(aPosition,0.0,1.0); }\n";
        static constexpr char fragmentSource[] =
            "#version 330 core\n"
            "in vec2 vUV;\n"
            "uniform sampler2D uTexture;\n"
            "out vec4 fragColor;\n"
            "void main(){ fragColor=vec4(texture(uTexture,vUV).rgb,1.0); }\n";
        const GLuint vertex = compileShader(GL_VERTEX_SHADER, vertexSource);
        const GLuint fragment = compileShader(GL_FRAGMENT_SHADER, fragmentSource);
        if (vertex == 0 || fragment == 0) {
            glDeleteShader(vertex);
            glDeleteShader(fragment);
            return false;
        }
        program = glCreateProgram();
        glAttachShader(program, vertex);
        glAttachShader(program, fragment);
        glLinkProgram(program);
        glDeleteShader(vertex);
        glDeleteShader(fragment);
        GLint linked = GL_FALSE;
        glGetProgramiv(program, GL_LINK_STATUS, &linked);
        if (linked != GL_TRUE) {
            std::cerr << "Could not link the framebuffer shader.\n";
            return false;
        }
        static constexpr float vertices[] = {
            -1.0f, -1.0f, 0.0f, 1.0f, 1.0f, -1.0f, 1.0f, 1.0f,
            -1.0f,  1.0f, 0.0f, 0.0f, 1.0f,  1.0f, 1.0f, 0.0f};
        glGenVertexArrays(1, &vao);
        glGenBuffers(1, &buffer);
        glBindVertexArray(vao);
        glBindBuffer(GL_ARRAY_BUFFER, buffer);
        glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(sizeof(vertices)), vertices, GL_STATIC_DRAW);
        glEnableVertexAttribArray(0);
        glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 4 * sizeof(float), reinterpret_cast<void*>(0));
        glEnableVertexAttribArray(1);
        glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, 4 * sizeof(float), reinterpret_cast<void*>(2 * sizeof(float)));
        glGenTextures(1, &texture);
        glBindTexture(GL_TEXTURE_2D, texture);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
        return true;
    }

    void upload(int width, int height, const std::vector<uint16_t>& pixels) {
        if (pixels.empty()) {
            return;
        }
        glBindTexture(GL_TEXTURE_2D, texture);
        if (width != textureWidth || height != textureHeight) {
            glTexImage2D(GL_TEXTURE_2D, 0, GL_RGB, width, height, 0, GL_RGB,
                         GL_UNSIGNED_SHORT_5_6_5, pixels.data());
            textureWidth = width;
            textureHeight = height;
        } else {
            glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, width, height, GL_RGB,
                            GL_UNSIGNED_SHORT_5_6_5, pixels.data());
        }
    }

    void draw() {
        glDisable(GL_DEPTH_TEST);
        glUseProgram(program);
        glBindVertexArray(vao);
        glActiveTexture(GL_TEXTURE0);
        glBindTexture(GL_TEXTURE_2D, texture);
        glUniform1i(glGetUniformLocation(program, "uTexture"), 0);
        glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
    }

    void shutdown() {
        if (buffer != 0) glDeleteBuffers(1, &buffer);
        if (vao != 0) glDeleteVertexArrays(1, &vao);
        if (texture != 0) glDeleteTextures(1, &texture);
        if (program != 0) glDeleteProgram(program);
    }
};

bool colorEdit(const char* label, Vec3& value) {
    return ImGui::ColorEdit3(label, &value.x);
}

bool vectorEdit(const char* label, Vec3& value, float speed = 0.05f) {
    return ImGui::DragFloat3(label, &value.x, speed);
}

bool patternCombo(const char* label, Pattern& pattern) {
    static constexpr const char* names[] = {"Solid", "Perlin 3D", "Musgrave 3D", "Checker 3D", "Stripes"};
    int current = static_cast<int>(pattern);
    if (ImGui::Combo(label, &current, names, 5)) {
        pattern = static_cast<Pattern>(current);
        return true;
    }
    return false;
}

void materialUI(Material& material, bool& edited) {
    edited |= colorEdit("Color A", material.colorA);
    edited |= colorEdit("Color B", material.colorB);
    edited |= patternCombo("3D texture", material.pattern);
    edited |= ImGui::DragFloat("Texture scale", &material.patternScale, 0.01f, 0.001f, 20.0f);
    edited |= ImGui::DragFloat("Detail / octaves", &material.patternDetail, 0.1f, 1.0f, 8.0f);
    edited |= ImGui::DragFloat("Contrast", &material.patternContrast, 0.01f, 0.0f, 4.0f);
    edited |= ImGui::DragFloat("Bump", &material.bump, 0.005f, 0.0f, 2.0f);
    edited |= ImGui::DragFloat("Specular", &material.specular, 0.01f, 0.0f, 2.0f);
    edited |= ImGui::DragFloat("Shininess", &material.shininess, 0.5f, 1.0f, 256.0f);
    edited |= ImGui::DragFloat("Reflection", &material.reflectivity, 0.01f, 0.0f, 1.0f);
    edited |= ImGui::DragFloat("Refraction", &material.refractivity, 0.01f, 0.0f, 1.0f);
    edited |= ImGui::DragFloat("IOR", &material.ior, 0.01f, 1.001f, 3.0f);
    edited |= ImGui::DragFloat("Emission", &material.emission, 0.01f, 0.0f, 4.0f);
    edited |= ImGui::DragInt("Noise seed", &material.seed, 1.0f, 0, 100000);
}

void addObject(Scene& scene, Primitive primitive, int& selected) {
    const Vec3 color = primitive == Primitive::Sphere ? Vec3{0.75f, 0.22f, 0.10f}
                                                        : Vec3{0.25f, 0.48f, 0.68f};
    Object object = makeObject(primitive, scene.camera.target, {1.0f, 1.0f, 1.0f}, color, "New Object");
    scene.objects.push_back(std::move(object));
    selected = static_cast<int>(scene.objects.size()) - 1;
    scene.touch();
}

void objectInspector(Scene& scene, int& selected, bool& edited) {
    if (ImGui::Button("Add Sphere")) addObject(scene, Primitive::Sphere, selected);
    ImGui::SameLine();
    if (ImGui::Button("Add Box")) addObject(scene, Primitive::Box, selected);
    ImGui::SameLine();
    if (ImGui::Button("Add Cylinder")) addObject(scene, Primitive::Cylinder, selected);
    ImGui::SameLine();
    if (ImGui::Button("Add Cone")) addObject(scene, Primitive::Cone, selected);
    ImGui::SameLine();
    if (ImGui::Button("Add Plane")) addObject(scene, Primitive::Plane, selected);
    if (scene.objects.empty()) {
        ImGui::TextUnformatted("No objects. Add a primitive to begin.");
        return;
    }
    selected = std::clamp(selected, 0, static_cast<int>(scene.objects.size()) - 1);
    for (size_t i = 0; i < scene.objects.size(); ++i) {
        const Object& object = scene.objects[i];
        char label[80];
        std::snprintf(label, sizeof(label), "%s%s##object_%zu", object.name.c_str(), object.enabled ? "" : " [off]", i);
        if (ImGui::Selectable(label, selected == static_cast<int>(i))) {
            selected = static_cast<int>(i);
        }
    }
    Object& object = scene.objects[static_cast<size_t>(selected)];
    if (ImGui::Button("Delete selected")) {
        const int oldParent = object.parent;
        for (Object& child : scene.objects) {
            if (child.parent == selected) {
                child.parent = oldParent;
            }
        }
        object.enabled = false;
        selected = -1;
        edited = true;
        return;
    }
    ImGui::SameLine();
    if (ImGui::Button("Duplicate")) {
        Object copy = object;
        copy.name = object.name + " copy";
        copy.parent = -1;
        copy.position.x += 1.0f;
        scene.objects.push_back(std::move(copy));
        selected = static_cast<int>(scene.objects.size()) - 1;
        edited = true;
        return;
    }
    edited |= ImGui::Checkbox("Enabled", &object.enabled);
    static constexpr const char* primitiveNames[] = {"Sphere", "Box", "Cylinder", "Cone", "Plane"};
    int primitive = static_cast<int>(object.primitive);
    if (ImGui::Combo("Primitive", &primitive, primitiveNames, 5)) {
        object.primitive = static_cast<Primitive>(primitive);
        edited = true;
    }
    static constexpr const char* csgNames[] = {"None", "Union", "Subtract", "Intersect"};
    int csg = static_cast<int>(object.csg);
    if (ImGui::Combo("CSG operation", &csg, csgNames, 4)) {
        object.csg = static_cast<Csg>(csg);
        edited = true;
    }
    edited |= vectorEdit("Position", object.position);
    edited |= vectorEdit("Rotation", object.rotation);
    edited |= vectorEdit("Scale", object.scale, 0.02f);
    object.scale.x = std::max(0.001f, std::fabs(object.scale.x));
    object.scale.y = std::max(0.001f, std::fabs(object.scale.y));
    object.scale.z = std::max(0.001f, std::fabs(object.scale.z));

    std::vector<const char*> parentNames;
    parentNames.push_back("Root");
    for (const Object& candidate : scene.objects) {
        parentNames.push_back(candidate.name.c_str());
    }
    int parent = object.parent + 1;
    if (ImGui::Combo("Parent / CSG child", &parent, parentNames.data(), static_cast<int>(parentNames.size()))) {
        object.parent = parent - 1;
        if (object.parent == selected) {
            object.parent = -1;
        }
        edited = true;
    }
    ImGui::Separator();
    ImGui::TextUnformatted("Whitted material");
    materialUI(object.material, edited);
}

void environmentUI(Scene& scene, bool& edited) {
    if (ImGui::CollapsingHeader("Terrain", ImGuiTreeNodeFlags_DefaultOpen)) {
        edited |= ImGui::Checkbox("Terrain enabled", &scene.terrain.enabled);
        edited |= ImGui::DragFloat("Terrain size", &scene.terrain.size, 0.1f, 2.0f, 200.0f);
        edited |= ImGui::DragFloat("Amplitude", &scene.terrain.amplitude, 0.05f, 0.0f, 30.0f);
        edited |= ImGui::DragFloat("Base height", &scene.terrain.baseHeight, 0.05f, -30.0f, 30.0f);
        edited |= ImGui::DragFloat("Noise scale", &scene.terrain.scale, 0.005f, 0.001f, 2.0f);
        edited |= ImGui::SliderInt("Octaves", &scene.terrain.octaves, 1, 8);
        edited |= ImGui::DragInt("Terrain seed", &scene.terrain.seed, 1.0f, 0, 100000);
        edited |= ImGui::Checkbox("Ridged Musgrave", &scene.terrain.ridged);
        materialUI(scene.terrain.material, edited);
    }
    if (ImGui::CollapsingHeader("Water", ImGuiTreeNodeFlags_DefaultOpen)) {
        edited |= ImGui::Checkbox("Water enabled", &scene.water.enabled);
        edited |= ImGui::DragFloat("Water level", &scene.water.level, 0.02f, -30.0f, 30.0f);
        edited |= ImGui::DragFloat("Ripple", &scene.water.ripple, 0.005f, 0.0f, 1.0f);
        edited |= ImGui::DragFloat("Ripple frequency", &scene.water.frequency, 0.05f, 0.01f, 20.0f);
        edited |= ImGui::DragFloat("Ripple speed", &scene.water.speed, 0.05f, -10.0f, 10.0f);
        materialUI(scene.water.material, edited);
    }
    if (ImGui::CollapsingHeader("Bryce sky", ImGuiTreeNodeFlags_DefaultOpen)) {
        edited |= colorEdit("Zenith", scene.sky.zenith);
        edited |= colorEdit("Horizon", scene.sky.horizon);
        edited |= colorEdit("Ground", scene.sky.ground);
        edited |= colorEdit("Sun color", scene.sky.sunColor);
        edited |= vectorEdit("Sun direction", scene.sky.sunDirection, 0.01f);
        scene.sky.sunDirection = normalize(scene.sky.sunDirection);
        edited |= ImGui::Checkbox("Clouds", &scene.sky.clouds);
        edited |= ImGui::DragFloat("Cloud amount", &scene.sky.cloudAmount, 0.01f, 0.0f, 1.0f);
        edited |= ImGui::DragFloat("Cloud scale", &scene.sky.cloudScale, 0.005f, 0.001f, 2.0f);
        edited |= ImGui::DragFloat("Cloud speed", &scene.sky.cloudSpeed, 0.005f, -2.0f, 2.0f);
        edited |= ImGui::DragFloat("Atmospheric haze", &scene.sky.haze, 0.001f, 0.0f, 0.2f);
        edited |= ImGui::DragFloat("Stars", &scene.sky.stars, 0.01f, 0.0f, 2.0f);
        edited |= ImGui::DragFloat("Exposure", &scene.sky.exposure, 0.01f, 0.05f, 4.0f);
    }
}

int runEditor() {
    if (!glfwInit()) {
        std::cerr << "Could not initialize GLFW.\n";
        return 1;
    }
    glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 3);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 3);
    glfwWindowHint(GLFW_OPENGL_PROFILE, GLFW_OPENGL_CORE_PROFILE);
#ifdef __APPLE__
    glfwWindowHint(GLFW_OPENGL_FORWARD_COMPAT, GLFW_TRUE);
#endif
    GLFWwindow* window = glfwCreateWindow(1280, 800, "Thryce - Classic Procedural Studio", nullptr, nullptr);
    if (window == nullptr) {
        std::cerr << "Could not create an OpenGL window.\n";
        glfwTerminate();
        return 1;
    }
    glfwMakeContextCurrent(window);
    glfwSwapInterval(1);
    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGui::StyleColorsDark();
    ImGui_ImplGlfw_InitForOpenGL(window, true);
    ImGui_ImplOpenGL3_Init("#version 330");
    Presentation presentation;
    if (!presentation.initialize()) {
        ImGui_ImplOpenGL3_Shutdown();
        ImGui_ImplGlfw_Shutdown();
        ImGui::DestroyContext();
        glfwDestroyWindow(window);
        glfwTerminate();
        return 1;
    }

    Scene scene = makePreset(0);
    Renderer renderer(scene);
    int selected = 0;
    int renderWidth = 640;
    int renderHeight = 360;
    int renderScale = 50;
    int samples = 1;
    bool autoRender = true;
    bool dirty = true;
    char scenePath[256] = "thryce_scene.bin";
    std::string status = "Ready - drag the viewport to orbit";
    double lastRender = 0.0;
    double lastDither = 0.0;

    while (!glfwWindowShouldClose(window)) {
        glfwPollEvents();
        ImGui_ImplOpenGL3_NewFrame();
        ImGui_ImplGlfw_NewFrame();
        ImGui::NewFrame();
        ImGuiIO& io = ImGui::GetIO();

        const int actualWidth = std::max(16, renderWidth * renderScale / 100);
        const int actualHeight = std::max(16, renderHeight * renderScale / 100);
        if (autoRender || dirty) {
            const auto renderStart = std::chrono::steady_clock::now();
            RenderImage image = renderer.render(actualWidth, actualHeight, samples, static_cast<float>(glfwGetTime()));
            const auto renderEnd = std::chrono::steady_clock::now();
            const auto ditherStart = std::chrono::steady_clock::now();
            std::vector<uint16_t> pixels = ditherRGB565(image.pixels, image.width, image.height);
            const auto ditherEnd = std::chrono::steady_clock::now();
            presentation.upload(image.width, image.height, pixels);
            lastRender = std::chrono::duration<double, std::milli>(renderEnd - renderStart).count();
            lastDither = std::chrono::duration<double, std::milli>(ditherEnd - ditherStart).count();
            dirty = false;
        }

        bool edited = false;
        bool cameraEdited = false;
        ImGui::SetNextWindowPos(ImVec2(0.0f, 0.0f));
        ImGui::SetNextWindowSize(ImVec2(310.0f, io.DisplaySize.y));
        if (ImGui::Begin("Scene", nullptr, ImGuiWindowFlags_NoCollapse)) {
            ImGui::TextUnformatted("THRYCE / CLASSIC CPU");
            ImGui::Separator();
            static constexpr const char* presetNames[] = {
                "Alpine Dawn", "Desert Monolith", "Crystal Lake", "Storm Forge",
                "Neon Planet", "Jungle Ruins", "Ice Cathedral", "Sunset Canyon"};
            int preset = scene.preset;
            if (ImGui::Combo("Showcase preset", &preset, presetNames, PRESET_COUNT)) {
                scene = makePreset(preset);
                renderer.setScene(scene);
                selected = 0;
                dirty = true;
                status = "Loaded showcase preset";
            }
            ImGui::InputText("Scene file", scenePath, sizeof(scenePath));
            if (ImGui::Button("Save scene")) {
                status = saveScene(scenePath, scene) ? "Scene saved" : "Save failed";
            }
            ImGui::SameLine();
            if (ImGui::Button("Load scene")) {
                Scene loaded;
                if (loadScene(scenePath, loaded)) {
                    scene = std::move(loaded);
                    renderer.setScene(scene);
                    selected = 0;
                    dirty = true;
                    status = "Scene loaded";
                } else {
                    status = "Load failed";
                }
            }
            ImGui::Separator();
            edited |= ImGui::SliderInt("Render width", &renderWidth, 64, 1920);
            edited |= ImGui::SliderInt("Render height", &renderHeight, 64, 1080);
            edited |= ImGui::SliderInt("Resolution scale", &renderScale, 25, 100);
            int sampleChoice = samples == 1 ? 0 : 1;
            static constexpr const char* sampleNames[] = {"1 sample", "4 samples"};
            if (ImGui::Combo("Supersampling", &sampleChoice, sampleNames, 2)) {
                samples = sampleChoice == 0 ? 1 : 4;
                dirty = true;
            }
            edited |= ImGui::Checkbox("Auto render", &autoRender);
            if (ImGui::Button("Render now")) {
                dirty = true;
            }
            ImGui::Separator();
            ImGui::Text("RT: %.2f ms | Dither: %.2f ms", lastRender, lastDither);
            ImGui::TextWrapped("%s", status.c_str());
            ImGui::Separator();
            ImGui::TextUnformatted("Viewport: drag orbit / wheel zoom");
            ImGui::TextUnformatted("WASD move / QE down-up / Shift fast");
        }
        ImGui::End();

        const float centerX = 310.0f;
        const float rightWidth = 330.0f;
        ImGui::SetNextWindowPos(ImVec2(centerX, 0.0f));
        ImGui::SetNextWindowSize(ImVec2(std::max(100.0f, io.DisplaySize.x - centerX - rightWidth), io.DisplaySize.y));
        if (ImGui::Begin("Viewport", nullptr, ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoScrollbar)) {
            ImGui::TextUnformatted("LIVE RGB565 / WHITTED RAY TRACER");
            const ImVec2 available = ImGui::GetContentRegionAvail();
            const ImVec2 imageSize{std::max(16.0f, available.x), std::max(16.0f, available.y - 4.0f)};
            ImGui::Image(static_cast<ImTextureID>(presentation.texture), imageSize);
            const bool hovered = ImGui::IsItemHovered();
            if (hovered && ImGui::IsMouseDragging(ImGuiMouseButton_Left)) {
                scene.camera.yaw -= io.MouseDelta.x * 0.008f;
                scene.camera.pitch = std::clamp(scene.camera.pitch + io.MouseDelta.y * 0.008f, -1.35f, 1.35f);
                cameraEdited = true;
            }
            if (hovered && io.MouseWheel != 0.0f) {
                scene.camera.distance = std::clamp(scene.camera.distance * (1.0f - io.MouseWheel * 0.08f), 2.0f, 100.0f);
                cameraEdited = true;
            }
            if ((hovered || ImGui::IsWindowFocused()) && !io.WantTextInput) {
                const float speed = scene.camera.moveSpeed * io.DeltaTime * (io.KeyShift ? 3.0f : 1.0f);
                const Vec3 forward = normalize(scene.camera.target - scene.camera.position());
                const Vec3 right = normalize(cross(forward, Vec3{0.0f, 1.0f, 0.0f}));
                Vec3 movement;
                if (ImGui::IsKeyDown(ImGuiKey_W)) movement += forward;
                if (ImGui::IsKeyDown(ImGuiKey_S)) movement -= forward;
                if (ImGui::IsKeyDown(ImGuiKey_D)) movement += right;
                if (ImGui::IsKeyDown(ImGuiKey_A)) movement -= right;
                if (ImGui::IsKeyDown(ImGuiKey_E)) movement.y += 1.0f;
                if (ImGui::IsKeyDown(ImGuiKey_Q)) movement.y -= 1.0f;
                if (lengthSquared(movement) > 0.0f) {
                    scene.camera.target += normalize(movement) * speed;
                    cameraEdited = true;
                }
            }
        }
        ImGui::End();

        ImGui::SetNextWindowPos(ImVec2(io.DisplaySize.x - rightWidth, 0.0f));
        ImGui::SetNextWindowSize(ImVec2(rightWidth, io.DisplaySize.y));
        if (ImGui::Begin("Inspector", nullptr, ImGuiWindowFlags_NoCollapse)) {
            objectInspector(scene, selected, edited);
            ImGui::Separator();
            environmentUI(scene, edited);
        }
        ImGui::End();

        if (edited) {
            scene.touch();
            dirty = true;
        }
        if (cameraEdited) {
            dirty = true;
        }
        ImGui::Render();
        int displayWidth = 0;
        int displayHeight = 0;
        glfwGetFramebufferSize(window, &displayWidth, &displayHeight);
        glViewport(0, 0, displayWidth, displayHeight);
        glClearColor(0.025f, 0.025f, 0.035f, 1.0f);
        glClear(GL_COLOR_BUFFER_BIT);
        presentation.draw();
        ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
        glfwSwapBuffers(window);
    }

    presentation.shutdown();
    ImGui_ImplOpenGL3_Shutdown();
    ImGui_ImplGlfw_Shutdown();
    ImGui::DestroyContext();
    glfwDestroyWindow(window);
    glfwTerminate();
    return 0;
}

} // namespace

int main(int argc, char** argv) {
    Options options;
    bool help = false;
    if (!parseOptions(argc, argv, options, help)) {
        printUsage(argv[0]);
        return 2;
    }
    if (help) {
        printUsage(argv[0]);
        return 0;
    }
    try {
        return options.headless ? runHeadless(options) : runEditor();
    } catch (const std::exception& error) {
        std::cerr << "Thryce: " << error.what() << "\n";
        return 1;
    }
}
