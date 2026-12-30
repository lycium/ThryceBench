#include "scene.h"
#include <cctype>
#include <cstdio>
#include <fstream>
#include <iomanip>
#include <sstream>
#include "noise.h"

Vec3 sunDirection(const Sky& s) {
  const float d2r = 3.14159265358979323846f / 180.0f;
  float el = s.sunElev * d2r, az = s.sunAzim * d2r;
  return normalize(Vec3(std::cos(el) * std::sin(az), std::sin(el), std::cos(el) * std::cos(az)));
}

float terrainHeightRaw(const Terrain& t, float wx, float wz) {
  float px = wx * t.freq + 13.7f + float(t.seed) * 0.137f;
  float pz = wz * t.freq - 4.3f - float(t.seed) * 0.071f;
  float w1 = nz::fbm2(px + 4.1f, pz - 2.3f, 3, 2.0f, 0.5f);
  float w2 = nz::fbm2(px - 3.7f, pz + 7.1f, 3, 2.0f, 0.5f);
  float x = px + t.warp * w1;
  float z = pz + t.warp * w2;
  float base = nz::fbm2(x, z, t.octaves, t.lacunarity, t.gain);
  float h = base * 0.82f + 0.5f;
  if (t.ridged > 0.001f) {
    float rid = nz::ridged2(x * 1.07f + 5.2f, z * 1.07f - 3.1f, t.octaves, t.lacunarity, t.gain);
    h = h * (1.0f - t.ridged) + rid * t.ridged;
  }
  if (t.terrace > 0.001f) {
    int steps = t.terraceSteps < 2 ? 2 : t.terraceSteps;
    float s = h * float(steps);
    float f = s - std::floor(s);
    float sm = f * f * (3.0f - 2.0f * f);
    float q = (std::floor(s) + sm) / float(steps);
    h = h * (1.0f - t.terrace) + q * t.terrace;
  }
  if (t.island > 0.001f) {
    float r = std::sqrt(wx * wx + wz * wz) / (t.size * 0.5f);
    float fall = 1.0f - smoothstep(t.islandStart, t.islandEnd, r);
    h *= (1.0f - t.island) + t.island * fall;
  }
  if (t.lakeRadius > 0.01f) {
    float dx = wx - t.lakeX, dz = wz - t.lakeZ;
    float rr = std::sqrt(dx * dx + dz * dz) / t.lakeRadius;
    float bowl = 1.0f - smoothstep(0.50f, 1.0f, rr);
    h -= t.lakeDepth * bowl;
  }
  return (h - t.offset) * t.height * 2.0f;
}

// ------------------------------------------------------------------ presets

