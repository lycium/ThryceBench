#include "scene.h"
#include <cstdio>
#include <fstream>
#include <map>
#include <sstream>

namespace {
constexpr float kRad = 3.14159265f / 180.f;

struct Basis { vec3 x, y, z; };  // columns of R = Ry * Rx * Rz
Basis rotation(vec3 deg) {
  const float cx = std::cos(deg.x * kRad), sx = std::sin(deg.x * kRad), cy = std::cos(deg.y * kRad), sy = std::sin(deg.y * kRad),
              cz = std::cos(deg.z * kRad), sz = std::sin(deg.z * kRad);
  return {{cy * cz + sy * sx * sz, cx * sz, -sy * cz + cy * sx * sz}, {-cy * sz + sy * sx * cz, cx * cz, sy * sz + cy * sx * cz}, {sy * cx, -sx, cy * cx}};
}
vec4 row(vec3 axis, float scale, vec3 pos) {
  const vec3 r = axis * (1.f / std::max(scale, 1e-3f));
  return {r.x, r.y, r.z, -dot(r, pos)};
}

struct Writer {
  std::ostream& o;
  void section(const char*) {}
  void put(const char* k, float f) { o << k << ": " << f << '\n'; }
  void put(const char* k, int i) { o << k << ": " << i << '\n'; }
  void put(const char* k, vec3 c) { o << k << ": " << c.x << ' ' << c.y << ' ' << c.z << '\n'; }
  template <class T, class L> void operator()(const char* k, T& f, T, L, L) { put(k, f); }
  void color(const char* k, vec3& f, vec3) { put(k, f); }
  void combo(const char* k, int& f, int, const char*) { put(k, f); }
  void flag(const char* k, int& f, int) { put(k, f); }
};
struct Reader {
  std::map<std::string, std::string> kv;
  template <class T> void get(const char* k, T& f) {
    const auto it = kv.find(k);
    if (it == kv.end()) return;
    std::istringstream s(it->second);
    if constexpr (std::is_same_v<T, vec3>) { vec3 c; if (s >> c.x >> c.y >> c.z) f = c; }
    else { T value; if (s >> value) f = value; }
  }
  void section(const char*) {}
  template <class T, class L> void operator()(const char* k, T& f, T, L lo, L hi) {
    get(k, f);
    if constexpr (std::is_same_v<T, vec3>) for (int i = 0; i < 3; ++i) f[i] = std::clamp(f[i], float(lo), float(hi));
    else f = std::clamp(f, T(lo), T(hi));
  }
  void color(const char* k, vec3& f, vec3) { get(k, f); }
  void combo(const char* k, int& f, int, const char* items) {
    get(k, f);
    int n = 0;
    for (const char* p = items; *p; p += std::char_traits<char>::length(p) + 1) ++n;
    f = std::clamp(f, 0, n - 1);
  }
  void flag(const char* k, int& f, int) { get(k, f); f = f != 0; }
};
}  // namespace

bool saveScene(const Scene& in, const std::string& path) {
  Scene s = in;
  std::ofstream o(path);
  Writer w{o};
  o << "thryce 1\n[scene]\nname: " << s.name << '\n';
  o << "[camera]\n"; visit(w, s.cam);
  o << "[sky]\n"; visit(w, s.sky);
  o << "[terrain]\n"; visit(w, s.ter);
  o << "[water]\n"; visit(w, s.wat);
  o << "[ground]\n"; visit(w, s.ground);
  for (auto& m : s.mats) { o << "[material]\n"; visit(w, m); }
  for (auto& b : s.objs) { o << "[object]\n"; visit(w, b); }
  o.flush();
  return o.good();
}

