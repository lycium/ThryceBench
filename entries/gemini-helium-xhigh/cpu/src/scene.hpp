#pragma once

#include "vec.hpp"

#include <string>
#include <vector>

namespace thryce {

enum class TexPattern : int {
    Solid = 0,
    Checker3D,
    Marble,
    Wood,
    Granite,
    Strata,
    Agate,
    Turbulence,
    Alpine,
    Voronoi,
    Brick,
    Count
};

inline const char* texPatternName(TexPattern p) {
    switch (p) {
        case TexPattern::Solid: return "Solid";
        case TexPattern::Checker3D: return "Checker 3D";
        case TexPattern::Marble: return "Marble";
        case TexPattern::Wood: return "Wood";
        case TexPattern::Granite: return "Granite";
        case TexPattern::Strata: return "Strata";
        case TexPattern::Agate: return "Agate";
        case TexPattern::Turbulence: return "Turbulence";
        case TexPattern::Alpine: return "Alpine Splat";
        case TexPattern::Voronoi: return "Voronoi";
        case TexPattern::Brick: return "Brick";
        default: return "Solid";
    }
}

struct Material {
    std::string name = "Material";
    TexPattern pattern = TexPattern::Solid;
    Vec3 colorA{0.8f, 0.8f, 0.8f};
    Vec3 colorB{0.3f, 0.3f, 0.3f};
    Vec3 colorC{0.95f, 0.95f, 0.95f};
    Vec3 colorD{0.18f, 0.22f, 0.26f};

    float scale = 1.0f;
    int octaves = 4;
    float turb = 1.0f;
    float bumpStrength = 0.0f;
    float bumpFreq = 1.0f;
    bool objectSpace = true;

    // Classic non-PBR Whitted channels (naive sRGB space)
    float ambient = 0.16f;
    float diffuse = 0.78f;
    float specular = 0.35f;
    float shininess = 48.0f;
    Vec3 specColor{1.0f, 1.0f, 1.0f};
    float reflectivity = 0.0f;
    float transparency = 0.0f;
    float ior = 1.5f;
    Vec3 absorbColor{0.95f, 0.98f, 1.0f};
    float emissive = 0.0f;
    bool castShadow = true;

    // Alpine terrain splat parameters (world Y relative to water / normalized)
    float shoreHeight = 0.8f;
    float grassHeight = 9.0f;
    float snowHeight = 17.5f;
    float snowSlope = 0.72f;
};

enum class PrimType : int {
    Sphere = 0,
    Box,
    Cylinder,
    Cone,
    Torus,
    Pyramid,
    Plane,
    Count
};

inline const char* primTypeName(PrimType p) {
    switch (p) {
        case PrimType::Sphere: return "Sphere";
        case PrimType::Box: return "Box";
        case PrimType::Cylinder: return "Cylinder";
        case PrimType::Cone: return "Cone";
        case PrimType::Torus: return "Torus";
        case PrimType::Pyramid: return "Pyramid";
        case PrimType::Plane: return "Plane";
        default: return "Sphere";
    }
}

enum class CSGOp : int {
    Solid = 0,
    Union,
    Intersect,
    Subtract,
    Count
};

inline const char* csgOpName(CSGOp op) {
    switch (op) {
        case CSGOp::Solid: return "Solid";
        case CSGOp::Union: return "Union";
        case CSGOp::Intersect: return "Intersect";
        case CSGOp::Subtract: return "Subtract";
        default: return "Solid";
    }
}

struct SceneNode {
    std::string name = "Object";
    bool visible = true;
    bool isRoot = true;
    bool castShadow = true;
    bool useCutterMat = false;
    CSGOp csgOp = CSGOp::Solid;
    PrimType prim = PrimType::Sphere;
    int materialId = 0;
    float torusMinor = 0.28f;
    int childA = -1;
    int childB = -1;
    Xform xform{};

