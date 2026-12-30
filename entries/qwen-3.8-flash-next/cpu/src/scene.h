// Thryce - scene model: materials, primitives, CSG, terrain, water, sky, presets
#pragma once
#include "math.h"
#include <string>
#include <vector>

namespace th {

enum TexType : int {
  TEX_SOLID = 0, TEX_CHECKER, TEX_STRIPES, TEX_MARBLE, TEX_GRANITE,
  TEX_WOOD, TEX_CLOUD, TEX_LATTICE, TEX_SPARKLE, TEX_TERRAIN_LAYERS, TEX_COUNT
};
extern const char* kTexNames[TEX_COUNT];

struct Material {
  uint32_t colA = 0xC8C8C8;         // 0xRRGGBB
  uint32_t colB = 0x404040;
  TexType  tex  = TEX_SOLID;
  float    texScale = 1.f;
  float    turb  = 0.5f;   // turbulence amount for marble/granite/wood
  int      oct   = 4;      // noise octaves
  float    diff  = 0.85f;
  float    amb   = 0.15f;
  float    spec  = 0.7f;   // Blinn specular strength (classic, non-PBR)
  float    specPow = 48.f;
  float    refl  = 0.f;    // constant reflectivity (Bryce style, non-Fresnel)
  float    refr  = 0.f;    // refraction amount 0..1
  float    ior   = 1.5f;
  uint32_t refrCol = 0xFFFFFF;
  float    glow  = 0.f;    // emissive
  float    bump  = 0.f;    // bump strength from texture luminance
  float    translucy = 0.f;
  bool     shadow = true;

  bool isGlass() const { return refr > 0.001f; }
};

enum PrimType : int { PRIM_SPHERE = 0, PRIM_BOX, PRIM_PLANE };

struct Object {
  PrimType type = PRIM_SPHERE;
  // world<-local affine; local primitives: sphere r=1, box [-.5,.5]^3, plane y=0 (XZ infinite)
  Vec3 pos {0, 0, 0};
  Vec3 rotDeg {0, 0, 0};
  Vec3 scale {1, 1, 1};
  Material m;
  bool visible = true;
  std::string name;
  int group = -1; // CSG showcase groups settle with a single uniform lift
};

enum CSGOp : int { CSG_UNION = 0, CSG_SUB, CSG_INTER };
struct CSGItem { int a = -1, b = -1; CSGOp op = CSG_UNION; }; // indices into scene.objects (b may be -1)

struct TerrainParams {
  bool  enabled = true;
  float seed = 1.0f;
  float height = 6.f;       // amplitude
  float freq = 0.035f;      // base frequency
  int   oct = 6;
  float ridged = 0.6f;      // 0 fbm .. 1 ridged multifractal
  float exponent = 1.4f;    // shaping: h = pow(n,exponent)
  float offset = 0.f;       // vertical offset
  float warp = 0.35f;       // domain warp amount
  float terrace = 0.f;      // Bryce-style terracing 0..1
  float colorMix = 0.5f;    // 0 = colA everywhere, 1 = full height layers (snow/rock/grass)
  Material m;
  TerrainParams() {
    m.colA = 0x4a7a3a; m.colB = 0x8a8577; m.tex = TEX_TERRAIN_LAYERS; m.spec = 0.15f;
    m.amb = 0.22f; m.oct = 6;
  }
};

struct WaterParams {
  bool  enabled = true;
  float level = -0.2f;
  uint32_t color = 0x1a4a6e;
  uint32_t skyReflect = 0xBFD8EE;
  float  refl = 0.35f;        // constant (non-Fresnel per classic look)
  float  ripple = 0.55f;      // ripple amplitude
  float  rippleScale = 0.6f;
  float  flow = 0.25f;        // animation speed
  float  turbidity = 0.55f;   // absorption in water
  float  ior = 1.333f;
};

struct SkyParams {
  uint32_t zenith = 0x27408B;
  uint32_t horizon = 0xE8B98A;
  uint32_t sunCol = 0xFFF3D0;
  float sunAzimuth = 135.f;   // degrees
  float sunElevation = 14.f;  // degrees
  float sunIntensity = 1.25f;
  float sunSize = 0.0009f;    // angular softness
  float glow = 0.55f;         // atmospheric glow toward sun
  float haze = 0.55f;         // ground haze toward horizon
  float skyAmbient = 0.74f;   // ambient sky light
  uint32_t ambientCol = 0xA9BADB;
  // volumetric clouds
  bool  clouds = true;
  float cloudCover = 0.52f;
  float cloudAlt = 24.f;
  float cloudThick = 9.f;
  float cloudDensity = 1.15f;
  float cloudScale = 0.010f;
  float cloudDrift = 0.35f;
  uint32_t cloudLight = 0xFFFFFF;
  uint32_t cloudDark = 0x5A6B85;
  Vec3 sunDir() const {
    float a = sunAzimuth * (3.14159265f / 180.f), e = sunElevation * (3.14159265f / 180.f);
    return {std::cos(e) * std::cos(a), std::sin(e), std::cos(e) * std::sin(a)};
  }
};

struct Camera {
  Vec3 pos {0.f, 4.5f, 14.f};
  float yaw = 3.14159265f;   // radians; yaw=pi looks toward -Z
  float pitch = -0.08f;
  float fov = 62.f;          // vertical degrees
  Vec3 dir() const {
    float cp = std::cos(pitch);
    return {cp * std::sin(yaw), std::sin(pitch), cp * std::cos(yaw)};
  }
  void lookAt(Vec3 target) {
    Vec3 d = normalize(target - pos);
    pitch = std::asin(clampf(d.y, -1.f, 1.f));
    yaw = std::atan2(d.x, d.z);
  }
};

struct Scene {
  std::vector<Object> objects;
  std::vector<CSGItem> csg;
  TerrainParams terrain;
  WaterParams water;
  SkyParams sky;
  Camera cam;        // saved/loaded with the scene
  float time = 0.f;

  int addObject(Object o) { objects.push_back(std::move(o)); return (int)objects.size() - 1; }
  void clear() { objects.clear(); csg.clear(); }
};

// --- presets -------------------------------------------------------------
int presetCount();
const char* presetName(int i);
void loadPreset(Scene& s, int i);
void presetCamera(int i, Camera& cam);       // nice framing for a preset
Vec3 presetTarget(int i);                     // orbit target for flythroughs

// --- serialization (simple text .thry) ------------------------------------
bool saveScene(const Scene& s, const std::string& path);
bool loadScene(Scene& s, const std::string& path);

} // namespace th