bool loadScene(Scene& out, const std::string& path) {
  std::ifstream in(path);
  std::string line, block;
  if (!in || !std::getline(in, line) || line.rfind("thryce", 0) != 0) return false;
  Scene s;
  Reader r;
  auto flush = [&] {
    if (block == "[scene]") s.name = r.kv.count("name") ? r.kv["name"] : s.name;
    else if (block == "[camera]") visit(r, s.cam);
    else if (block == "[sky]") visit(r, s.sky);
    else if (block == "[terrain]") visit(r, s.ter);
    else if (block == "[water]") visit(r, s.wat);
    else if (block == "[ground]") visit(r, s.ground);
    else if (block == "[material]") { s.mats.push_back(make<Material>()); visit(r, s.mats.back()); }
    else if (block == "[object]") { s.objs.push_back(make<Object>()); visit(r, s.objs.back()); }
    r.kv.clear();
  };
  while (std::getline(in, line)) {
    if (!line.empty() && line[0] == '[') { flush(); block = line; }
    else if (const auto c = line.find(": "); c != std::string::npos) r.kv[line.substr(0, c)] = line.substr(c + 2);
  }
  flush();
  if (s.mats.empty()) s.mats.push_back(make<Material>());
  const int last = int(s.mats.size()) - 1;
  for (auto& b : s.objs) b.mat = std::clamp(b.mat, 0, last);
  s.ground.mat = std::min(s.ground.mat, last);
  out = std::move(s);
  return true;
}

void buildPrims(const Scene& s, std::vector<Prim>& prims, std::vector<Group>& groups) {
  prims.clear(); groups.clear();
  auto emit = [&](const std::vector<int>& ids) {
    Group g{vec3(1e9f), int(prims.size()), vec3(-1e9f), 0};
    bool solid = false;
    for (int id : ids) {
      if (g.count == kMaxGroup) break;
      const Object& b = s.objs[size_t(id)];
      const Basis r = rotation(b.rot);
      prims.push_back({row(r.x, b.scale.x, b.pos), row(r.y, b.scale.y, b.pos), row(r.z, b.scale.z, b.pos), b.type, b.op, b.mat, id});
      ++g.count;
      if (b.op != Positive) continue;
      solid = true;
      for (int i = 0; i < 3; ++i) {
        const float e = std::abs(r.x[i] * b.scale.x) + std::abs(r.y[i] * b.scale.y) + std::abs(r.z[i] * b.scale.z) + .01f;
        g.lo[i] = std::min(g.lo[i], b.pos[i] - e); g.hi[i] = std::max(g.hi[i], b.pos[i] + e);
      }
    }
    if (solid) groups.push_back(g); else prims.resize(size_t(g.first));
  };
  std::map<int, std::vector<int>> sets;
  for (int i = 0; i < int(s.objs.size()); ++i) {
    if (s.objs[size_t(i)].group) sets[s.objs[size_t(i)].group].push_back(i); else emit({i});
  }
  for (auto& [id, members] : sets) emit(members);
}

vec3 cameraForward(const Camera& c) {
  const float y = c.yaw * kRad, p = c.pitch * kRad;
  return {std::sin(y) * std::cos(p), std::sin(p), std::cos(y) * std::cos(p)};
}

Frame makeFrame(const Scene& s, int width, int height, float time) {
  Frame f{};
  f.sky = s.sky; f.ter = s.ter; f.wat = s.wat;
  const float az = s.sky.sunAz * kRad, el = s.sky.sunEl * kRad;
  f.sun = {std::sin(az) * std::cos(el), std::sin(el), std::cos(az) * std::cos(el)};
  f.time = time;
  f.eye = s.cam.pos;
  f.fwd = cameraForward(s.cam);
  f.pixel = 2.f * std::tan(s.cam.fov * kRad * .5f) / float(height);
  f.right = normalize(cross(vec3(0, 1, 0), f.fwd));
  f.up = cross(f.fwd, f.right);
  f.groundLevel = s.ground.level;
  f.groundMat = s.ground.mat;
  f.width = width; f.height = height;
  f.depth = 5; f.aa = 8;
  return f;
}

