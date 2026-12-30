#include "scene.h"
#include "render.h"
#include "noise.h"
#include <cstdio>
#include <cstring>
#include <sstream>

namespace th {

const char* kTexNames[TEX_COUNT] = {
  "Solid", "Checker", "Stripes", "Marble", "Granite",
  "Wood", "Cloud", "Lattice", "Sparkle", "Terrain Layers"
};

// ---------------------------------------------------------------------------
static Object mkObj(PrimType t, Vec3 p, Vec3 s, uint32_t col, TexType tex = TEX_SOLID,
                    std::string name = "") {
  Object o;
  o.type = t; o.pos = p; o.scale = s; o.name = std::move(name);
  o.m.colA = col; o.m.tex = tex;
  return o;
}

void loadPreset(Scene& s, int idx) {
  idx = ((idx % 8) + 8) % 8;
  s.clear();
  s.time = 0.f;
  TerrainParams ter; WaterParams wat; SkyParams sky;
  bool waterOn = true, terrOn = true;

  switch (idx) {
  case 0: { // Dawn Valley - classic Bryce terrain + water
    ter = TerrainParams(); ter.height = 11.5f; ter.freq = 0.028f; ter.oct = 7;
    ter.ridged = 0.5f; ter.exponent = 1.8f; ter.warp = 0.5f; ter.colorMix = 1.f;
    ter.offset = -2.3f;
    waterOn = true; wat.level = 0.55f; wat.color = 0x1d4f74; wat.ripple = 0.6f;
    sky.zenith = 0x1E3A7A; sky.horizon = 0xF2A76B; sky.sunElevation = 9.f; sky.sunAzimuth = 258.f;
    sky.sunCol = 0xFFE0B0; sky.glow = 0.75f; sky.haze = 0.6f; sky.cloudCover = 0.45f;
    sky.sunElevation = 11.f; sky.ambientCol = 0xB8A0A8; sky.skyAmbient = 0.62f;
    Object a = mkObj(PRIM_SPHERE, {-1.4f, 1.2f, 4.5f}, {1.1f, 1.1f, 1.1f}, 0xC03030, TEX_SOLID, "Red Orb");
    a.m.spec = 1.f; a.m.specPow = 90.f; a.m.refl = 0.18f;
    Object b = mkObj(PRIM_BOX, {-3.4f, 1.4f, -1.f}, {2.f, 2.8f, 2.f}, 0xD9C08A, TEX_CHECKER, "Checker Block");
    b.rotDeg = {0, 24.f, 0}; b.m.texScale = 0.5f; b.m.colB = 0x6B4A2E;
    Object c = mkObj(PRIM_SPHERE, {3.6f, 4.4f, 3.f}, {1.5f, 1.5f, 1.5f}, 0xE8E8F0, TEX_SOLID, "Chrome Sphere");
    c.m.refl = 0.85f; c.m.spec = 1.4f; c.m.specPow = 200.f; c.m.diff = 0.25f;
    s.addObject(a); s.addObject(b); s.addObject(c);
    break;
  }
  case 1: { // Crystal Shrine - glass + glow
    ter.height = 5.f; ter.freq = 0.05f; ter.ridged = 0.35f; ter.colorMix = 0.5f;
    ter.m.colA = 0x7d6a55; sky.zenith = 0x0C1440; sky.horizon = 0x7A5B9E; sky.sunElevation = 22.f;
    sky.sunAzimuth = 240.f; sky.cloudCover = 0.3f; sky.haze = 0.4f;
    sky.skyAmbient = 0.95f; sky.ambientCol = 0xAA9EC8;
    Object g1 = mkObj(PRIM_BOX, {0.f, 2.6f, 0.f}, {3.f, 5.f, 1.2f}, 0xBFE8FF, TEX_SOLID, "Glass Slab");
    g1.rotDeg = {0, 30, 0}; g1.m.refr = 0.95f; g1.m.ior = 1.7f; g1.m.spec = 1.6f; g1.m.specPow = 250.f;
    g1.m.refl = 0.12f; g1.m.diff = 0.05f; g1.m.refrCol = 0xCDEFFF; g1.m.shadow = false;
    Object g2 = mkObj(PRIM_BOX, {0.f, 2.6f, 0.f}, {1.2f, 5.f, 3.f}, 0xBFE8FF, TEX_SOLID, "Glass Slab 2");
    g2.rotDeg = {0, 30, 0}; g2.m.refr = 0.95f; g2.m.ior = 1.7f; g2.m.spec = 1.6f; g2.m.specPow = 250.f;
    g2.m.refl = 0.12f; g2.m.diff = 0.05f; g2.m.refrCol = 0xCDEFFF; g2.m.shadow = false;
    Object orb = mkObj(PRIM_SPHERE, {0.f, 7.f, 0.f}, {0.9f, 0.9f, 0.9f}, 0xFFC860, TEX_SOLID, "Sun Gem");
    orb.m.glow = 2.4f; orb.m.diff = 0.1f; orb.m.refr = 0.6f; orb.m.ior = 1.4f;
    Object ped = mkObj(PRIM_BOX, {0.f, 0.6f, 0.f}, {4.f, 1.2f, 4.f}, 0xC2C8D2, TEX_GRANITE, "Granite Pedestal");
    ped.m.colB = 0x5A606C; ped.m.texScale = 0.8f; ped.m.turb = 0.8f;
    s.addObject(g1); s.addObject(g2); s.addObject(orb); s.addObject(ped);
    break;
  }
  case 2: { // CSG Monolith
    ter.height = 4.f; ter.freq = 0.06f; ter.ridged = 0.25f; ter.colorMix = 0.5f;
    ter.m.colA = 0x77685a; sky.zenith = 0x3160A8; sky.horizon = 0xE0D2B8; sky.sunElevation = 34.f; sky.sunAzimuth = 235.f;
    sky.cloudCover = 0.55f; sky.sunAzimuth = 55.f; sky.sunElevation = 38.f;
    Object box = mkObj(PRIM_BOX, {0.f, 5.5f, 0.f}, {7.f, 11.f, 3.f}, 0x9AA3AD, TEX_LATTICE, "Monolith");
    box.m.texScale = 0.6f; box.m.refl = 0.1f; box.group = 0;
    Object hole = mkObj(PRIM_SPHERE, {0.f, 2.6f, 0.f}, {2.2f, 2.2f, 2.2f}, 0x8A929E, TEX_SOLID, "Cutter");
    hole.m.amb = 0.25f; hole.m.spec = 0.4f; hole.group = 0;
    Object core = mkObj(PRIM_SPHERE, {0.f, 3.2f, 0.f}, {0.8f, 0.8f, 0.8f}, 0xFF5028, TEX_MARBLE, "Core");
    core.group = 0;
    core.m.glow = 1.5f; core.m.diff = 0.1f; core.m.colB = 0xFFC040; core.m.turb = 0.9f;
    int ib = s.addObject(box), ih = s.addObject(hole);
    s.csg.push_back({ib, ih, CSG_SUB});
    s.addObject(core);
    waterOn = false;
    break;
  }
  case 3: { // Alien Desert - mesas + hot sky
    ter.height = 9.f; ter.freq = 0.02f; ter.ridged = 0.85f; ter.exponent = 2.2f;
    ter.terrace = 0.5f; ter.colorMix = 0.85f; ter.m.colA = 0xB86030; ter.m.colB = 0xE8C898;
    sky.zenith = 0x5E2A6E; sky.horizon = 0xFF9050; sky.sunElevation = 13.f; sky.sunAzimuth = 246.f;
    sky.sunCol = 0xFFD8A0; sky.ambientCol = 0xC89080; sky.haze = 0.8f; sky.cloudCover = 0.25f;
    Object sph = mkObj(PRIM_SPHERE, {-1.f, 2.2f, -4.f}, {2.f, 2.f, 2.f}, 0x30C8A0, TEX_SPARKLE, "Jade Sphere");
    sph.m.spec = 1.2f; sph.m.specPow = 140.f; sph.m.refl = 0.25f;
    Object col = mkObj(PRIM_BOX, {3.f, 2.75f, -2.f}, {1.2f, 5.5f, 1.2f}, 0xA8724E, TEX_STRIPES, "Stripe Column");
    col.m.texScale = 0.4f; col.m.refl = 0.15f; col.m.colB = 0xE8D2A8; col.m.bump = 0.35f;
    s.addObject(sph); s.addObject(col);
    waterOn = false; wat.level = -2.f;
    break;
  }
  case 4: { // Checker Sea Dream
    ter.enabled = true; ter.height = 0.02f; ter.freq = 0.001f; ter.oct = 1;
    ter.m.colA = 0x101018; ter.m.colB = 0xE8E8F0; ter.m.tex = TEX_CHECKER; ter.m.texScale = 0.18f;
    ter.colorMix = 0.f;
    waterOn = true; wat.level = 0.15f; wat.color = 0x10355A; wat.refl = 0.5f; wat.ripple = 0.35f;
    sky.zenith = 0x142050; sky.horizon = 0xC86840; sky.sunElevation = 4.f; sky.sunAzimuth = 258.f; sky.glow = 0.9f;
    sky.cloudCover = 0.4f; sky.haze = 0.5f;
    Object chr = mkObj(PRIM_SPHERE, {0.f, 2.4f, 0.f}, {2.2f, 2.2f, 2.2f}, 0xF0F0F8, TEX_SOLID, "Mirror");
    chr.m.refl = 0.95f; chr.m.diff = 0.05f; chr.m.spec = 2.f; chr.m.specPow = 300.f;
    Object gl = mkObj(PRIM_BOX, {-5.f, 2.2f, 4.f}, {2.4f, 2.4f, 2.4f}, 0xFF8830, TEX_MARBLE, "Marble Cube");
    gl.m.glow = 0.35f; gl.m.turb = 0.9f; gl.m.texScale = 0.4f;
    s.addObject(chr); s.addObject(gl);
    break;
  }
  case 5: { // Frozen Peaks
    ter.height = 11.f; ter.freq = 0.024f; ter.oct = 7; ter.ridged = 0.75f; ter.exponent = 1.7f;
    ter.m.colA = 0x6E7B8B; ter.m.colB = 0xF2F6FA; ter.colorMix = 1.f;
    waterOn = true; wat.level = -0.9f; wat.color = 0x2A5A78; wat.ripple = 0.25f;
    sky.zenith = 0x2A5090; sky.horizon = 0xC8DCF0; sky.sunElevation = 19.f; sky.sunAzimuth = 235.f;
    sky.ambientCol = 0xAEC8E8; sky.skyAmbient = 0.6f; sky.cloudCover = 0.5f; sky.cloudAlt = 30.f;
    Object bld = mkObj(PRIM_BOX, {0.f, 1.6f, -2.f}, {2.4f, 3.2f, 2.4f}, 0x9A5A38, TEX_WOOD, "Log Cabin");
    bld.m.texScale = 1.4f; bld.rotDeg = {0, 18, 0};
    Object snow = mkObj(PRIM_BOX, {0.f, 3.5f, -2.f}, {3.2f, 0.7f, 3.2f}, 0xF5F8FF, TEX_SOLID, "Snow Cap");
    snow.m.spec = 0.4f;
    s.addObject(bld); s.addObject(snow);
    wat.level = -0.3f;
    break;
  }
  case 6: { // Cloud Kingdom
    ter.height = 1.5f; ter.freq = 0.05f; ter.ridged = 0.15f; ter.colorMix = 0.3f;
    ter.m.colA = 0x3E6E3A; ter.offset = -6.f;
    waterOn = false;
    sky.zenith = 0x2A6EC8; sky.horizon = 0xEAD8C0; sky.sunElevation = 34.f; sky.sunAzimuth = 235.f;
    sky.cloudCover = 0.62f; sky.cloudAlt = 1.f; sky.cloudThick = 9.f; sky.cloudDensity = 1.0f;
    sky.cloudScale = 0.028f; sky.cloudLight = 0xF2F4FA; sky.cloudDark = 0x6E80A0;
    Object c1 = mkObj(PRIM_BOX, {-4.f, 8.f, -6.f}, {3.f, 0.6f, 3.f}, 0xD8D0C0, TEX_LATTICE, "Sky Platform");
    Object c2 = mkObj(PRIM_SPHERE, {0.f, 11.f, -7.f}, {1.4f, 1.4f, 1.4f}, 0x40E0D0, TEX_SOLID, "Float Jewel");
    c2.m.refr = 0.9f; c2.m.ior = 1.6f; c2.m.glow = 0.25f; c2.m.refl = 0.1f;
    Object c3 = mkObj(PRIM_BOX, {5.f, 6.5f, -3.f}, {1.6f, 4.f, 1.6f}, 0xB04040, TEX_CHECKER, "Red Pillar");
    c3.m.texScale = 0.5f;
    s.addObject(c1); s.addObject(c2); s.addObject(c3);
    break;
  }
  case 7: { // Volcano Night
    ter.height = 8.f; ter.freq = 0.03f; ter.oct = 6; ter.ridged = 0.9f; ter.exponent = 1.9f;
    ter.m.colA = 0x4E3A34; ter.m.colB = 0x2A2220; ter.colorMix = 0.6f;
    waterOn = true; wat.level = -0.6f; wat.color = 0x601800; wat.refl = 0.45f;
    wat.skyReflect = 0x502020; wat.ripple = 0.7f; wat.turbidity = 0.9f;
    sky.zenith = 0x05070F; sky.horizon = 0x8A2C10; sky.sunElevation = -4.f; sky.sunAzimuth = 245.f; sky.sunIntensity = 0.25f;
    sky.ambientCol = 0x50303A; sky.skyAmbient = 0.5f; sky.cloudCover = 0.4f; sky.cloudDark = 0x30181E;
    sky.cloudLight = 0xC06040; sky.haze = 0.7f;
    Object lava = mkObj(PRIM_SPHERE, {0.f, 2.f, -3.f}, {2.f, 2.f, 2.f}, 0xFF6A00, TEX_MARBLE, "Lava Orb");
    lava.m.glow = 1.3f; lava.m.turb = 1.f; lava.m.diff = 0.1f; lava.m.colB = 0xFFD860;
    Object rock = mkObj(PRIM_BOX, {4.f, 1.5f, 2.f}, {3.f, 3.f, 3.f}, 0x3A3430, TEX_GRANITE, "Night Rock");
    rock.m.turb = 0.9f; rock.m.spec = 0.3f;
    s.addObject(lava); s.addObject(rock);
    break;
  }
  }
  s.terrain = ter; s.terrain.enabled = terrOn && ter.enabled;
  s.water = wat; s.water.enabled = waterOn;
  s.sky = sky;

  // settle showcase props on the procedural surface
  Noise::init(1337u);
  if (s.terrain.enabled) {
    for (auto& o : s.objects) {
      if (o.type == PRIM_PLANE) continue;
      float g = terrainHeightAt(s, o.pos.x, o.pos.z);
      if (s.water.enabled) g = std::max(g, s.water.level);
      if (o.group >= 0) continue; // groups are lifted uniformly below
      float halfY = o.type == PRIM_SPHERE ? o.scale.y : o.scale.y * 0.5f;
      float need = std::max(0.3f, halfY);
      if (o.pos.y < g + need) o.pos.y = g + need;
    }
    // uniform lift per group so CSG compounds keep their relative alignment
    for (auto& o : s.objects) {
      if (o.group < 0) continue;
      float lift = 0.f;
      for (auto& q : s.objects) {
        if (q.group != o.group) continue;
        float gg = terrainHeightAt(s, q.pos.x, q.pos.z);
        if (s.water.enabled) gg = std::max(gg, s.water.level);
        float halfY = q.type == PRIM_SPHERE ? q.scale.y : q.scale.y * 0.5f;
        lift = std::max(lift, gg + std::max(0.3f, halfY) - q.pos.y);
      }
      o.pos.y += lift;
    }
  }
}

int presetCount() { return 8; }
const char* presetName(int i) {
  static const char* n[8] = {
    "Dawn Valley", "Crystal Shrine", "CSG Monolith", "Alien Desert",
    "Checker Sea Dream", "Frozen Peaks", "Cloud Kingdom", "Volcano Night"
  };
  return n[((i % 8) + 8) % 8];
}

Vec3 presetTarget(int i) {
  switch (((i % 8) + 8) % 8) {
  case 0: return {0.f, 1.4f, -12.f};
  case 1: return {0.f, 3.5f, 0.f};
  case 2: return {0.f, 4.8f, 0.f};
  case 3: return {0.f, 4.f, -2.f};
  case 4: return {0.f, 1.8f, 0.f};
  case 5: return {0.f, 1.5f, -2.f};
  case 6: return {0.f, 8.f, -6.f};
  default: return {0.f, 2.f, -1.f};
  }
}

void presetCamera(int i, Camera& cam) {
  struct C { Vec3 p; float fov; };
  static const C cs[8] = {
    {{2.5f, 4.2f, 20.f}, 62.f},  {{10.f, 5.f, 10.f}, 58.f},  {{7.5f, 5.f, 12.5f}, 60.f},
    {{7.f, 6.f, 18.f}, 62.f},  {{4.f, 3.5f, 16.f}, 66.f},  {{9.f, 7.f, 21.f}, 60.f},
    {{9.f, 11.f, 20.f}, 64.f}, {{7.f, 4.5f, 14.f}, 62.f},
  };
  const C& c = cs[((i % 8) + 8) % 8];
  cam.pos = c.p;
  cam.fov = c.fov;
  cam.pitch = 0;
  cam.lookAt(presetTarget(i));
}

// ---------------------------------------------------------------------------
// serialization
// ---------------------------------------------------------------------------
static void putMat(std::string& out, const Material& m) {
  char buf[512];
  snprintf(buf, sizeof buf,
    "mat colA=%06X colB=%06X tex=%d scale=%.9g turb=%.9g oct=%d diff=%.9g amb=%.9g spec=%.9g "
    "specPow=%.9g refl=%.9g refr=%.9g ior=%.9g refrCol=%06X glow=%.9g bump=%.9g translucy=%.9g shadow=%d\n",
    m.colA, m.colB, (int)m.tex, m.texScale, m.turb, m.oct, m.diff, m.amb, m.spec,
    m.specPow, m.refl, m.refr, m.ior, m.refrCol, m.glow, m.bump, m.translucy, (int)m.shadow);
  out += buf;
}
static bool getKV(const std::string& tok, std::string& k, std::string& v) {
  size_t e = tok.find('=');
  if (e == std::string::npos) return false;
  k = tok.substr(0, e); v = tok.substr(e + 1); return true;
}
static uint32_t colOf(const std::string& v, uint32_t def) {
  if (v.empty()) return def;
  return (uint32_t)strtoul(v.c_str(), nullptr, 16);
}
static float flof(const std::string& v, float def) { return v.empty() ? def : (float)atof(v.c_str()); }
static int intof(const std::string& v, int def) { return v.empty() ? def : atoi(v.c_str()); }

static void readMat(Material& m, const std::vector<std::pair<std::string, std::string>>& kv) {
  for (auto& [k, v] : kv) {
    if (k == "colA") m.colA = colOf(v, m.colA);
    else if (k == "colB") m.colB = colOf(v, m.colB);
    else if (k == "tex") m.tex = (TexType)intof(v, m.tex);
    else if (k == "scale") m.texScale = flof(v, m.texScale);
    else if (k == "turb") m.turb = flof(v, m.turb);
    else if (k == "oct") m.oct = intof(v, m.oct);
    else if (k == "diff") m.diff = flof(v, m.diff);
    else if (k == "amb") m.amb = flof(v, m.amb);
    else if (k == "spec") m.spec = flof(v, m.spec);
    else if (k == "specPow") m.specPow = flof(v, m.specPow);
    else if (k == "refl") m.refl = flof(v, m.refl);
    else if (k == "refr") m.refr = flof(v, m.refr);
    else if (k == "ior") m.ior = flof(v, m.ior);
    else if (k == "refrCol") m.refrCol = colOf(v, m.refrCol);
    else if (k == "glow") m.glow = flof(v, m.glow);
    else if (k == "bump") m.bump = flof(v, m.bump);
    else if (k == "translucy") m.translucy = flof(v, m.translucy);
    else if (k == "shadow") m.shadow = intof(v, m.shadow) != 0;
  }
}

bool saveScene(const Scene& s, const std::string& path) {
  std::string o = "THRYCE1\n";
  char buf[512];
  snprintf(buf, sizeof buf, "terrain enabled=%d seed=%.9g height=%.9g freq=%.9g oct=%d ridged=%.9g "
    "exponent=%.9g offset=%.9g warp=%.9g terrace=%.9g colorMix=%.9g\n",
    (int)s.terrain.enabled, s.terrain.seed, s.terrain.height, s.terrain.freq, s.terrain.oct,
    s.terrain.ridged, s.terrain.exponent, s.terrain.offset, s.terrain.warp, s.terrain.terrace,
    s.terrain.colorMix);
  o += buf; o += "terrainmat\n"; putMat(o, s.terrain.m);
  snprintf(buf, sizeof buf, "water enabled=%d level=%.9g color=%06X refl=%.9g ripple=%.9g "
    "rippleScale=%.9g flow=%.9g turbidity=%.9g ior=%.9g\n",
    (int)s.water.enabled, s.water.level, s.water.color, s.water.refl, s.water.ripple,
    s.water.rippleScale, s.water.flow, s.water.turbidity, s.water.ior);
  o += buf;
  snprintf(buf, sizeof buf, "sky zenith=%06X horizon=%06X sunCol=%06X sunAz=%.9g sunEl=%.9g "
    "sunI=%.9g glow=%.9g haze=%.9g skyAmb=%.9g ambCol=%06X clouds=%d cover=%.9g alt=%.9g thick=%.9g "
    "dens=%.9g cscale=%.9g drift=%.9g cLight=%06X cDark=%06X\n",
    s.sky.zenith, s.sky.horizon, s.sky.sunCol, s.sky.sunAzimuth, s.sky.sunElevation,
    s.sky.sunIntensity, s.sky.glow, s.sky.haze, s.sky.skyAmbient, s.sky.ambientCol,
    (int)s.sky.clouds, s.sky.cloudCover, s.sky.cloudAlt, s.sky.cloudThick, s.sky.cloudDensity,
    s.sky.cloudScale, s.sky.cloudDrift, s.sky.cloudLight, s.sky.cloudDark);
  o += buf;
  snprintf(buf, sizeof buf, "cam pos=%.9g,%.9g,%.9g yaw=%.9g pitch=%.9g fov=%.9g\n",
    s.cam.pos.x, s.cam.pos.y, s.cam.pos.z, s.cam.yaw, s.cam.pitch, s.cam.fov);
  o += buf;
  for (size_t i = 0; i < s.objects.size(); i++) {
    const Object& ob = s.objects[i];
    snprintf(buf, sizeof buf, "obj %d %d pos=%.9g,%.9g,%.9g rot=%.9g,%.9g,%.9g scl=%.9g,%.9g,%.9g vis=%d name=%s\n",
      (int)i, (int)ob.type, ob.pos.x, ob.pos.y, ob.pos.z, ob.rotDeg.x, ob.rotDeg.y, ob.rotDeg.z,
      ob.scale.x, ob.scale.y, ob.scale.z, (int)ob.visible, ob.name.c_str());
    o += buf;
    putMat(o, ob.m);
  }
  for (auto& c : s.csg) { snprintf(buf, sizeof buf, "csg %d %d %d\n", c.a, c.b, (int)c.op); o += buf; }
  FILE* f = fopen(path.c_str(), "wb");
  if (!f) return false;
  fwrite(o.data(), 1, o.size(), f);
  fclose(f);
  return true;
}

bool loadScene(Scene& s, const std::string& path) {
  FILE* fp = fopen(path.c_str(), "rb");
  if (!fp) return false;
  std::string data;
  char rd[4096]; size_t n;
  while ((n = fread(rd, 1, sizeof rd, fp)) > 0) data.append(rd, n);
  fclose(fp);
  if (data.rfind("THRYCE1", 0) != 0) return false;

  Scene ns;
  std::istringstream ss(data);
  std::string line;
  int pendingIdx = -1;
  bool matToTerrain = false;
  auto tokens = [](const std::string& l) {
    std::vector<std::string> t;
    std::istringstream is(l);
    std::string w;
    while (is >> w) t.push_back(w);
    return t;
  };
  int objLineIdx = 0;
  while (std::getline(ss, line)) {
    if (line.empty() || line[0] == '#') continue;
    auto t = tokens(line);
    if (t.empty()) continue;
    const std::string& k0 = t[0];
    if (k0 == "THRYCE1") continue;
    if (k0 == "terrain" || k0 == "water" || k0 == "sky") {
      std::vector<std::pair<std::string, std::string>> kv;
      for (size_t i = 1; i < t.size(); i++) { std::string k, v; if (getKV(t[i], k, v)) kv.push_back({k, v}); }
      for (auto& [k, v] : kv) {
        float fv = flof(v, 0); int iv = intof(v, 0);
        if (k0 == "terrain") {
          if (k == "enabled") ns.terrain.enabled = iv; else if (k == "seed") ns.terrain.seed = fv;
          else if (k == "height") ns.terrain.height = fv; else if (k == "freq") ns.terrain.freq = fv;
          else if (k == "oct") ns.terrain.oct = iv; else if (k == "ridged") ns.terrain.ridged = fv;
          else if (k == "exponent") ns.terrain.exponent = fv; else if (k == "offset") ns.terrain.offset = fv;
          else if (k == "warp") ns.terrain.warp = fv; else if (k == "terrace") ns.terrain.terrace = fv;
          else if (k == "colorMix") ns.terrain.colorMix = fv;
        } else if (k0 == "water") {
          if (k == "enabled") ns.water.enabled = iv; else if (k == "level") ns.water.level = fv;
          else if (k == "color") ns.water.color = colOf(v, 0); else if (k == "refl") ns.water.refl = fv;
          else if (k == "ripple") ns.water.ripple = fv; else if (k == "rippleScale") ns.water.rippleScale = fv;
          else if (k == "flow") ns.water.flow = fv; else if (k == "turbidity") ns.water.turbidity = fv;
          else if (k == "ior") ns.water.ior = fv;
        } else {
          if (k == "zenith") ns.sky.zenith = colOf(v, 0); else if (k == "horizon") ns.sky.horizon = colOf(v, 0);
          else if (k == "sunCol") ns.sky.sunCol = colOf(v, 0); else if (k == "sunAz") ns.sky.sunAzimuth = fv;
          else if (k == "sunEl") ns.sky.sunElevation = fv; else if (k == "sunI") ns.sky.sunIntensity = fv;
          else if (k == "glow") ns.sky.glow = fv; else if (k == "haze") ns.sky.haze = fv;
          else if (k == "skyAmb") ns.sky.skyAmbient = fv; else if (k == "ambCol") ns.sky.ambientCol = colOf(v, 0);
          else if (k == "clouds") ns.sky.clouds = iv; else if (k == "cover") ns.sky.cloudCover = fv;
          else if (k == "alt") ns.sky.cloudAlt = fv; else if (k == "thick") ns.sky.cloudThick = fv;
          else if (k == "dens") ns.sky.cloudDensity = fv; else if (k == "cscale") ns.sky.cloudScale = fv;
          else if (k == "drift") ns.sky.cloudDrift = fv; else if (k == "cLight") ns.sky.cloudLight = colOf(v, 0);
          else if (k == "cDark") ns.sky.cloudDark = colOf(v, 0);
        }
      }
    } else if (k0 == "cam") {
      for (size_t i = 1; i < t.size(); i++) {
        std::string k, v; if (!getKV(t[i], k, v)) continue;
        float a = 0, b = 0, c = 0;
        if (k == "pos") { sscanf(v.c_str(), "%f,%f,%f", &a, &b, &c); ns.cam.pos = {a, b, c}; }
        else if (k == "yaw") ns.cam.yaw = flof(v, 0);
        else if (k == "pitch") ns.cam.pitch = flof(v, 0);
        else if (k == "fov") ns.cam.fov = flof(v, 62);
      }
    } else if (k0 == "obj") {
      pendingIdx = intof(t[1], objLineIdx++);
      Object o; o.type = (PrimType)intof(t[2], 0);
      for (size_t i = 3; i < t.size(); i++) {
        std::string k, v; if (!getKV(t[i], k, v)) continue;
        float a = 0, b = 0, c = 0;
        if (k == "pos") { sscanf(v.c_str(), "%f,%f,%f", &a, &b, &c); o.pos = {a, b, c}; }
        else if (k == "rot") { sscanf(v.c_str(), "%f,%f,%f", &a, &b, &c); o.rotDeg = {a, b, c}; }
        else if (k == "scl") { sscanf(v.c_str(), "%f,%f,%f", &a, &b, &c); o.scale = {a, b, c}; }
        else if (k == "vis") o.visible = intof(v, 1) != 0;
        else if (k == "name") o.name = v;
      }
      ns.addObject(o);
    } else if (k0 == "terrainmat") {
      matToTerrain = true; // next `mat` line describes the terrain material
    } else if (k0 == "mat") {
      std::vector<std::pair<std::string, std::string>> kv;
      for (size_t i = 1; i < t.size(); i++) { std::string k, v; if (getKV(t[i], k, v)) kv.push_back({k, v}); }
      Material m;
      readMat(m, kv);
      if (matToTerrain) { ns.terrain.m = m; matToTerrain = false; }
      else if (pendingIdx >= 0 && pendingIdx < (int)ns.objects.size()) ns.objects[pendingIdx].m = m;
    } else if (k0 == "csg") {
      CSGItem c; c.a = intof(t[1], -1); c.b = intof(t[2], -1); c.op = (CSGOp)intof(t[3], 0);
      ns.csg.push_back(c);
    }
  }
  s = ns;
  return true;
}

} // namespace th