namespace {

Material solidMat(Vec3 a, float spec = 0.3f, float shin = 40.0f) {
  Material m;
  m.colA = a;
  m.colB = a * 0.6f;
  m.tex = int(TexType::Solid);
  m.specular = spec;
  m.shininess = shin;
  return m;
}

Material texMat(TexType t, Vec3 a, Vec3 b, float scale, float spec = 0.3f, float shin = 40.0f) {
  Material m;
  m.colA = a;
  m.colB = b;
  m.tex = int(t);
  m.texScale = scale;
  m.specular = spec;
  m.shininess = shin;
  return m;
}

void addObj(Scene& s, const char* name, PrimType type, Vec3 pos, Vec3 scale, const Material& mat,
            int group, Vec3 rot = Vec3(0, 0, 0)) {
  Object o;
  o.name = name;
  o.type = type;
  o.xf.pos = pos;
  o.xf.rot = rot;
  o.xf.scale = scale;
  o.mat = mat;
  o.group = group;
  s.objects.push_back(o);
}

int addGroup(Scene& s, int op) {
  s.groups.push_back(Group{op});
  return int(s.groups.size()) - 1;
}

Scene presetDawnValley() {
  Scene s;
  s.cam = Camera{Vec3(0, 11.5f, 52), Vec3(0, 8.0f, -8), 52.0f};
  Terrain& t = s.terrain;
  t.seed = 17;
  t.size = 200.0f;
  t.height = 42.0f;
  t.freq = 0.0115f;
  t.octaves = 6;
  t.offset = 0.46f;
  t.ridged = 0.48f;
  t.warp = 0.42f;
  t.island = 0.30f;
  t.islandStart = 0.42f;
  t.islandEnd = 0.98f;
  t.lakeRadius = 45.0f;
  t.lakeDepth = 0.60f;
  t.lakeX = 0.0f;
  t.lakeZ = 14.0f;
  t.colLow = Vec3(0.70f, 0.58f, 0.38f);
  t.colMid = Vec3(0.20f, 0.34f, 0.14f);
  t.colHigh = Vec3(0.97f, 0.95f, 0.93f);
  t.colRock = Vec3(0.36f, 0.29f, 0.27f);
  t.grassLine = 0.02f;
  t.snowLine = 0.095f;
  t.rockSlope = 0.50f;
  t.texScale = 0.10f;

  Sky& k = s.sky;
  k.zenith = Vec3(0.20f, 0.28f, 0.62f);
  k.horizon = Vec3(1.0f, 0.58f, 0.32f);
  k.sunColor = Vec3(1.0f, 0.80f, 0.50f);
  k.sunElev = 10.0f;
  k.sunAzim = -32.0f;
  k.sunSize = 2.6f;
  k.sunGlow = 0.85f;
  k.haze = 0.0035f;
  k.ambient = 0.38f;
  k.cloudCoverage = 0.62f;
  k.cloudScale = 1.0f;
  k.cloudDensity = 1.0f;
  k.cloudThickness = 0.64f;
  k.cloudSpeed = 0.02f;
  k.cloudLit = Vec3(1.0f, 0.72f, 0.62f);
  k.cloudShade = Vec3(0.36f, 0.26f, 0.48f);

  Water& w = s.water;
  w.enabled = true;
  w.level = 0.0f;
  w.color = Vec3(0.05f, 0.11f, 0.18f);
  w.reflect = 0.85f;
  w.rippleAmp = 0.45f;
  w.rippleScale = 0.55f;
  w.rippleSpeed = 1.0f;
  w.turbidity = 0.08f;
  w.specular = 1.0f;
  w.glow = 0.0f;

  Material glass = solidMat(Vec3(0.72f, 0.86f, 0.95f), 0.8f, 140.0f);
  glass.tex = int(TexType::Crystal);
  glass.texScale = 1.4f;
  glass.diffuse = 0.25f;
  glass.ambient = 0.18f;
  glass.refract = 0.82f;
  glass.reflect = 0.14f;
  glass.ior = 1.45f;
  int g = addGroup(s, 0);
  addObj(s, "glass_sphere", PrimType::Sphere, Vec3(-7.5f, 4.2f, 6.0f), Vec3(3.6f), glass, g);

  Material gold = texMat(TexType::Checker, Vec3(0.88f, 0.58f, 0.16f), Vec3(0.30f, 0.14f, 0.04f), 2.5f, 0.8f, 70.0f);
  gold.reflect = 0.30f;
  gold.diffuse = 0.8f;
  gold.ambient = 0.24f;
  g = addGroup(s, 0);
  addObj(s, "gold_checker", PrimType::Sphere, Vec3(5.5f, 2.9f, 9.5f), Vec3(2.9f), gold, g);

  Material pearl = texMat(TexType::Marble, Vec3(0.90f, 0.85f, 0.78f), Vec3(0.42f, 0.34f, 0.30f), 2.2f, 0.55f, 90.0f);
  pearl.reflect = 0.18f;
  pearl.ambient = 0.3f;
  g = addGroup(s, 0);
  addObj(s, "pearl", PrimType::Sphere, Vec3(14.5f, 1.7f, 13.0f), Vec3(1.7f), pearl, g);
  return s;
}

Scene presetCrystalShrine() {
  Scene s;
  s.cam = Camera{Vec3(0, 9.0f, 40), Vec3(0, 8.0f, 0), 54.0f};
  Terrain& t = s.terrain;
  t.seed = 33;
  t.size = 190.0f;
  t.height = 25.0f;
  t.freq = 0.0115f;
  t.octaves = 6;
  t.offset = 0.50f;
  t.ridged = 0.5f;
  t.warp = 0.45f;
  t.island = 0.55f;
  t.islandStart = 0.38f;
  t.islandEnd = 0.94f;
  t.lakeRadius = 30.0f;
  t.lakeDepth = 0.45f;
  t.lakeX = 0.0f;
  t.lakeZ = 12.0f;
  t.colLow = Vec3(0.20f, 0.30f, 0.38f);
  t.colMid = Vec3(0.14f, 0.36f, 0.34f);
  t.colHigh = Vec3(0.78f, 0.94f, 0.95f);
  t.colRock = Vec3(0.22f, 0.24f, 0.36f);
  t.snowLine = 0.20f;
  t.rockSlope = 0.5f;

  Sky& k = s.sky;
  k.zenith = Vec3(0.07f, 0.14f, 0.34f);
  k.horizon = Vec3(0.40f, 0.72f, 0.74f);
  k.sunColor = Vec3(0.72f, 0.95f, 1.0f);
  k.sunElev = 16.0f;
  k.sunAzim = 25.0f;
  k.sunSize = 2.0f;
  k.sunGlow = 0.6f;
  k.haze = 0.0045f;
  k.ambient = 0.38f;
  k.cloudCoverage = 0.50f;
  k.cloudScale = 1.05f;
  k.cloudThickness = 0.60f;
  k.cloudSpeed = 0.018f;
  k.cloudLit = Vec3(0.72f, 0.95f, 0.98f);
  k.cloudShade = Vec3(0.16f, 0.24f, 0.42f);
  k.stars = 0.25f;

  Water& w = s.water;
  w.enabled = true;
  w.level = 0.0f;
  w.color = Vec3(0.04f, 0.16f, 0.20f);
  w.reflect = 0.86f;
  w.rippleAmp = 0.30f;
  w.rippleScale = 0.65f;
  w.turbidity = 0.12f;
  w.specular = 0.8f;

  Material stone = texMat(TexType::Granite, Vec3(0.62f, 0.66f, 0.70f), Vec3(0.26f, 0.30f, 0.38f), 2.5f, 0.25f, 24.0f);
  Material carve = texMat(TexType::Marble, Vec3(0.30f, 0.42f, 0.55f), Vec3(0.16f, 0.22f, 0.34f), 1.5f, 0.4f, 50.0f);
  int portal = addGroup(s, 1);
  addObj(s, "shrine_slab", PrimType::Box, Vec3(0, 9.0f, -22.0f), Vec3(5.5f, 7.5f, 1.7f), stone, portal);
  addObj(s, "shrine_cut", PrimType::Cylinder, Vec3(0, 8.0f, -22.0f), Vec3(2.4f, 9.0f, 2.4f), carve, portal);

  Material crystal = solidMat(Vec3(0.55f, 0.90f, 0.96f), 0.9f, 120.0f);
  crystal.tex = int(TexType::Crystal);
  crystal.texScale = 2.0f;
  crystal.diffuse = 0.3f;
  crystal.ambient = 0.2f;
  crystal.refract = 0.6f;
  crystal.reflect = 0.22f;
  crystal.ior = 1.6f;
  crystal.glow = 0.12f;
  int g = addGroup(s, 0);
  addObj(s, "spire_a", PrimType::Cone, Vec3(-14, 2.5f, -8), Vec3(2.4f, 6.5f, 2.4f), crystal, g);
  addObj(s, "spire_b", PrimType::Cone, Vec3(-18.5f, 1.8f, -10), Vec3(1.6f, 4.0f, 1.6f), crystal, g, Vec3(0, 0, -8));
  addObj(s, "spire_c", PrimType::Cone, Vec3(15, 2.2f, -9), Vec3(2.0f, 5.5f, 2.0f), crystal, g, Vec3(0, 0, 7));
  addObj(s, "spire_d", PrimType::Cone, Vec3(20, 1.5f, -12), Vec3(1.3f, 3.4f, 1.3f), crystal, g);
  addObj(s, "orb", PrimType::Sphere, Vec3(6.5f, 4.2f, 3.0f), Vec3(2.6f), crystal, g);
  Material moon = solidMat(Vec3(0.80f, 0.92f, 1.0f), 0.2f, 30.0f);
  moon.ambient = 0.9f;
  moon.glow = 0.5f;
  addObj(s, "moon", PrimType::Sphere, Vec3(-35, 58, -110), Vec3(10.0f), moon, g);
  return s;
}

Scene presetCsgMonolith() {
  Scene s;
  s.cam = Camera{Vec3(14.0f, 12.0f, 42.0f), Vec3(0, 11.0f, -4), 52.0f};
  Terrain& t = s.terrain;
  t.seed = 51;
  t.size = 190.0f;
  t.height = 18.0f;
  t.freq = 0.011f;
  t.octaves = 6;
  t.offset = 0.42f;
  t.ridged = 0.35f;
  t.warp = 0.3f;
  t.terrace = 0.55f;
  t.terraceSteps = 9;
  t.island = 0.32f;
  t.islandStart = 0.40f;
  t.islandEnd = 0.95f;
  t.lakeRadius = 28.0f;
  t.lakeDepth = 0.40f;
  t.lakeX = 0.0f;
  t.lakeZ = 20.0f;
  t.colLow = Vec3(0.78f, 0.50f, 0.28f);
  t.colMid = Vec3(0.64f, 0.34f, 0.18f);
  t.colHigh = Vec3(0.90f, 0.76f, 0.58f);
  t.colRock = Vec3(0.44f, 0.24f, 0.16f);
  t.grassLine = 0.04f;
  t.snowLine = 0.50f;
  t.rockSlope = 0.55f;
  t.texScale = 0.12f;

  Sky& k = s.sky;
  k.zenith = Vec3(0.20f, 0.30f, 0.58f);
  k.horizon = Vec3(0.98f, 0.72f, 0.46f);
  k.sunColor = Vec3(1.0f, 0.86f, 0.62f);
  k.sunElev = 26.0f;
  k.sunAzim = -40.0f;
  k.sunSize = 1.8f;
  k.sunGlow = 0.5f;
  k.haze = 0.0035f;
  k.ambient = 0.38f;
  k.cloudCoverage = 0.50f;
  k.cloudScale = 1.0f;
  k.cloudThickness = 0.62f;
  k.cloudSpeed = 0.016f;
  k.cloudLit = Vec3(1.0f, 0.86f, 0.70f);
  k.cloudShade = Vec3(0.42f, 0.36f, 0.48f);

  Water& w = s.water;
  w.enabled = true;
  w.level = -4.0f;
  w.color = Vec3(0.06f, 0.22f, 0.22f);
  w.reflect = 0.72f;
  w.rippleAmp = 0.28f;
  w.rippleScale = 0.6f;
  w.turbidity = 0.2f;
  w.specular = 0.8f;

  Material sand = texMat(TexType::Granite, Vec3(0.86f, 0.66f, 0.42f), Vec3(0.48f, 0.32f, 0.20f), 1.8f, 0.2f, 20.0f);
  Material cut = texMat(TexType::Checker, Vec3(0.25f, 0.42f, 0.52f), Vec3(0.12f, 0.22f, 0.30f), 2.0f, 0.5f, 60.0f);
  Material gold = texMat(TexType::Marble, Vec3(0.96f, 0.76f, 0.30f), Vec3(0.55f, 0.30f, 0.08f), 1.5f, 0.9f, 90.0f);
  gold.reflect = 0.4f;

  int gBuild = addGroup(s, 0);
  addObj(s, "monolith_base", PrimType::Box, Vec3(0, 8.5f, -6), Vec3(3.6f, 6.2f, 3.2f), sand, gBuild);
  addObj(s, "monolith_orb", PrimType::Sphere, Vec3(0, 18.0f, -6), Vec3(3.0f), sand, gBuild);

  int gCut = addGroup(s, 1);
  addObj(s, "tunnel", PrimType::Cylinder, Vec3(0, 8.6f, -6), Vec3(2.0f, 5.0f, 2.0f), cut, gCut, Vec3(0, 0, 90));
  addObj(s, "bite", PrimType::Sphere, Vec3(3.0f, 12.2f, -4.6f), Vec3(2.2f), cut, gCut);

  int gTop = addGroup(s, 0);
  addObj(s, "cap", PrimType::Cone, Vec3(0, 23.5f, -6), Vec3(2.4f, 3.2f, 2.4f), gold, gTop);

  int gSide = addGroup(s, 0);
  addObj(s, "pillar_l", PrimType::Cylinder, Vec3(-12, 7.0f, -4), Vec3(1.4f, 7.0f, 1.4f), sand, gSide);
  addObj(s, "pillar_r", PrimType::Cylinder, Vec3(12, 6.0f, -9), Vec3(1.2f, 6.0f, 1.2f), sand, gSide);
  Material emerald = texMat(TexType::Crystal, Vec3(0.25f, 0.85f, 0.45f), Vec3(0.05f, 0.30f, 0.18f), 2.0f, 0.8f, 100.0f);
  emerald.refract = 0.7f;
  emerald.reflect = 0.15f;
  emerald.diffuse = 0.3f;
  emerald.ambient = 0.2f;
  addObj(s, "emerald", PrimType::Sphere, Vec3(-7.0f, 13.5f, 3.0f), Vec3(2.0f), emerald, gSide);
  Material ruby = texMat(TexType::Checker, Vec3(0.82f, 0.18f, 0.16f), Vec3(0.34f, 0.06f, 0.06f), 3.0f, 0.8f, 80.0f);
  ruby.reflect = 0.3f;
  addObj(s, "ruby_cube", PrimType::Box, Vec3(9.0f, 12.5f, 3.0f), Vec3(1.7f), ruby, gSide, Vec3(18, 32, 12));
  return s;
}

Scene presetAlienDesert() {
  Scene s;
  s.cam = Camera{Vec3(0, 9.0f, 50), Vec3(0, 7.5f, -8), 54.0f};
  Terrain& t = s.terrain;
  t.seed = 77;
  t.size = 200.0f;
  t.height = 26.0f;
  t.freq = 0.0115f;
  t.octaves = 6;
  t.offset = 0.45f;
  t.ridged = 0.62f;
  t.warp = 0.5f;
  t.terrace = 0.7f;
  t.terraceSteps = 10;
  t.island = 0.30f;
  t.islandStart = 0.42f;
  t.islandEnd = 0.98f;
  t.lakeRadius = 42.0f;
  t.lakeDepth = 0.58f;
  t.lakeX = 0.0f;
  t.lakeZ = 14.0f;
  t.colLow = Vec3(0.72f, 0.30f, 0.16f);
  t.colMid = Vec3(0.56f, 0.20f, 0.12f);
  t.colHigh = Vec3(0.98f, 0.72f, 0.44f);
  t.colRock = Vec3(0.34f, 0.12f, 0.10f);
  t.grassLine = 0.02f;
  t.snowLine = 0.40f;
  t.rockSlope = 0.5f;
  t.texScale = 0.11f;

  Sky& k = s.sky;
  k.zenith = Vec3(0.24f, 0.08f, 0.30f);
  k.horizon = Vec3(1.0f, 0.48f, 0.22f);
  k.sunColor = Vec3(1.0f, 0.72f, 0.42f);
  k.sunElev = 8.0f;
  k.sunAzim = 18.0f;
  k.sunSize = 3.2f;
  k.sunGlow = 0.8f;
  k.haze = 0.006f;
  k.ambient = 0.40f;
  k.cloudCoverage = 0.58f;
  k.cloudScale = 1.1f;
  k.cloudThickness = 0.62f;
  k.cloudSpeed = 0.015f;
  k.cloudLit = Vec3(1.0f, 0.62f, 0.38f);
  k.cloudShade = Vec3(0.34f, 0.14f, 0.30f);
  k.stars = 0.35f;

  Water& w = s.water;
  w.enabled = true;
  w.level = 0.0f;
  w.color = Vec3(0.05f, 0.32f, 0.28f);
  w.reflect = 0.62f;
  w.rippleAmp = 0.22f;
  w.rippleScale = 0.8f;
  w.turbidity = 0.32f;
  w.specular = 1.2f;

  Material metal = texMat(TexType::Lattice, Vec3(0.42f, 0.52f, 0.64f), Vec3(0.12f, 0.16f, 0.24f), 2.2f, 0.9f, 80.0f);
  metal.reflect = 0.45f;
  metal.diffuse = 0.5f;
  metal.ambient = 0.25f;
  int g = addGroup(s, 0);
  addObj(s, "obelisk_a", PrimType::Box, Vec3(-11, 8.0f, 2), Vec3(1.6f, 6.5f, 1.6f), metal, g, Vec3(0, 18, 4));
  addObj(s, "obelisk_b", PrimType::Box, Vec3(11.5f, 7.0f, -1), Vec3(1.3f, 5.5f, 1.3f), metal, g, Vec3(0, -22, -5));
  addObj(s, "obelisk_c", PrimType::Box, Vec3(0.5f, 5.0f, -9), Vec3(1.0f, 3.8f, 1.0f), metal, g, Vec3(6, 40, 0));

  Material glow = solidMat(Vec3(1.0f, 0.45f, 0.12f), 0.4f, 30.0f);
  glow.glow = 1.2f;
  glow.ambient = 0.6f;
  addObj(s, "sun_core", PrimType::Sphere, Vec3(4.5f, 14.0f, -2.0f), Vec3(2.4f), glow, g);
  Material dome = texMat(TexType::Checker, Vec3(0.20f, 0.72f, 0.68f), Vec3(0.08f, 0.22f, 0.28f), 2.8f, 0.7f, 60.0f);
  dome.reflect = 0.25f;
  addObj(s, "alien_dome", PrimType::Sphere, Vec3(-5.0f, 2.4f, 10.0f), Vec3(2.4f), dome, g);
  Material ringRock = texMat(TexType::Granite, Vec3(0.70f, 0.50f, 0.34f), Vec3(0.30f, 0.16f, 0.12f), 2.0f, 0.2f, 20.0f);
  addObj(s, "cone_a", PrimType::Cone, Vec3(17, 4.5f, -6), Vec3(2.4f, 5.0f, 2.4f), ringRock, g);
  addObj(s, "cone_b", PrimType::Cone, Vec3(-17, 4.0f, -7), Vec3(2.0f, 4.5f, 2.0f), ringRock, g);
  return s;
}

Scene presetCheckerSea() {
  Scene s;
  s.cam = Camera{Vec3(0, 9.0f, 48), Vec3(0, 9.0f, -4), 54.0f};
  Terrain& t = s.terrain;
  t.seed = 91;
  t.size = 190.0f;
  t.height = 20.0f;
  t.freq = 0.012f;
  t.octaves = 6;
  t.offset = 0.47f;
  t.ridged = 0.5f;
  t.warp = 0.4f;
  t.island = 0.32f;
  t.islandStart = 0.40f;
  t.islandEnd = 0.95f;
  t.lakeRadius = 36.0f;
  t.lakeDepth = 0.48f;
  t.lakeX = 0.0f;
  t.lakeZ = 15.0f;
  t.colLow = Vec3(0.34f, 0.18f, 0.42f);
  t.colMid = Vec3(0.24f, 0.16f, 0.46f);
  t.colHigh = Vec3(0.86f, 0.74f, 0.96f);
  t.colRock = Vec3(0.16f, 0.10f, 0.28f);
  t.grassLine = 0.03f;
  t.snowLine = 0.22f;
  t.rockSlope = 0.5f;

  Sky& k = s.sky;
  k.zenith = Vec3(0.22f, 0.10f, 0.42f);
  k.horizon = Vec3(0.96f, 0.46f, 0.80f);
  k.sunColor = Vec3(1.0f, 0.78f, 0.90f);
  k.sunElev = 30.0f;
  k.sunAzim = 30.0f;
  k.sunSize = 2.6f;
  k.sunGlow = 0.4f;
  k.haze = 0.0045f;
  k.ambient = 0.44f;
  k.cloudCoverage = 0.58f;
  k.cloudScale = 1.05f;
  k.cloudThickness = 0.60f;
  k.cloudSpeed = 0.025f;
  k.cloudLit = Vec3(1.0f, 0.72f, 0.94f);
  k.cloudShade = Vec3(0.32f, 0.16f, 0.46f);
  k.stars = 0.2f;

  Water& w = s.water;
  w.enabled = true;
  w.level = 0.0f;
  w.color = Vec3(0.10f, 0.18f, 0.38f);
  w.reflect = 0.86f;
  w.rippleAmp = 0.40f;
  w.rippleScale = 0.5f;
  w.turbidity = 0.09f;
  w.specular = 0.8f;

  Material planet = texMat(TexType::Marble, Vec3(0.66f, 0.34f, 0.62f), Vec3(0.24f, 0.12f, 0.34f), 1.2f, 0.35f, 40.0f);
  planet.ambient = 0.5f;
  planet.diffuse = 0.8f;
  int g = addGroup(s, 0);
  float pcx = -46, pcy = 64, pcz = -130;
  addObj(s, "planet", PrimType::Sphere, Vec3(pcx, pcy, pcz), Vec3(20.0f), planet, g);
  Material ringM = texMat(TexType::Stripes, Vec3(0.86f, 0.62f, 0.32f), Vec3(0.42f, 0.26f, 0.18f), 1.5f, 0.4f, 30.0f);
  ringM.ambient = 0.45f;
  for (int i = 0; i < 20; ++i) {
    float a = float(i) * (6.2831853f / 20.0f);
    float rx = std::cos(a) * 33.0f, rz = std::sin(a) * 33.0f;
    float tx = rx * std::cos(0.38f) - rz * std::sin(0.38f);
    float tz = rx * std::sin(0.38f) + rz * std::cos(0.38f);
    float ty = tz * std::sin(0.21f), tz2 = tz * std::cos(0.21f);
    addObj(s, "ring", PrimType::Sphere, Vec3(pcx + tx, pcy + ty, pcz + tz2), Vec3(6.2f, 0.8f, 6.2f), ringM, g, Vec3(0, -float(i) * 10.0f, 0));
  }

  Material chk1 = texMat(TexType::Checker, Vec3(0.95f, 0.95f, 1.0f), Vec3(0.10f, 0.10f, 0.16f), 2.2f, 0.7f, 80.0f);
  chk1.reflect = 0.28f;
  addObj(s, "checker_big", PrimType::Sphere, Vec3(4.0f, 4.8f, 5.0f), Vec3(4.8f), chk1, g);
  Material chk2 = texMat(TexType::Checker, Vec3(0.92f, 0.30f, 0.62f), Vec3(0.16f, 0.10f, 0.32f), 2.0f, 0.8f, 60.0f);
  chk2.reflect = 0.3f;
  addObj(s, "checker_cube", PrimType::Box, Vec3(-10.0f, 4.4f, 4.0f), Vec3(2.6f), chk2, g, Vec3(15, 28, 10));
  Material torusM = solidMat(Vec3(0.55f, 0.85f, 0.95f), 0.9f, 120.0f);
  torusM.tex = int(TexType::Crystal);
  torusM.refract = 0.7f;
  torusM.reflect = 0.2f;
  torusM.diffuse = 0.3f;
  torusM.ambient = 0.25f;
  addObj(s, "glass_orb", PrimType::Sphere, Vec3(11.0f, 2.8f, 9.0f), Vec3(2.8f), torusM, g);
  return s;
}

Scene presetFrozenPeaks() {
  Scene s;
  s.cam = Camera{Vec3(0, 10.5f, 50), Vec3(0, 9.0f, -8), 54.0f};
  Terrain& t = s.terrain;
  t.seed = 113;
  t.size = 200.0f;
  t.height = 30.0f;
  t.freq = 0.0115f;
  t.octaves = 7;
  t.offset = 0.45f;
  t.ridged = 0.62f;
  t.warp = 0.42f;
  t.island = 0.28f;
  t.islandStart = 0.42f;
  t.islandEnd = 0.98f;
  t.lakeRadius = 45.0f;
  t.lakeDepth = 0.62f;
  t.lakeX = 0.0f;
  t.lakeZ = 14.0f;
  t.colLow = Vec3(0.72f, 0.82f, 0.92f);
  t.colMid = Vec3(0.56f, 0.70f, 0.84f);
  t.colHigh = Vec3(0.98f, 0.99f, 1.0f);
  t.colRock = Vec3(0.30f, 0.38f, 0.52f);
  t.grassLine = 0.02f;
  t.snowLine = 0.16f;
  t.rockSlope = 0.56f;
  t.texScale = 0.11f;

  Sky& k = s.sky;
  k.zenith = Vec3(0.12f, 0.30f, 0.68f);
  k.horizon = Vec3(0.78f, 0.88f, 0.98f);
  k.sunColor = Vec3(1.0f, 0.96f, 0.88f);
  k.sunElev = 14.0f;
  k.sunAzim = 42.0f;
  k.sunSize = 2.2f;
  k.sunGlow = 0.55f;
  k.haze = 0.0050f;
  k.ambient = 0.44f;
  k.cloudCoverage = 0.56f;
  k.cloudScale = 1.05f;
  k.cloudThickness = 0.62f;
  k.cloudSpeed = 0.02f;
  k.cloudLit = Vec3(1.0f, 0.98f, 0.96f);
  k.cloudShade = Vec3(0.48f, 0.56f, 0.72f);

  Water& w = s.water;
  w.enabled = true;
  w.level = 0.0f;
  w.color = Vec3(0.10f, 0.24f, 0.36f);
  w.reflect = 0.90f;
  w.rippleAmp = 0.20f;
  w.rippleScale = 0.8f;
  w.rippleSpeed = 0.4f;
  w.turbidity = 0.06f;
  w.specular = 1.0f;

  Material ice = solidMat(Vec3(0.72f, 0.90f, 1.0f), 1.0f, 150.0f);
  ice.tex = int(TexType::Crystal);
  ice.texScale = 1.6f;
  ice.diffuse = 0.3f;
  ice.ambient = 0.3f;
  ice.refract = 0.65f;
  ice.reflect = 0.25f;
  ice.ior = 1.31f;
  int g = addGroup(s, 0);
  addObj(s, "ice_spire_a", PrimType::Cone, Vec3(-8.0f, 5.2f, 6.0f), Vec3(2.4f, 6.0f, 2.4f), ice, g);
  addObj(s, "ice_spire_b", PrimType::Cone, Vec3(-13.5f, 3.6f, 1.0f), Vec3(1.6f, 4.0f, 1.6f), ice, g, Vec3(0, 0, -9));
  addObj(s, "ice_spire_c", PrimType::Cone, Vec3(9.0f, 4.2f, 7.0f), Vec3(2.0f, 5.0f, 2.0f), ice, g, Vec3(0, 0, 8));
  Material snowball = texMat(TexType::Sparkle, Vec3(0.96f, 0.98f, 1.0f), Vec3(0.62f, 0.74f, 0.88f), 3.0f, 0.9f, 100.0f);
  snowball.reflect = 0.2f;
  addObj(s, "ice_orb", PrimType::Sphere, Vec3(2.5f, 4.6f, 10.0f), Vec3(2.8f), snowball, g);
  Material cabin = texMat(TexType::Wood, Vec3(0.52f, 0.32f, 0.18f), Vec3(0.24f, 0.13f, 0.08f), 2.0f, 0.2f, 20.0f);
  addObj(s, "cabin", PrimType::Box, Vec3(-16.0f, 3.4f, 9.0f), Vec3(1.6f, 1.8f, 1.4f), cabin, g, Vec3(0, 24, 0));
  return s;
}

Scene presetCloudKingdom() {
  Scene s;
  s.cam = Camera{Vec3(0, 33.0f, 52), Vec3(0, 24.0f, -4), 56.0f};
  Terrain& t = s.terrain;
  t.seed = 137;
  t.size = 190.0f;
  t.height = 27.0f;
  t.freq = 0.012f;
  t.octaves = 6;
  t.offset = 0.50f;
  t.ridged = 0.42f;
  t.warp = 0.35f;
  t.island = 0.45f;
  t.islandStart = 0.30f;
  t.islandEnd = 0.78f;
  t.colLow = Vec3(0.56f, 0.64f, 0.38f);
  t.colMid = Vec3(0.32f, 0.50f, 0.26f);
  t.colHigh = Vec3(0.94f, 0.92f, 0.86f);
  t.colRock = Vec3(0.50f, 0.42f, 0.34f);
  t.grassLine = 0.03f;
  t.snowLine = 0.38f;
  t.rockSlope = 0.5f;

  Sky& k = s.sky;
  k.zenith = Vec3(0.18f, 0.46f, 0.86f);
  k.horizon = Vec3(0.92f, 0.96f, 1.0f);
  k.sunColor = Vec3(1.0f, 0.95f, 0.78f);
  k.sunElev = 42.0f;
  k.sunAzim = -25.0f;
  k.sunSize = 2.0f;
  k.sunGlow = 0.35f;
  k.haze = 0.0028f;
  k.ambient = 0.48f;
  k.cloudCoverage = 0.60f;
  k.cloudScale = 1.1f;
  k.cloudThickness = 0.66f;
  k.cloudSpeed = 0.03f;
  k.cloudLit = Vec3(1.0f, 0.98f, 0.94f);
  k.cloudShade = Vec3(0.56f, 0.66f, 0.84f);

  Water& w = s.water;
  w.enabled = true;
  w.level = 9.0f;
  w.color = Vec3(0.80f, 0.87f, 0.96f);
  w.reflect = 0.45f;
  w.rippleAmp = 0.30f;
  w.rippleScale = 0.45f;
  w.rippleSpeed = 0.6f;
  w.turbidity = 0.30f;
  w.specular = 0.4f;
  w.glow = 0.12f;

  Material grass = texMat(TexType::Clouds, Vec3(0.42f, 0.62f, 0.26f), Vec3(0.20f, 0.34f, 0.14f), 0.5f, 0.2f, 20.0f);
  Material rock = texMat(TexType::Granite, Vec3(0.56f, 0.48f, 0.40f), Vec3(0.28f, 0.22f, 0.18f), 1.4f, 0.15f, 16.0f);
  int g = addGroup(s, 0);
  for (int i = 0; i < 5; ++i) {
    float fx = -24.0f + i * 12.0f;
    float fy = 22.0f + float((i * 37) % 9) - 4.0f;
    float fz = 4.0f - float((i * 53) % 17);
    float r = 3.6f + float((i * 29) % 5) * 0.5f;
    addObj(s, "isle_top", PrimType::Sphere, Vec3(fx, fy, fz), Vec3(r, r * 0.42f, r), grass, g);
    addObj(s, "isle_rock", PrimType::Cone, Vec3(fx, fy - r * 1.15f, fz), Vec3(r * 0.85f, r * 1.15f, r * 0.85f), rock, g, Vec3(180, 0, 0));
  }
  Material tower = texMat(TexType::Marble, Vec3(0.94f, 0.92f, 0.88f), Vec3(0.66f, 0.62f, 0.58f), 1.5f, 0.5f, 50.0f);
  addObj(s, "sky_tower", PrimType::Cylinder, Vec3(0, 28.0f, 2.0f), Vec3(1.5f, 4.5f, 1.5f), tower, g);
  addObj(s, "sky_cap", PrimType::Cone, Vec3(0, 34.0f, 2.0f), Vec3(2.0f, 2.4f, 2.0f), tower, g);
  Material gold = texMat(TexType::Checker, Vec3(0.95f, 0.78f, 0.30f), Vec3(0.50f, 0.32f, 0.10f), 2.2f, 0.8f, 70.0f);
  gold.reflect = 0.3f;
  addObj(s, "sky_orb", PrimType::Sphere, Vec3(8.0f, 29.0f, 7.0f), Vec3(1.8f), gold, g);
  return s;
}

Scene presetVolcanoNight() {
  Scene s;
  s.cam = Camera{Vec3(0, 10.0f, 50), Vec3(0, 8.0f, -8), 54.0f};
  Terrain& t = s.terrain;
  t.seed = 163;
  t.size = 200.0f;
  t.height = 28.0f;
  t.freq = 0.0115f;
  t.octaves = 6;
  t.offset = 0.45f;
  t.ridged = 0.58f;
  t.warp = 0.45f;
  t.island = 0.30f;
  t.islandStart = 0.42f;
  t.islandEnd = 0.98f;
  t.lakeRadius = 44.0f;
  t.lakeDepth = 0.60f;
  t.lakeX = 0.0f;
  t.lakeZ = 14.0f;
  t.colLow = Vec3(0.95f, 0.32f, 0.06f);
  t.colMid = Vec3(0.34f, 0.22f, 0.20f);
  t.colHigh = Vec3(0.78f, 0.62f, 0.52f);
  t.colRock = Vec3(0.16f, 0.12f, 0.14f);
  t.grassLine = 0.07f;
  t.snowLine = 0.34f;
  t.rockSlope = 0.42f;

  Sky& k = s.sky;
  k.zenith = Vec3(0.02f, 0.02f, 0.07f);
  k.horizon = Vec3(0.58f, 0.12f, 0.05f);
  k.sunColor = Vec3(1.0f, 0.30f, 0.12f);
  k.sunElev = 10.0f;
  k.sunAzim = 155.0f;
  k.sunSize = 2.8f;
  k.sunGlow = 0.9f;
  k.haze = 0.0055f;
  k.ambient = 0.68f;
  k.cloudCoverage = 0.56f;
  k.cloudScale = 1.1f;
  k.cloudThickness = 0.62f;
  k.cloudSpeed = 0.02f;
  k.cloudLit = Vec3(0.78f, 0.22f, 0.10f);
  k.cloudShade = Vec3(0.06f, 0.05f, 0.10f);
  k.stars = 0.9f;

  Water& w = s.water;
  w.enabled = true;
  w.level = 0.0f;
  w.color = Vec3(1.0f, 0.30f, 0.04f);
  w.reflect = 0.42f;
  w.rippleAmp = 0.36f;
  w.rippleScale = 0.45f;
  w.rippleSpeed = 0.6f;
  w.turbidity = 0.2f;
  w.specular = 0.6f;
  w.glow = 1.0f;

  Material obsidian = texMat(TexType::Crystal, Vec3(0.14f, 0.12f, 0.18f), Vec3(0.04f, 0.03f, 0.06f), 1.6f, 0.9f, 90.0f);
  obsidian.reflect = 0.5f;
  obsidian.diffuse = 0.5f;
  obsidian.ambient = 0.25f;
  int g = addGroup(s, 0);
  addObj(s, "obsidian_a", PrimType::Box, Vec3(-10.0f, 8.5f, 1.5f), Vec3(1.8f, 7.0f, 1.8f), obsidian, g, Vec3(0, 20, 0));
  addObj(s, "obsidian_b", PrimType::Box, Vec3(10.5f, 7.0f, -2.0f), Vec3(1.4f, 5.6f, 1.4f), obsidian, g, Vec3(0, -14, 3));
  Material magma = solidMat(Vec3(1.0f, 0.42f, 0.08f), 0.5f, 40.0f);
  magma.glow = 1.6f;
  magma.ambient = 0.7f;
  magma.diffuse = 0.5f;
  addObj(s, "magma_orb", PrimType::Sphere, Vec3(3.5f, 4.4f, 9.0f), Vec3(2.4f), magma, g);
  Material ember = texMat(TexType::Lava, Vec3(1.0f, 0.50f, 0.10f), Vec3(0.16f, 0.06f, 0.05f), 2.2f, 0.3f, 20.0f);
  ember.glow = 0.6f;
  addObj(s, "ember_crystal", PrimType::Cone, Vec3(-17.0f, 4.0f, -4.0f), Vec3(2.2f, 5.0f, 2.2f), ember, g);
  Material smoke = texMat(TexType::Granite, Vec3(0.34f, 0.28f, 0.30f), Vec3(0.10f, 0.08f, 0.12f), 2.0f, 0.1f, 10.0f);
  addObj(s, "ash_ring", PrimType::Sphere, Vec3(14.0f, 2.2f, 12.0f), Vec3(2.0f), smoke, g);
  return s;
}

}  // namespace