int pickObject(const Scene& s, vec3 o, vec3 d) {
  int best = -1;
  float bestT = 1e9f;
  for (int i = 0; i < int(s.objs.size()); ++i) {
    const Object& b = s.objs[size_t(i)];
    const Basis r = rotation(b.rot);
    const vec4 rows[3] = {row(r.x, b.scale.x, b.pos), row(r.y, b.scale.y, b.pos), row(r.z, b.scale.z, b.pos)};
    float t0 = 0, t1 = 1e9f;
    vec3 lo, ld;
    for (int k = 0; k < 3; ++k) { lo[k] = dot(rows[k], o) + rows[k].w; ld[k] = dot(rows[k], d); }
    if (b.type == Sphere) {
      const float A = dot(ld, ld), B = dot(lo, ld), D = B * B - A * (dot(lo, lo) - 1.f);
      if (D < 0) continue;
      t0 = (-B - std::sqrt(D)) / A; t1 = (-B + std::sqrt(D)) / A;
    } else for (int k = 0; k < 3; ++k) {
      const float inv = 1.f / (std::abs(ld[k]) < 1e-9f ? 1e-9f : ld[k]), a = (-1.f - lo[k]) * inv, c = (1.f - lo[k]) * inv;
      t0 = std::max(t0, std::min(a, c)); t1 = std::min(t1, std::max(a, c));
    }
    const float t = t0 > 0 ? t0 : t1;
    if (t0 <= t1 && t1 > 0 && t < bestT) { bestT = t; best = i; }
  }
  return best;
}

void animateCamera(Camera& c, float phase) {
  const vec3 f = cameraForward(c), pivot = c.pos + f * c.focus;
  const float a = 6.2831853f * phase;
  c.yaw += 24.f * std::sin(a);
  c.pitch = std::max(-80.f, c.pitch - 4.f * (1.f - std::cos(a)));
  c.pos = pivot - cameraForward(c) * (c.focus * (1.f - .10f * (1.f - std::cos(a))));
}

