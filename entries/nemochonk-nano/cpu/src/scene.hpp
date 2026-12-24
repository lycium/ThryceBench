#pragma once

#include "math.hpp"

#include <cstdint>
#include <string>
#include <vector>

namespace thryce {

enum class Primitive : uint8_t { Sphere, Box, Cylinder, Cone, Plane };
enum class Csg : uint8_t { None, Union, Subtract, Intersect };
enum class Pattern : uint8_t { Solid, Perlin, Musgrave, Checker, Stripes };

struct Material {
    Vec3 colorA{0.72f, 0.72f, 0.72f};
    Vec3 colorB{0.25f, 0.25f, 0.25f};
    Pattern pattern = Pattern::Solid;
    float patternScale = 1.0f;
    float patternDetail = 5.0f;
    float patternContrast = 1.0f;
    float bump = 0.0f;
    float specular = 0.25f;
    float shininess = 32.0f;
    float reflectivity = 0.0f;
    float refractivity = 0.0f;
    float ior = 1.5f;
    float emission = 0.0f;
    int seed = 0;
};

struct Object {
    std::string name = "Object";
    Primitive primitive = Primitive::Sphere;
    Csg csg = Csg::None;
    Vec3 position{0.0f, 1.0f, 0.0f};
    Vec3 rotation{0.0f, 0.0f, 0.0f};
    Vec3 scale{1.0f, 1.0f, 1.0f};
    Material material;
    int parent = -1;
    bool enabled = true;
};

struct Terrain {
    bool enabled = true;
    float size = 32.0f;
    float amplitude = 3.0f;
    float baseHeight = -1.5f;
    float scale = 0.12f;
    int octaves = 5;
    int seed = 7;
    bool ridged = true;
    Material material;
};

struct Sky {
    Vec3 zenith{0.08f, 0.25f, 0.65f};
    Vec3 horizon{0.95f, 0.48f, 0.22f};
    Vec3 ground{0.12f, 0.10f, 0.16f};
    Vec3 sunColor{1.0f, 0.72f, 0.38f};
    Vec3 sunDirection = normalize(Vec3{-0.45f, 0.65f, -0.35f});
    float cloudAmount = 0.45f;
    float cloudScale = 0.075f;
    float cloudSpeed = 0.015f;
    float haze = 0.012f;
    float exposure = 1.0f;
    float stars = 0.0f;
    bool clouds = true;
};

struct Water {
    bool enabled = true;
    float level = -0.35f;
    float ripple = 0.08f;
    float frequency = 1.4f;
    float speed = 1.0f;
    Material material;
};

struct Scene {
    std::vector<Object> objects;
    Terrain terrain;
    Sky sky;
    Water water;
    Camera camera;
    uint64_t revision = 1;
    int preset = 0;

    void touch() { ++revision; }
};

constexpr int PRESET_COUNT = 8;
const char* presetName(int index);
Scene makePreset(int index);
Object makeObject(Primitive primitive, const Vec3& position, const Vec3& scale,
                  const Vec3& color, const std::string& name);

bool saveScene(const std::string& path, const Scene& scene);
bool loadScene(const std::string& path, Scene& scene);

} // namespace thryce