const char* presetName(int idx) {
  static const char* names[kPresetCount] = {
      "Dawn Valley", "Crystal Shrine", "CSG Monolith", "Alien Desert",
      "Checker Sea Dream", "Frozen Peaks", "Cloud Kingdom", "Volcano Night"};
  if (idx < 0 || idx >= kPresetCount) idx = 0;
  return names[idx];
}

Scene makePreset(int idx) {
  switch (((idx % kPresetCount) + kPresetCount) % kPresetCount) {
    case 0: return presetDawnValley();
    case 1: return presetCrystalShrine();
    case 2: return presetCsgMonolith();
    case 3: return presetAlienDesert();
    case 4: return presetCheckerSea();
    case 5: return presetFrozenPeaks();
    case 6: return presetCloudKingdom();
    default: return presetVolcanoNight();
  }
}

// --------------------------------------------------------------- save / load

namespace {
std::ostream& wv(std::ostream& o, const Vec3& v) { return o << v.x << ' ' << v.y << ' ' << v.z; }
std::istream& rv(std::istream& i, Vec3& v) { return i >> v.x >> v.y >> v.z; }
std::string safeName(const std::string& s) {
  std::string out;
  for (char c : s) out += (std::isalnum(static_cast<unsigned char>(c)) || c == '_' || c == '-' || c == '.') ? c : '_';
  if (out.empty()) out = "object";
  return out;
}
}  // namespace

