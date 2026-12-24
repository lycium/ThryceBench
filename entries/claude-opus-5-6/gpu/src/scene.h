// Scene model, field reflection (drives defaults, UI, save & load), presets, camera, picking.
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <string>
#include <vector>

struct vec3 {
  float x = 0, y = 0, z = 0;
  vec3() = default;
  constexpr vec3(float a, float b, float c) : x(a), y(b), z(c) {}
  explicit constexpr vec3(float a) : x(a), y(a), z(a) {}
  float& operator[](int i) { return (&x)[i]; }
  float operator[](int i) const { return (&x)[i]; }
};
struct vec4 { float x = 0, y = 0, z = 0, w = 0; };
inline vec3 operator+(vec3 a, vec3 b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
inline vec3 operator-(vec3 a, vec3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
inline vec3 operator*(vec3 a, float s) { return {a.x * s, a.y * s, a.z * s}; }
inline float dot(vec3 a, vec3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
inline float dot(vec4 r, vec3 p) { return r.x * p.x + r.y * p.y + r.z * p.z; }
inline vec3 cross(vec3 a, vec3 b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
inline float length(vec3 a) { return std::sqrt(dot(a, a)); }
inline vec3 normalize(vec3 a) { return a * (1.f / std::max(length(a), 1e-20f)); }

#include "types.h"

enum PrimType { Sphere, Box, Cylinder, Cone, Pyramid, Crystal, PrimTypes };
enum PrimOp { Positive, Negative, Intersect };
inline constexpr const char* kPrimNames[] = {"Sphere", "Box", "Cylinder", "Cone", "Pyramid", "Crystal"};
inline constexpr const char* kPrimItems = "Sphere\0Box\0Cylinder\0Cone\0Pyramid\0Crystal\0";
inline constexpr const char* kOpItems = "Positive\0Negative (carve)\0Intersect\0";
inline constexpr const char* kPatternItems = "Solid\0Cloudy fBm\0Marble\0Wood\0Granite\0Strata\0Checker\0Ridged veins\0";
inline constexpr const char* kTerrainItems = "fBm hills\0Ridged multifractal\0Hybrid multifractal\0Hetero terrain\0Billowed dunes\0";

struct Object { vec3 pos, rot, scale; int type, op, group, mat; };
struct Camera { vec3 pos; float yaw, pitch, fov, focus; };
struct Ground { int mat; float level; };

struct Scene {
  std::string name = "Untitled";
  Camera cam; Sky sky; Terrain ter; Water wat; Ground ground;
  std::vector<Material> mats;
  std::vector<Object> objs;
  Scene();
};

// --- reflection: v(label, field, default, lo, hi) / v.color / v.combo / v.flag -----------------
template <class V> void visit(V& v, Camera& c) {
  v("position", c.pos, vec3(0, 12, -60), -500.f, 500.f);
  v("yaw", c.yaw, 0.f, -360.f, 360.f);
  v("pitch", c.pitch, 0.f, -89.f, 89.f);
  v("fov", c.fov, 50.f, 15.f, 110.f);
  v("focus", c.focus, 50.f, 1.f, 300.f);
}
template <class V> void visit(V& v, Sky& s) {
  v.section("Sun & dome");
  v("sun azimuth", s.sunAz, 40.f, -180.f, 180.f);
  v("sun elevation", s.sunEl, 30.f, -5.f, 90.f);
  v("sun size", s.sunSize, 1.2f, 0.f, 12.f);
  v("sun glow", s.glow, .5f, 0.f, 2.f);
  v.color("sun color", s.sunColor, vec3(1.f, .93f, .78f));
  v.color("zenith", s.zenith, vec3(.10f, .24f, .58f));
  v.color("horizon", s.horizon, vec3(.55f, .72f, .92f));
  v("gradient", s.gradient, .55f, .1f, 2.f);
  v.color("ambient color", s.ambientColor, vec3(.48f, .56f, .72f));
  v("ambient", s.ambient, .8f, 0.f, 1.5f);
  v("stars", s.stars, 0.f, 0.f, 1.f);
  v("rainbow", s.rainbow, 0.f, 0.f, 1.f);
  v.section("Haze");
  v.color("haze color", s.hazeColor, vec3(.74f, .82f, .92f));
  v("haze density", s.haze, .12f, 0.f, 2.f);
  v("haze height", s.hazeHeight, 18.f, 1.f, 120.f);
  v.section("Clouds");
  v("cover", s.cover, .5f, 0.f, 1.f);
  v("cloud scale", s.cloudScale, 1.f, .1f, 5.f);
  v("cloud height", s.cloudHeight, 120.f, 40.f, 500.f);
  v("softness", s.cloudSoft, .35f, .02f, 1.f);
  v("detail", s.cloudDetail, .52f, .2f, .8f);
  v("shadows", s.cloudShadow, .4f, 0.f, 1.f);
  v.color("cloud lit", s.cloudLit, vec3(1.f, .98f, .95f));
  v.color("cloud dark", s.cloudDark, vec3(.50f, .54f, .66f));
  v("cirrus", s.cirrus, .4f, 0.f, 1.f);
  v("cirrus scale", s.cirrusScale, 1.f, .1f, 5.f);
  v("wind", s.wind, 1.f, 0.f, 10.f);
}
template <class V> void visit(V& v, Terrain& t) {
  v.section("Fractal");
  v.flag("enabled", t.enabled, 1);
  v.combo("type", t.type, 1, kTerrainItems);
  v("seed", t.seed, 1, 0, 9999);
  v("octaves", t.octaves, 11, 1, 14);
  v("extent", t.size, 240.f, 40.f, 600.f);
  v("frequency", t.freq, .018f, .002f, .1f);
  v("height", t.height, 34.f, 0.f, 120.f);
  v("base", t.base, -6.f, -60.f, 40.f);
  v("roughness", t.gain, .5f, .2f, .8f);
  v("lacunarity", t.lacunarity, 2.03f, 1.5f, 3.f);
  v("offset", t.offset, 1.f, 0.f, 1.5f);
  v("domain warp", t.warp, .25f, 0.f, 2.f);
  v("terracing", t.terrace, 0.f, 0.f, 1.f);
  v("terrace steps", t.terraces, 7.f, 2.f, 24.f);
  v("peak sharpness", t.sharp, 1.f, .4f, 3.f);
  v("edge falloff", t.edge, .35f, .02f, 1.f);
  v("basin radius", t.basin, 0.f, 0.f, 150.f);
  v("basin x", t.basinX, 0.f, -150.f, 150.f);
  v("basin z", t.basinZ, -50.f, -150.f, 150.f);
  v.section("Surface");
  v.color("sand", t.sand, vec3(.80f, .70f, .50f));
  v("sand line", t.sandLine, .04f, -.2f, 1.f);
  v.color("grass", t.grass, vec3(.24f, .36f, .14f));
  v("grass line", t.grassLine, .5f, -.2f, 1.5f);
  v("grass max slope", t.slope, .72f, 0.f, 1.f);
  v.color("rock", t.rock, vec3(.46f, .40f, .35f));
  v.color("strata rock", t.rock2, vec3(.30f, .26f, .25f));
  v("strata frequency", t.strata, .8f, 0.f, 4.f);
  v.color("snow", t.snow, vec3(.95f, .96f, 1.f));
  v("snow line", t.snowLine, .75f, 0.f, 2.f);
  v("bump", t.bump, .5f, 0.f, 2.f);
  v("grain", t.grain, .5f, 0.f, 1.f);
}
template <class V> void visit(V& v, Water& w) {
  v.flag("enabled", w.enabled, 1);
  v("level", w.level, 0.f, -40.f, 40.f);
  v.color("color", w.color, vec3(.04f, .16f, .22f));
  v("murkiness", w.density, .25f, .01f, 3.f);
  v("clarity", w.clarity, .4f, 0.f, 1.f);
  v("reflection", w.reflect_, .55f, 0.f, 1.f);
  v("ripple", w.ripple, .10f, 0.f, .6f);
  v("ripple scale", w.rippleScale, 1.f, .1f, 8.f);
  v("refraction index", w.ior, 1.33f, 1.f, 2.f);
  v("specular", w.specular, .8f, 0.f, 2.f);
}
template <class V> void visit(V& v, Ground& g) {
  v("material", g.mat, -1, -2, 63);
  v("level", g.level, -7.f, -60.f, 40.f);
}
template <class V> void visit(V& v, Material& m) {
  v.section("Procedural texture");
  v.combo("pattern", m.pattern, 0, kPatternItems);
  v.color("color A", m.a, vec3(.7f));
  v.color("color B", m.b, vec3(.4f));
  v.color("color C", m.c, vec3(.2f));
  v("texture scale", m.scale, 1.f, .05f, 12.f);
  v("turbulence", m.turb, 1.f, 0.f, 6.f);
  v("contrast", m.contrast, 1.f, .1f, 4.f);
  v("octaves", m.octaves, 5, 1, 9);
  v("bump", m.bump, 0.f, 0.f, 2.f);
  v.section("Optics (Whitted)");
  v("ambient", m.ambient, .5f, 0.f, 1.5f);
  v("diffuse", m.diffuse, .8f, 0.f, 1.5f);
  v("specular", m.specular, .4f, 0.f, 2.f);
  v("shininess", m.shininess, 40.f, 2.f, 400.f);
  v("reflection", m.reflect_, 0.f, 0.f, 1.f);
  v("metallic tint", m.metal, 0.f, 0.f, 1.f);
  v("transparency", m.transmit, 0.f, 0.f, 1.f);
  v("refraction index", m.ior, 1.5f, 1.f, 2.5f);
}
template <class V> void visit(V& v, Object& o) {
  v.combo("shape", o.type, 0, kPrimItems);
  v("position", o.pos, vec3(0), -300.f, 300.f);
  v("rotation", o.rot, vec3(0), -360.f, 360.f);
  v("scale", o.scale, vec3(3), .02f, 100.f);
  v.combo("boolean", o.op, 0, kOpItems);
  v("group", o.group, 0, 0, 99);
  v("material", o.mat, 0, 0, 63);
}

struct InitVisitor {
  void section(const char*) {}
  template <class T, class L> void operator()(const char*, T& f, T d, L, L) { f = d; }
  void color(const char*, vec3& f, vec3 d) { f = d; }
  void combo(const char*, int& f, int d, const char*) { f = d; }
  void flag(const char*, int& f, int d) { f = d; }
};
template <class T> T make() { T t; InitVisitor v; visit(v, t); return t; }
inline Scene::Scene() : cam(make<Camera>()), sky(make<Sky>()), ter(make<Terrain>()), wat(make<Water>()), ground(make<Ground>()) {}

bool saveScene(const Scene&, const std::string& path);
bool loadScene(Scene&, const std::string& path);
int presetCount();
const char* presetName(int);
Scene makePreset(int);

// Flatten objects into CSG groups. Group 0 members are independent solids.
void buildPrims(const Scene&, std::vector<Prim>&, std::vector<Group>&);
Frame makeFrame(const Scene&, int width, int height, float time);
vec3 cameraForward(const Camera&);
int pickObject(const Scene&, vec3 origin, vec3 dir);
void animateCamera(Camera&, float phase);  // looping swing around the focus point
constexpr int kMaxGroup = 12;              // primitives per CSG group
