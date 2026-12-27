#pragma once

#include "math.h"
#include <string>
#include <vector>

enum class TexType : int {
    Solid = 0,
    Marble = 1,
    Wood = 2,
    Granite = 3,
    Mottled = 4,
    Checker = 5,
    Strata = 6,
    Ridged = 7
};

struct Material {
    Vec3 color1{0.72f, 0.72f, 0.72f};
    Vec3 color2{0.28f, 0.28f, 0.28f};
    int tex = (int)TexType::Solid;
    float texScale = 0.08f;
    float texAmp = 2.5f;
    float texContrast = 1.0f;
    float diffuse = 0.85f;
    float ambient = 0.30f;
    float specular = 0.25f;
    float shininess = 36.0f;
    Vec3 specColor{1.0f, 1.0f, 1.0f};
    float reflectivity = 0.0f;
    Vec3 reflectTint{1.0f, 1.0f, 1.0f};
    float transparency = 0.0f;
    Vec3 refractTint{1.0f, 1.0f, 1.0f};
    float ior = 1.5f;
    Vec3 glow{0.0f, 0.0f, 0.0f};
    float bump = 0.0f;
    float seedOffset = 0.0f;
};

struct TerrainParams {
    bool enabled = true;
    int seed = 7;
    int octaves = 7;
    float frequency = 0.018f;
    float lacunarity = 2.0f;
    float gain = 0.5f;
    float height = 48.0f;
    float offset = 0.34f;
    float ridge = 0.0f;
    float warp = 0.0f;
    float terrace = 0.0f;
    float island = 0.0f;
    float baseLevel = 0.0f;
    int res = 512;
    float extent = 320.0f;
    Vec3 colorLow{0.48f, 0.38f, 0.28f};
    Vec3 colorMid{0.64f, 0.48f, 0.34f};
    Vec3 colorHigh{0.55f, 0.45f, 0.36f};
    Vec3 colorPeak{0.86f, 0.78f, 0.66f};
    float texScale = 0.07f;
    float colorVariation = 0.24f;
    float specular = 0.05f;
    float shininess = 28.0f;
};

struct SkyParams {
    Vec3 zenith{0.12f, 0.30f, 0.58f};
    Vec3 horizon{0.72f, 0.80f, 0.88f};
    Vec3 ground{0.24f, 0.26f, 0.30f};
    Vec3 sunColor{1.0f, 0.92f, 0.78f};
    float sunAzimuth = 200.0f;
    float sunElevation = 28.0f;
    float sunSize = 1.2f;
    float sunGlow = 0.70f;
    float glowPower = 42.0f;
    bool moonEnabled = false;
    float moonAzimuth = 80.0f;
    float moonElevation = 35.0f;
    float moonSize = 4.0f;
    Vec3 moonColor{0.62f, 0.75f, 0.92f};
    Vec3 cloudLight{1.0f, 0.96f, 0.92f};
    Vec3 cloudDark{0.42f, 0.46f, 0.56f};
    bool clouds = true;
    float cloudCover = 0.45f;
    float cloudScale = 1.0f;
    float cloudSharp = 0.25f;
    float cloudSpeed = 0.02f;
    float cloudOpacity = 1.0f;
    int cloudOctaves = 5;
    Vec3 hazeColor{0.70f, 0.76f, 0.84f};
    float hazeDensity = 0.0018f;
    float hazeMax = 0.80f;
    float ambient = 0.36f;
    bool stars = false;
};

struct WaterParams {
    bool enabled = true;
    float level = 0.0f;
    Vec3 color{0.16f, 0.38f, 0.44f};
    float reflectivity = 0.78f;
    float transparency = 0.30f;
    Vec3 underwaterTint{0.55f, 0.82f, 0.86f};
    float rippleScale = 1.0f;
    float rippleAmp = 0.10f;
    float rippleSpeed = 1.0f;
    float specular = 1.0f;
    float shininess = 180.0f;
    float depthAbsorb = 0.10f;
    Vec3 glow{0.0f, 0.0f, 0.0f};
};

struct Camera {
    Vec3 pos{0.0f, 32.0f, 145.0f};
    Vec3 target{0.0f, 10.0f, 0.0f};
    float fov = 55.0f;
};

enum class PrimType : int { Sphere = 0, Box = 1, Cylinder = 2, Cone = 3 };
enum class PrimOp : int { Add = 0, Subtract = 1, Intersect = 2 };

struct Primitive {
    PrimType type = PrimType::Sphere;
    PrimOp op = PrimOp::Add;
    int group = 0;
    bool visible = true;
    Vec3 pos{0.0f, 10.0f, 0.0f};
    Vec3 rot{0.0f, 0.0f, 0.0f};
    Vec3 scale{4.0f, 4.0f, 4.0f};
    Material mat;
    std::string name = "Primitive";
};

enum class AnimMode : int { Turntable = 0, Flythrough = 1 };

struct AnimParams {
    AnimMode mode = AnimMode::Turntable;
    float speed = 0.08f;
    Vec3 center{0.0f, 8.0f, 0.0f};
    float radius = 130.0f;
    float height = 30.0f;
    float bob = 4.0f;
    float baseAngle = 0.0f;
    std::vector<Vec3> path;
    Vec3 lookTarget{0.0f, 12.0f, 0.0f};
};

struct Scene {
    std::string name = "Untitled";
    TerrainParams terrain;
    SkyParams sky;
    WaterParams water;
    Camera camera;
    std::vector<Primitive> prims;
    int maxDepth = 4;
    float exposure = 1.0f;
    AnimParams anim;
};

Vec3 sunDir(const SkyParams& s);
Vec3 moonDir(const SkyParams& s);
Camera animatedCamera(const Scene& s, float time);

Scene makePreset(int index);
bool saveScene(const Scene& s, const std::string& path);
bool loadScene(Scene& s, const std::string& path);