bool saveScene(const Scene& s, const std::string& path) {
  std::ofstream o(path);
  if (!o) return false;
  o << std::setprecision(9);
  o << "THRYCE 1\n";
  o << "exposure " << s.exposure << "\n";
  o << "maxdepth " << s.maxDepth << "\n";
  o << "ssaa " << s.ssaa << "\n";
  o << "camera "; wv(o, s.cam.pos) << ' '; wv(o, s.cam.target) << ' ' << s.cam.fov << "\n";
  const Terrain& t = s.terrain;
  o << "terrain " << int(t.enabled) << ' ' << t.seed << ' ' << t.size << ' ' << t.height << ' ' << t.freq << ' '
    << t.octaves << ' ' << t.lacunarity << ' ' << t.gain << ' ' << t.offset << ' ' << t.ridged << ' ' << t.warp
    << ' ' << t.terrace << ' ' << t.terraceSteps << ' ' << t.island << ' ' << t.islandStart << ' ' << t.islandEnd
    << ' ' << t.lakeRadius << ' ' << t.lakeDepth << ' ' << t.lakeX << ' ' << t.lakeZ
    << ' ' << t.texScale << ' ';
  wv(o, t.colLow) << ' '; wv(o, t.colMid) << ' '; wv(o, t.colHigh) << ' '; wv(o, t.colRock);
  o << ' ' << t.grassLine << ' ' << t.snowLine << ' ' << t.rockSlope << "\n";
  const Sky& k = s.sky;
  o << "sky "; wv(o, k.zenith) << ' '; wv(o, k.horizon) << ' '; wv(o, k.sunColor) << ' ' << k.sunElev << ' '
    << k.sunAzim << ' ' << k.sunSize << ' ' << k.sunGlow << ' ' << k.haze << ' ' << k.ambient << ' '
    << k.cloudCoverage << ' ' << k.cloudScale << ' ' << k.cloudDensity << ' ' << k.cloudThickness << ' '
    << k.cloudSpeed << ' '; wv(o, k.cloudLit) << ' '; wv(o, k.cloudShade) << ' ' << k.stars << "\n";
  const Water& w = s.water;
  o << "water " << int(w.enabled) << ' ' << w.level << ' '; wv(o, w.color)
    << ' ' << w.reflect << ' ' << w.rippleAmp << ' ' << w.rippleScale << ' ' << w.rippleSpeed << ' '
    << w.turbidity << ' ' << w.specular << ' ' << w.glow << "\n";
  o << "numgroups " << s.groups.size() << "\n";
  for (const auto& g : s.groups) o << "group " << g.op << "\n";
  o << "numobjects " << s.objects.size() << "\n";
  for (const auto& ob : s.objects) {
    o << "object " << safeName(ob.name) << ' ' << int(ob.type) << ' ' << ob.group << ' ';
    wv(o, ob.xf.pos) << ' '; wv(o, ob.xf.rot) << ' '; wv(o, ob.xf.scale) << " mat ";
    wv(o, ob.mat.colA) << ' '; wv(o, ob.mat.colB) << ' ' << ob.mat.tex << ' ' << ob.mat.texScale << ' '
      << ob.mat.diffuse << ' ' << ob.mat.ambient << ' ' << ob.mat.specular << ' ' << ob.mat.shininess << ' '
      << ob.mat.reflect << ' ' << ob.mat.refract << ' ' << ob.mat.ior << ' ' << ob.mat.glow << ' '
      << ob.mat.bump << ' ' << ob.mat.translucency << "\n";
  }
  return o.good();
}