// --- presets -------------------------------------------------------------------------------------
namespace {
using Mat = Material;
Mat solid(vec3 c, float spec = .3f) { Mat m = make<Mat>(); m.a = c; m.specular = spec; return m; }
Mat tex(int pattern, vec3 a, vec3 b, vec3 c, float scale, float turb = 1.f) {
  Mat m = make<Mat>(); m.pattern = pattern; m.a = a; m.b = b; m.c = c; m.scale = scale; m.turb = turb; return m;
}
Mat chrome() { Mat m = solid({.86f, .90f, .96f}, 1.f); m.reflect_ = .82f; m.metal = .6f; m.diffuse = .3f; m.ambient = .2f; m.shininess = 160; return m; }
Mat gold() { Mat m = solid({1.f, .74f, .28f}, 1.f); m.reflect_ = .55f; m.metal = 1; m.diffuse = .6f; m.ambient = .4f; m.shininess = 90; return m; }
Mat glass(vec3 tint = {.92f, .98f, .97f}) {
  Mat m = solid(tint, 1.2f); m.reflect_ = .14f; m.transmit = .82f; m.diffuse = .1f; m.ambient = .1f; m.shininess = 200; m.metal = 0; return m;
}
Mat marble() { Mat m = tex(2, {.95f, .93f, .90f}, {.74f, .70f, .68f}, {.28f, .26f, .32f}, .6f, 2.6f); m.reflect_ = .12f; m.specular = .7f; m.shininess = 80; return m; }
Mat stone() { Mat m = tex(4, {.70f, .64f, .56f}, {.52f, .47f, .42f}, {.32f, .29f, .27f}, 1.4f); m.bump = .5f; m.specular = .1f; return m; }
Mat checker(vec3 a, vec3 b, float scale) { Mat m = tex(6, a, b, b, scale); m.reflect_ = .22f; m.specular = .5f; return m; }

void add(Scene& s, int type, vec3 pos, vec3 scale, int mat, int op = Positive, int group = 0, vec3 rot = {}) {
  s.objs.push_back({pos, rot, scale, type, op, group, mat});
}
void look(Scene& s, vec3 pos, float yaw, float pitch, float fov, float focus) { s.cam = {pos, yaw, pitch, fov, focus}; }

Scene sunsetArchipelago() {
  Scene s;
  s.mats = {chrome(), gold(), glass(), stone()};
  look(s, {0, 7.5f, -78}, 0, -1.5f, 52, 46);
  s.sky.sunAz = -34; s.sky.sunEl = 11; s.sky.sunSize = 1.8f; s.sky.glow = 1.1f;
  s.sky.sunColor = {1.f, .66f, .34f}; s.sky.zenith = {.13f, .14f, .40f}; s.sky.horizon = {.98f, .56f, .30f}; s.sky.gradient = .42f;
  s.sky.ambientColor = {.52f, .42f, .56f}; s.sky.hazeColor = {.93f, .56f, .40f}; s.sky.haze = .16f; s.sky.hazeHeight = 14;
  s.sky.cover = .55f; s.sky.cloudLit = {1.f, .74f, .50f}; s.sky.cloudDark = {.42f, .28f, .44f}; s.sky.cirrus = .6f;
  s.ter.seed = 11; s.ter.freq = .014f; s.ter.height = 36; s.ter.base = -9; s.ter.snowLine = 1.2f; s.ter.grassLine = .42f;
  s.wat.color = {.06f, .11f, .20f}; s.wat.reflect_ = .62f; s.wat.ripple = .09f;
  add(s, Sphere, {-9, 6.5f, -34}, vec3(4.2f), 0);
  add(s, Sphere, {10, 3.2f, -44}, vec3(2.4f), 2);
  add(s, Box, {3, 4, -22}, vec3(3), 1, Positive, 1, {0, 32, 0});
  add(s, Sphere, {3, 4, -22}, vec3(3.9f), 1, Intersect, 1);
  add(s, Cylinder, {3, 4, -22}, {1.7f, 6, 1.7f}, 1, Negative, 1, {0, 32, 0});
  add(s, Cylinder, {3, 4, -22}, {1.7f, 6, 1.7f}, 1, Negative, 1, {90, 32, 0});
  add(s, Cylinder, {3, 4, -22}, {1.7f, 6, 1.7f}, 1, Negative, 1, {90, 122, 0});
  s.ter.basin = 62; s.ter.basinX = 0; s.ter.basinZ = -48;
  return s;
}
Scene mesaArch() {
  Scene s;
  s.mats = {tex(5, {.86f, .52f, .32f}, {.70f, .36f, .22f}, {.93f, .72f, .50f}, .5f, 1.2f), chrome(), glass({1.f, .86f, .7f})};
  s.mats[0].bump = .7f; s.mats[0].specular = .05f;
  look(s, {-6, 9, -70}, 4, 2, 55, 40);
  s.sky.sunAz = -62; s.sky.sunEl = 34; s.sky.zenith = {.08f, .22f, .56f}; s.sky.horizon = {.62f, .78f, .93f};
  s.sky.hazeColor = {.90f, .78f, .66f}; s.sky.haze = .14f; s.sky.cover = .42f; s.sky.cloudScale = .8f; s.sky.cirrus = .55f;
  s.ter.type = 2; s.ter.seed = 4; s.ter.freq = .012f; s.ter.height = 30; s.ter.base = -3; s.ter.terrace = .85f; s.ter.terraces = 6; s.ter.warp = .5f; s.ter.offset = .7f;
  s.ter.sand = {.86f, .60f, .38f}; s.ter.sandLine = .06f; s.ter.grass = {.80f, .50f, .30f}; s.ter.grassLine = .3f;
  s.ter.rock = {.78f, .42f, .25f}; s.ter.rock2 = {.52f, .24f, .17f}; s.ter.strata = 1.6f; s.ter.snowLine = 2; s.ter.bump = .8f;
  s.wat.enabled = 0; s.ground.level = 0;
  add(s, Box, {4, 9, -30}, {14, 10, 3.4f}, 0, Positive, 1, {0, -14, 0});
  add(s, Sphere, {4, 8, -30}, {17, 11.5f, 5}, 0, Intersect, 1, {0, -14, 0});
  add(s, Sphere, {4, 3, -30}, {9.5f, 12, 12}, 0, Negative, 1, {0, -14, 0});
  add(s, Sphere, {-14, 3.2f, -44}, vec3(3), 1);
  add(s, Crystal, {12, 4.5f, -46}, {2, 4, 2}, 2, Positive, 0, {8, 20, 6});
  s.ter.basin = 60; s.ter.basinX = 0; s.ter.basinZ = -52;
  return s;
}
Scene glassTemple() {
  Scene s;
  s.mats = {marble(), checker({.90f, .88f, .84f}, {.16f, .18f, .26f}, .5f), glass(), gold(), chrome()};
  look(s, {-19, 9.5f, -40}, 27, -9, 52, 42);
  s.sky.sunAz = -50; s.sky.sunEl = 38; s.sky.cover = .55f; s.sky.cirrus = .3f; s.sky.zenith = {.10f, .20f, .55f};
  s.ter.seed = 23; s.ter.freq = .013f; s.ter.height = 46; s.ter.base = -14; s.ter.edge = .5f;
  s.wat.level = 0; s.wat.ripple = .06f; s.wat.color = {.03f, .20f, .26f};
  add(s, Cylinder, {0, .2f, 0}, {17, .8f, 17}, 0);
  add(s, Cylinder, {0, 1.3f, 0}, {15, .4f, 15}, 1);
  for (int i = 0; i < 8; ++i) {
    const float a = (float(i) + .5f) * .7853982f, x = 12.5f * std::cos(a), z = 12.5f * std::sin(a);
    add(s, Cylinder, {x, 6.6f, z}, {.85f, 5, .85f}, 0);
    add(s, Box, {x, 11.7f, z}, {1.2f, .35f, 1.2f}, 0, Positive, 0, {0, -57.2958f * a, 0});
  }
  add(s, Cylinder, {0, 12.8f, 0}, {14.2f, .8f, 14.2f}, 0, Positive, 1);
  add(s, Cylinder, {0, 12.8f, 0}, {10.6f, 2, 10.6f}, 3, Negative, 1);
  add(s, Cone, {0, 2.7f, 0}, {3, 1.2f, 3}, 3);
  add(s, Sphere, {0, 6.6f, 0}, vec3(3.6f), 2);
  add(s, Sphere, {-7, 2.9f, -6}, vec3(1.3f), 4);
  add(s, Pyramid, {7, 3.1f, -5}, vec3(1.5f), 3, Positive, 0, {0, 25, 0});
  s.ter.basin = 52; s.ter.basinX = -6; s.ter.basinZ = -14;
  return s;
}
Scene alpineLake() {
  Scene s;
  s.mats = {stone()};
  look(s, {10, 9, -92}, -6, 3, 50, 70);
  s.sky.sunAz = -70; s.sky.sunEl = 27; s.sky.cover = .48f; s.sky.haze = .10f; s.sky.hazeHeight = 24;
  s.ter.seed = 42; s.ter.freq = .012f; s.ter.height = 62; s.ter.base = -11; s.ter.warp = .35f; s.ter.snowLine = .50f; s.ter.grassLine = .30f; s.ter.slope = .68f;
  s.ter.grass = {.16f, .27f, .11f}; s.ter.rock = {.42f, .41f, .42f}; s.ter.rock2 = {.27f, .27f, .30f};
  s.wat.color = {.02f, .13f, .20f}; s.wat.ripple = .05f; s.wat.reflect_ = .6f;
  s.ter.basin = 66; s.ter.basinX = 4; s.ter.basinZ = -52;
  return s;
}
Scene violetWorld() {
  Scene s;
  s.mats = {chrome(), glass({.8f, 1.f, .85f}), tex(7, {.16f, .10f, .24f}, {.75f, .30f, .60f}, {1.f, .85f, .55f}, .35f, 1.5f), gold()};
  s.mats[2].reflect_ = .15f;
  look(s, {0, 15, -84}, 0, -4, 58, 55);
  s.sky.sunAz = -24; s.sky.sunEl = 17; s.sky.sunSize = 5; s.sky.glow = .8f; s.sky.sunColor = {1.f, .82f, .92f};
  s.sky.zenith = {.10f, .03f, .24f}; s.sky.horizon = {.80f, .36f, .62f}; s.sky.gradient = .5f; s.sky.stars = .7f;
  s.sky.ambientColor = {.56f, .40f, .72f}; s.sky.hazeColor = {.66f, .34f, .62f}; s.sky.haze = .26f; s.sky.hazeHeight = 10;
  s.sky.cloudLit = {1.f, .70f, .80f}; s.sky.cloudDark = {.34f, .16f, .44f}; s.sky.cover = .42f; s.sky.cirrus = .75f;
  s.ter.type = 1; s.ter.seed = 77; s.ter.freq = .02f; s.ter.height = 32; s.ter.base = -8; s.ter.sharp = 1.7f; s.ter.strata = 1.4f;
  s.ter.sand = {.50f, .30f, .52f}; s.ter.grass = {.30f, .46f, .50f}; s.ter.rock = {.42f, .28f, .50f}; s.ter.rock2 = {.24f, .14f, .34f}; s.ter.snow = {.96f, .80f, .92f};
  s.wat.color = {.05f, .24f, .20f}; s.wat.reflect_ = .6f;
  add(s, Sphere, {-16, 20, -18}, vec3(8), 2);
  add(s, Sphere, {13, 13, -40}, vec3(3.6f), 0);
  add(s, Crystal, {3, 8, -48}, {1.7f, 4, 1.7f}, 1, Positive, 0, {0, 20, 10});
  add(s, Cylinder, {-16, 20, -18}, {13, .3f, 13}, 3, Positive, 1, {18, 0, 14});
  add(s, Cylinder, {-16, 20, -18}, {10, 1, 10}, 3, Negative, 1, {18, 0, 14});
  s.ter.basin = 56; s.ter.basinX = 0; s.ter.basinZ = -50;
  return s;
}
Scene moonlitFjord() {
  Scene s;
  s.mats = {solid({.9f, .9f, 1.f}), chrome(), glass()};
  look(s, {-8, 10, -86}, 5, 2, 54, 60);
  s.sky.sunAz = 24; s.sky.sunEl = 21; s.sky.sunSize = 3.2f; s.sky.glow = .45f; s.sky.sunColor = {.74f, .82f, 1.f};
  s.sky.zenith = {.01f, .02f, .08f}; s.sky.horizon = {.12f, .18f, .36f}; s.sky.ambientColor = {.16f, .22f, .42f}; s.sky.ambient = 1.f;
  s.sky.hazeColor = {.17f, .24f, .42f}; s.sky.haze = .13f; s.sky.stars = 1; s.sky.cover = .40f; s.sky.cloudLit = {.52f, .60f, .80f}; s.sky.cloudDark = {.08f, .10f, .22f}; s.sky.cirrus = .2f;
  s.ter.seed = 58; s.ter.freq = .015f; s.ter.height = 48; s.ter.base = -12; s.ter.snowLine = .45f; s.ter.grassLine = .2f;
  s.wat.color = {.01f, .04f, .10f}; s.wat.reflect_ = .7f; s.wat.ripple = .12f;
  add(s, Pyramid, {8, 4, -42}, vec3(5), 1, Positive, 0, {0, 30, 0});
  s.ter.basin = 58; s.ter.basinX = 0; s.ter.basinZ = -52;
  return s;
}
Scene dawnMist() {
  Scene s;
  s.mats = {gold()};
  look(s, {0, 24, -100}, 0, -7, 50, 80);
  s.sky.sunAz = -58; s.sky.sunEl = 13; s.sky.glow = .9f; s.sky.sunColor = {1.f, .84f, .60f}; s.sky.zenith = {.26f, .38f, .62f}; s.sky.horizon = {.98f, .82f, .66f};
  s.sky.hazeColor = {.95f, .80f, .70f}; s.sky.haze = 1.5f; s.sky.hazeHeight = 9; s.sky.cover = .3f; s.sky.cirrus = .7f; s.sky.ambientColor = {.62f, .58f, .68f};
  s.sky.rainbow = 0;
  s.ter.type = 1; s.ter.seed = 91; s.ter.freq = .02f; s.ter.height = 40; s.ter.base = -10; s.ter.snowLine = 1.5f; s.ter.grassLine = .8f; s.ter.slope = .6f; s.ter.grass = {.22f, .34f, .20f};
  s.wat.ripple = .04f;
  s.ter.basin = 45; s.ter.basinX = 0; s.ter.basinZ = -90;
  return s;
}
Scene primitivePlayground() {
  Scene s;
  s.mats = {checker({.92f, .90f, .82f}, {.62f, .16f, .14f}, .16f), chrome(), glass(), tex(3, {.72f, .46f, .24f}, {.52f, .30f, .14f}, {.36f, .19f, .08f}, .8f, .8f),
            marble(), gold(), tex(4, {.30f, .52f, .48f}, {.16f, .34f, .32f}, {.05f, .12f, .14f}, 1.6f), tex(1, {.20f, .34f, .80f}, {.86f, .88f, .96f}, {1, 1, 1}, .5f)};
  s.mats[6].reflect_ = .12f;
  look(s, {0, 12, -44}, 0, -13, 48, 42);
  s.sky.sunAz = -130; s.sky.sunEl = 42; s.sky.cover = .5f; s.sky.haze = .12f; s.sky.rainbow = .55f; s.sky.hazeHeight = 12;
  s.ter.enabled = 0; s.wat.enabled = 0; s.ground = {0, 0};
  add(s, Sphere, {0, 5, 6}, vec3(5), 1);
  add(s, Sphere, {-9, 3, -8}, vec3(3), 2);
  add(s, Box, {11, 2.5f, -3}, vec3(2.5f), 3, Positive, 0, {0, 28, 0});
  add(s, Cone, {-13, 4, 6}, {3, 4, 3}, 4);
  add(s, Cylinder, {15, 4, 10}, {2.4f, 4, 2.4f}, 6);
  add(s, Pyramid, {3.5f, 2, -13}, vec3(2), 5, Positive, 0, {0, 40, 0});
  add(s, Crystal, {-20, 4, -2}, {2.2f, 4, 2.2f}, 2, Positive, 0, {0, 15, 0});
  add(s, Box, {21, 3, -4}, vec3(3), 7, Positive, 1, {0, -20, 0});
  add(s, Sphere, {21, 3, -4}, vec3(3.8f), 5, Negative, 1);
  add(s, Sphere, {21, 3, -4}, vec3(1.9f), 1);
  return s;
}
struct Preset { const char* name; Scene (*build)(); };
constexpr Preset kPresets[] = {{"Sunset Archipelago", sunsetArchipelago}, {"Mesa Arch", mesaArch}, {"Glass Temple", glassTemple}, {"Alpine Lake", alpineLake},
                               {"Violet World", violetWorld}, {"Moonlit Fjord", moonlitFjord}, {"Dawn Mist", dawnMist}, {"Primitive Playground", primitivePlayground}};
}  // namespace
int presetCount() { return int(std::size(kPresets)); }
const char* presetName(int i) { return kPresets[std::clamp(i, 0, presetCount() - 1)].name; }
Scene makePreset(int i) {
  i = std::clamp(i, 0, presetCount() - 1);
  Scene s = kPresets[i].build();
  s.name = kPresets[i].name;
  return s;
}