    // Cached world bounds (recomputed on update)
    AABB bounds{};
    bool unbounded = false;
};

enum class TerrainType : int {
    FBM = 0,
    Ridged,
    Hetero,
    Hybrid,
    Canyon,
    CraterDunes,
    Count
};

inline const char* terrainTypeName(TerrainType t) {
    switch (t) {
        case TerrainType::FBM: return "Perlin fBm";
        case TerrainType::Ridged: return "Ridged Multifractal";
        case TerrainType::Hetero: return "Hetero Terrain";
        case TerrainType::Hybrid: return "Hybrid Multifractal";
        case TerrainType::Canyon: return "Terraced Canyon";
        case TerrainType::CraterDunes: return "Crater & Dunes";
        default: return "Ridged Multifractal";
    }
}

struct TerrainDef {
    bool enabled = true;
    std::string name = "Alpine Range";
    TerrainType type = TerrainType::Ridged;
    uint32_t seed = 42;
    int resolution = 512;
    int octaves = 7;
    float lacunarity = 2.08f;
    float gain = 0.50f;
    float offset = 1.0f;
    float sharpness = 2.1f;
    float terraceSteps = 7.0f;
    int smoothPasses = 1;
    float freq = 2.8f;
    float heightScale = 30.0f;
    float heightOffset = -2.2f;
    float sizeX = 240.0f;
    float sizeZ = 240.0f;
    Vec3 center{0.0f, 0.0f, 38.0f};
    float edgeFalloff = 0.25f;
    float basinRadius = 0.22f;   // 0 = no lake basin carved in foreground/center
    float basinDepth = 8.0f;
    Vec3 basinCenter{0.0f, 0.0f, -18.0f}; // world XZ
    int materialId = 0;
};

struct WaterDef {
    bool enabled = true;
    float level = 0.0f;
    float rippleAmp = 0.045f;
    float rippleFreq = 0.55f;
    float rippleSpeed = 1.1f;
    float reflectivity = 0.36f;
    float angleBoost = 0.48f;
    float transparency = 0.72f;
    float ior = 1.333f;
    Vec3 shallowColor{0.10f, 0.58f, 0.62f};
    Vec3 deepColor{0.04f, 0.14f, 0.32f};
    float depthScale = 0.18f;
    float foamDepth = 0.55f;
    float specular = 1.15f;
    float shininess = 280.0f;
    Vec3 sunColor{1.0f, 0.90f, 0.72f};
};

struct PlanetDef {
    bool enabled = false;
    Vec3 dir{-0.45f, 0.32f, 0.83f};
    float angularRadius = 0.15f;
    Vec3 colorA{0.82f, 0.66f, 0.48f};
    Vec3 colorB{0.44f, 0.30f, 0.26f};
    bool hasRings = true;
    float ringInner = 1.35f;
    float ringOuter = 2.45f;
    Vec3 ringColorA{0.88f, 0.78f, 0.60f};
    Vec3 ringColorB{0.55f, 0.45f, 0.36f};
    float ringTiltDeg = 24.0f;
};

struct SkyDef {
    Vec3 zenithColor{0.09f, 0.20f, 0.48f};
    Vec3 midColor{0.34f, 0.46f, 0.68f};
    Vec3 horizonColor{0.96f, 0.68f, 0.44f};
    Vec3 nadirColor{0.10f, 0.14f, 0.22f};
    float horizonPower = 3.2f;

    Vec3 sunDir{0.28f, 0.19f, 0.94f};
    Vec3 sunColor{1.0f, 0.88f, 0.64f};
    float sunSize = 0.028f;
    float sunGlow = 0.75f;
    float sunGlowPower = 18.0f;

    Vec3 ambientLight{0.28f, 0.32f, 0.44f};
    bool stars = false;
    float starDensity = 0.008f;

    float hazeDensity = 0.0068f;
    Vec3 hazeColor{0.78f, 0.66f, 0.58f};
    float hazeSunBlend = 0.55f;
    float valleyFogDensity = 0.045f;
    float valleyFogHeight = 4.2f;
    float valleyFogFalloff = 0.42f;
    Vec3 valleyFogColor{0.90f, 0.76f, 0.66f};

    bool cloudsEnabled = true;
    float cloudHeight = 140.0f;
    float cloudScale = 0.0042f;
    float cloudCoverage = 0.48f;
    float cloudDensity = 0.92f;
    float cloudSoftness = 0.26f;
    int cloudOctaves = 5;
    float cloudSpeed = 9.0f;
    Vec3 cloudColor{1.0f, 0.92f, 0.80f};
    Vec3 cloudShadowColor{0.30f, 0.34f, 0.50f};
    float cloudShadowDist = 55.0f;

    bool cirrusEnabled = true;
    float cirrusHeight = 250.0f;
    float cirrusScale = 0.0028f;
    float cirrusDensity = 0.38f;
    Vec3 cirrusColor{1.0f, 0.84f, 0.72f};

    PlanetDef planet{};
};

struct PointLight {
    Vec3 pos{0, 10, 0};
    Vec3 color{1, 1, 1};
    float intensity = 0.0f;
    float radius = 40.0f;
    bool castShadow = true;
};

struct Camera {
    Vec3 pos{0.0f, 5.2f, -24.0f};
    Vec3 target{0.0f, 4.0f, 8.0f};
    Vec3 up{0.0f, 1.0f, 0.0f};
    float fovDeg = 46.0f;

    void basis(Vec3& fwd, Vec3& right, Vec3& trueUp) const {
        fwd = normalize(target - pos);
        Vec3 u = up;
        if (std::fabs(dot(fwd, normalize(u))) > 0.995f) u = {0.0f, 0.0f, 1.0f};
        right = normalize(cross(fwd, u));
        trueUp = cross(right, fwd);
    }
};

struct RenderSettings {
    int maxDepth = 5;
    int aaMode = 1;       // 0 = 1x, 1 = Adaptive 4x, 2 = 2x2 SSAA, 3 = 3x3 SSAA
    int ditherMode = 0;   // 0 = RGB565 Blue-Noise ErrDiff, 1 = Ordered BN, 2 = Floyd-Steinberg, 3 = Off (24-bit)
    float blueNoiseStrength = 0.45f;
    float errorDamping = 0.92f;
    bool enableShadows = true;
    bool enableReflections = true;
    bool enableRefractions = true;
    bool enableClouds = true;
    bool enableFog = true;
};

struct Scene {
    std::string name = "Alpine Mirror";
    std::string description;
    int presetId = 0;
    float time = 0.0f;
    float animDuration = 5.0f;

    Camera cam{};
    SkyDef sky{};
    WaterDef water{};
    std::vector<TerrainDef> terrains;
    std::vector<Material> materials;
    std::vector<SceneNode> nodes;
    std::vector<PointLight> pointLights;
    RenderSettings settings{};

    void updateTransforms();
    AABB computeNodeBounds(int idx) const;
    void applyAnimationTime(float tSec);
};

constexpr int kPresetCount = 8;
const char* presetName(int id);
Scene createPreset(int id);
bool saveScene(const Scene& s, const std::string& path);
bool loadScene(const std::string& path, Scene& out);

} // namespace thryce
