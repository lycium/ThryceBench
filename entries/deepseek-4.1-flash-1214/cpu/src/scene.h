#pragma once
#include <string>
#include <vector>
#include "math.h"

enum class PrimType : int { Sphere = 0, Box = 1, Cylinder = 2, Cone = 3 };
enum class TexType : int {
  Solid = 0, Checker = 1, Marble = 2, Granite = 3, Wood = 4,
  Clouds = 5, Crystal = 6, Lattice = 7, Sparkle = 8, Stripes = 9, Lava = 10
};

struct Material {
  Vec3 colA{0.8f, 0.8f, 0.8f};
  Vec3 colB{0.2f, 0.2f, 0.25f};
  int tex = 0;
  float texScale = 2.0f;
  float diffuse = 0.85f;
  float ambient = 0.3f;
  float specular = 0.35f;
  float shininess = 40.0f;
  float reflect = 0.0f;
  float refract = 0.0f;
  float ior = 1.5f;
  float glow = 0.0f;
  float bump = 0.0f;
  float translucency = 0.0f;
};

struct Object {
  std::string name = "object";
  PrimType type = PrimType::Sphere;
  Transform xf;
  Material mat;
  int group = 0;
};

struct Group {
  int op = 0;  // 0 union, 1 subtract, 2 intersect
};

struct Terrain {
  bool enabled = true;
  int seed = 17;
  float size = 180.0f;
  float height = 24.0f;
  float freq = 0.013f;
  int octaves = 6;
  float lacunarity = 2.0f;
  float gain = 0.5f;
  float offset = 0.50f;
  float ridged = 0.4f;
  float warp = 0.35f;
  float terrace = 0.0f;
  int terraceSteps = 8;
  float island = 0.5f;
  float islandStart = 0.35f;
  float islandEnd = 0.92f;
  float lakeRadius = 0.0f;
  float lakeDepth = 0.0f;
  float lakeX = 0.0f;
  float lakeZ = 0.0f;
  float texScale = 0.09f;
  Vec3 colLow{0.62f, 0.55f, 0.38f};
  Vec3 colMid{0.24f, 0.34f, 0.18f};
  Vec3 colHigh{0.95f, 0.93f, 0.90f};
  Vec3 colRock{0.36f, 0.31f, 0.29f};
  float grassLine = 0.15f;
  float snowLine = 0.62f;
  float rockSlope = 0.48f;
};

struct Sky {
  Vec3 zenith{0.22f, 0.36f, 0.66f};
  Vec3 horizon{0.95f, 0.66f, 0.42f};
  Vec3 sunColor{1.0f, 0.85f, 0.62f};
  float sunElev = 12.0f;
  float sunAzim = -35.0f;
  float sunSize = 2.0f;
  float sunGlow = 0.55f;
  float haze = 0.0045f;
  float ambient = 0.34f;
  float cloudCoverage = 0.5f;
  float cloudScale = 1.0f;
  float cloudDensity = 1.0f;
  float cloudThickness = 0.5f;
  float cloudSpeed = 0.02f;
  Vec3 cloudLit{1.0f, 0.82f, 0.68f};
  Vec3 cloudShade{0.34f, 0.30f, 0.46f};
  float stars = 0.0f;
};

struct Water {
  bool enabled = true;
  float level = 0.0f;
  Vec3 color{0.08f, 0.15f, 0.22f};
  float reflect = 0.8f;
  float rippleAmp = 0.4f;
  float rippleScale = 0.55f;
  float rippleSpeed = 1.0f;
  float turbidity = 0.10f;
  float specular = 0.8f;
  float glow = 0.0f;
};

struct Camera {
  Vec3 pos{0.0f, 9.0f, 46.0f};
  Vec3 target{0.0f, 5.0f, 0.0f};
  float fov = 52.0f;
};

struct Scene {
  Camera cam;
  Terrain terrain;
  Sky sky;
  Water water;
  std::vector<Group> groups;
  std::vector<Object> objects;
  float exposure = 1.0f;
  int maxDepth = 5;
  int ssaa = 1;
};

constexpr int kPresetCount = 8;
const char* presetName(int idx);
Scene makePreset(int idx);

// Procedural terrain height at world (x,z). Uses the global noise seed, which
// must have been set with nz::seed(terrain.seed) beforehand.
float terrainHeightRaw(const Terrain& t, float x, float z);
Vec3 sunDirection(const Sky& s);

bool saveScene(const Scene& s, const std::string& path);
bool loadScene(Scene& s, const std::string& path);