bool loadScene(Scene& s, const std::string& path) {
  std::ifstream in(path);
  if (!in) return false;
  Scene r;
  std::string tok;
  if (!(in >> tok) || tok != "THRYCE") return false;
  int ver = 0;
  in >> ver;
  if (ver != 1) return false;
  size_t ngroups = 0, nobj = 0;
  while (in >> tok) {
    if (tok == "exposure") in >> r.exposure;
    else if (tok == "maxdepth") in >> r.maxDepth;
    else if (tok == "ssaa") in >> r.ssaa;
    else if (tok == "camera") { rv(in, r.cam.pos); rv(in, r.cam.target); in >> r.cam.fov; }
    else if (tok == "terrain") {
      Terrain& t = r.terrain;
      int en = 1;
      in >> en >> t.seed >> t.size >> t.height >> t.freq >> t.octaves >> t.lacunarity >> t.gain >> t.offset >>
          t.ridged >> t.warp >> t.terrace >> t.terraceSteps >> t.island >> t.islandStart >> t.islandEnd >>
          t.lakeRadius >> t.lakeDepth >> t.lakeX >> t.lakeZ >> t.texScale;
      rv(in, t.colLow); rv(in, t.colMid); rv(in, t.colHigh); rv(in, t.colRock);
      in >> t.grassLine >> t.snowLine >> t.rockSlope;
      t.enabled = en != 0;
    } else if (tok == "sky") {
      Sky& k = r.sky;
      rv(in, k.zenith); rv(in, k.horizon); rv(in, k.sunColor);
      in >> k.sunElev >> k.sunAzim >> k.sunSize >> k.sunGlow >> k.haze >> k.ambient >> k.cloudCoverage >>
          k.cloudScale >> k.cloudDensity >> k.cloudThickness >> k.cloudSpeed;
      rv(in, k.cloudLit); rv(in, k.cloudShade);
      in >> k.stars;
    } else if (tok == "water") {
      Water& w = r.water;
      int en = 1;
      in >> en >> w.level; rv(in, w.color);
      in >> w.reflect >> w.rippleAmp >> w.rippleScale >> w.rippleSpeed >> w.turbidity >> w.specular >> w.glow;
      w.enabled = en != 0;
    } else if (tok == "numgroups") in >> ngroups;
    else if (tok == "group") { Group g; in >> g.op; r.groups.push_back(g); }
    else if (tok == "numobjects") in >> nobj;
    else if (tok == "object") {
      Object ob;
      int ty = 0;
      in >> ob.name >> ty >> ob.group;
      ob.type = PrimType(ty);
      rv(in, ob.xf.pos); rv(in, ob.xf.rot); rv(in, ob.xf.scale);
      std::string mt;
      in >> mt;
      if (mt != "mat") return false;
      rv(in, ob.mat.colA); rv(in, ob.mat.colB);
      in >> ob.mat.tex >> ob.mat.texScale >> ob.mat.diffuse >> ob.mat.ambient >> ob.mat.specular >>
          ob.mat.shininess >> ob.mat.reflect >> ob.mat.refract >> ob.mat.ior >> ob.mat.glow >> ob.mat.bump >>
          ob.mat.translucency;
      r.objects.push_back(ob);
    } else {
      std::string line;
      std::getline(in, line);
    }
    if (!in) return false;
  }
  if (r.groups.size() != ngroups || r.objects.size() != nobj) return false;
  for (auto& ob : r.objects) {
    if (ob.group < 0 || ob.group >= int(r.groups.size())) return false;
    if (int(ob.type) < 0 || int(ob.type) > 3) return false;
    ob.xf.update();
  }
  s = r;
  return true;
}
