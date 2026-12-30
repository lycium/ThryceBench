#include "render.h"
#include "noise.h"
#include "dither.h"
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstring>
#include <mutex>
#include <thread>
#include <vector>
#include <functional>

namespace th {

// ---------------------------------------------------------------------------
// helpers
// ---------------------------------------------------------------------------
static inline Vec3 unpackCol(uint32_t c) {
  return {((c >> 16) & 255) * (1.f / 255.f), ((c >> 8) & 255) * (1.f / 255.f), (c & 255) * (1.f / 255.f)};
}
static inline float saturate1(float v) { return v < 0 ? 0 : (v > 1 ? 1 : v); }
static inline Vec3 mul3(Vec3 a, Vec3 b) { return {a.x * b.x, a.y * b.y, a.z * b.z}; }

static const float TERRAIN_FAR = 550.f;
static const int MAX_DEPTH = 6;
static const int SKY_LW = 512, SKY_LH = 256;

// ---------------------------------------------------------------------------
// persistent worker pool
// ---------------------------------------------------------------------------
namespace {
struct Pool {
  std::vector<std::thread> workers;
  std::mutex mtx;
  std::condition_variable cvWork, cvDone;
  std::function<void(int)> job;
  int total = 0, next = 0, running = 0, gen = 0, nthreads = 1;

  Pool() {
    nthreads = (int)std::thread::hardware_concurrency();
    if (nthreads < 1) nthreads = 1;
    workers.reserve(nthreads > 1 ? nthreads - 1 : 0);
    for (int i = 0; i < nthreads - 1; i++) workers.emplace_back([this] { loop(); });
  }
  ~Pool() {
    {
      std::lock_guard<std::mutex> lk(mtx);
      job = nullptr; total = 0; gen++;
    }
    cvWork.notify_all();
    for (auto& t : workers) t.join();
  }
  void loop() {
    int mygen = 0;
    for (;;) {
      std::unique_lock<std::mutex> lk(mtx);
      cvWork.wait(lk, [&] { return gen != mygen; });
      mygen = gen;
      if (!job) return;
      lk.unlock();
      run();
      lk.lock();
      if (--running == 0) cvDone.notify_one();
    }
  }
  void run() {
    for (;;) {
      int idx;
      {
        std::lock_guard<std::mutex> lk(mtx);
        idx = next++;
        if (idx >= total) return;
      }
      job(idx);
    }
  }
  void parallel(int totalTasks, int useThreads, const std::function<void(int)>& f) {
    useThreads = std::min(useThreads, nthreads);
    if (useThreads <= 1 || totalTasks <= 1) {
      for (int i = 0; i < totalTasks; i++) f(i);
      return;
    }
    {
      std::lock_guard<std::mutex> lk(mtx);
      job = f; total = totalTasks; next = 0;
      running = (int)workers.size();
      gen++;
    }
    cvWork.notify_all();
    run();
    std::unique_lock<std::mutex> lk(mtx);
    cvDone.wait(lk, [&] { return running == 0; });
    job = nullptr;
  }
  static Pool& get() { static Pool p; return p; }
};
} // namespace

static int effThreads(int want) {
  int hw = (int)std::thread::hardware_concurrency();
  if (hw < 1) hw = 1;
  if (want <= 0) want = hw;
  return std::min(want, hw);
}

// ---------------------------------------------------------------------------
// terrain height field (Perlin / Musgrave flavoured)
// ---------------------------------------------------------------------------
// Single shared octave lattice feeds both the fbm and the ridged multifractal
// halves of the Musgrave blend (one gradient-noise fetch per octave), and
// `minWave` applies distance LOD: octaves finer than the pixel footprint are
// skipped so far terrain stays cheap to march.
static inline float terrainHeightLOD(const TerrainParams& t, float x, float z, float minWave) {
  float f = t.freq;
  float wx = x, wz = z;
  if (t.warp > 0.001f) {
    float w = t.warp * 10.f;
    wx += Noise::perlin2(x * f * 0.6f + 11.3f * t.seed, z * f * 0.6f + 5.7f * t.seed) * w;
    wz += Noise::perlin2(x * f * 0.6f + 37.1f * t.seed, z * f * 0.6f + 19.2f * t.seed) * w;
  }
  float px = wx * f + 7.9f * t.seed, pz = wz * f + 3.3f * t.seed;
  float sumF = 0.f, sumR = 0.f, tot = 0.f, amp = 1.f, fF = 1.f, pw = 1.f;
  for (int i = 0; i < t.oct; i++) {
    float n = Noise::perlin2(px * fF, pz * fF);
    float a = amp;
    if (minWave > 0.f && i >= 1) {
      // smooth octave fade near the pixel footprint (no popping)
      float ratio = 1.f / (f * fF * minWave);
      float fade = saturate1((ratio - 1.1f) * 1.4f);
      if (fade <= 0.f) break;
      a *= fade;
    }
    sumF += a * n;
    float rr = 1.f - std::fabs(n);
    rr *= rr;
    sumR += a * rr * pw;
    pw = rr * 0.5f + 0.5f;
    tot += a; amp *= 0.5f; fF *= 2.05f;
  }
  float n1 = sumF / tot * 0.5f + 0.5f;
  float n2 = sumR / tot;
  float n = lerpf(n1, n2, t.ridged);
  n = std::pow(saturate1(n), t.exponent);
  float h = n * t.height + t.offset;
  if (minWave < 0.18f / (t.freq + 1e-6f))
    h += Noise::perlin2(wx * f * 5.3f + 2.1f, wz * f * 5.3f + 6.4f) * t.height * 0.03f;
  if (t.terrace > 0.001f) {
    float T = std::max(0.3f, t.height * 0.11f);
    float q = std::floor(h / T) * T;
    float fr = h / T - std::floor(h / T);
    float cliff = 0.06f + 0.12f * (1.f - t.terrace);
    h = q + T * smoothstep(0.5f - cliff, 0.5f + cliff, fr);
  }
  return h;
}

float terrainHeightAt(const Scene& s, float x, float z) {
  if (!s.terrain.enabled) return s.terrain.offset;
  return terrainHeightLOD(s.terrain, x, z, 0.f);
}

static float terrainSlopeBound(const TerrainParams& t) {
  float s = t.height * t.freq * (1.6f + 2.2f * t.ridged) * (1.f + 0.4f * t.terrace);
  s += t.freq * t.height * 0.25f;
  s += t.warp * 10.f * t.freq * 1.2f;
  return std::max(0.5f, s);
}

// ---------------------------------------------------------------------------
// frame context
// ---------------------------------------------------------------------------
namespace {

struct ObJS {
  const Object* o;
  Mat4 fwd, inv, invT;
  Box3 bb;
  int id;
};

struct FrameCtx {
  const Scene* sc;
  std::vector<ObJS> obs;                    // visible, non-csg-consumed
  std::vector<int> idToSlot;                // scene.objects index -> slot in obs (-1 if absent)
  std::vector<std::pair<int, Box3>> compounds; // csg items: (item idx, bounds)
  std::vector<char> consumed;               // per object: consumed by csg
  Vec3 sunDir, sunCol, ambCol;
  float sunInt;
  const float* lut = nullptr;
  Vec3 camPos;
};

// --- local primitive intersections -----------------------------------------
static bool iSphere(const Ray& r, float& t, Vec3& n) {
  const float a = dot(r.d, r.d);          // <1 or >1 for scaled objects
  const float b = dot(r.o, r.d);
  const float c = dot(r.o, r.o) - 1.f;
  float disc = b * b - a * c;
  if (disc <= 0) return false;
  float s = std::sqrt(disc);
  float t0 = (-b - s) / a;
  if (t0 <= t) t0 = (-b + s) / a;
  if (t0 <= t) return false;
  t = t0; n = r.o + r.d * t; return true;
}
static bool iBox(const Ray& r, float& t, Vec3& n) {
  float t0 = 0, t1 = 1e30f; int ax = -1; float sg = 0;
  for (int i = 0; i < 3; i++) {
    float inv = 1.f / r.d[i];
    float a = (-0.5f - r.o[i]) * inv, b = (0.5f - r.o[i]) * inv;
    float s = 1.f;
    if (a > b) { std::swap(a, b); s = -1.f; }
    if (a > t0) { t0 = a; ax = i; sg = s; }
    if (b < t1) t1 = b;
    if (t0 > t1) return false;
  }
  if (t1 <= t) return false;
  float tt = t0 > 0.f ? t0 : t1;
  if (tt <= t) return false;
  t = tt;
  n = Vec3(0);
  if (ax >= 0) n[ax] = (tt == t0) ? sg : -sg;
  return true;
}
static bool iPlane(const Ray& r, float& t, Vec3& n) { // y=0, solid below
  if (std::fabs(r.d.y) < 1e-9f) return false;
  float tt = -r.o.y / r.d.y;
  if (tt <= t) return false;
  t = tt; n = {0, r.d.y < 0 ? 1.f : -1.f, 0};
  return true;
}

static bool objHit(const ObJS& ob, const Ray& rw, float tmin, float& t, Vec3& nworld) {
  Ray r;
  r.o = ob.inv.px(rw.o);
  r.d = ob.inv.pd(rw.d);
  float tloc = tmin; Vec3 nloc;
  bool h = ob.o->type == PRIM_SPHERE ? iSphere(r, tloc, nloc)
         : ob.o->type == PRIM_BOX ? iBox(r, tloc, nloc)
         : iPlane(r, tloc, nloc);
  if (!h) return false;
  t = tloc;
  nworld = normalize(ob.invT.pd(nloc));
  return true;
}

static bool objInside(const ObJS& ob, Vec3 wp) {
  Vec3 p = ob.inv.px(wp);
  switch (ob.o->type) {
  case PRIM_SPHERE: return length2(p) < 1.0001f;
  case PRIM_BOX: return std::fabs(p.x) < .5001f && std::fabs(p.y) < .5001f && std::fabs(p.z) < .5001f;
  default: return p.y < 1e-4f;
  }
}

struct CSGSurf { float t; Vec3 n; int src; };

static void gatherLeaf(const ObJS& ob, const Ray& rw, float tmax, std::vector<CSGSurf>& out) {
  float t = 0, th = 0; Vec3 n;
  for (int k = 0; k < 6; k++) {
    if (!objHit(ob, rw, t, th, n)) break;
    if (th > tmax) break;
    out.push_back({th, n, ob.id});
    t = th + 1e-4f * std::max(1.f, th);
  }
}

// --- CSG (robust boundary-transition evaluation) ----------------------------
struct CSGEval {
  const FrameCtx* fc;
  const Scene* sc;

  bool insideId(int id, Vec3 p) const {
    if (id >= 0) {
      int slot = fc->idToSlot[id];
      return slot >= 0 && objInside(fc->obs[slot], p);
    }
    return insideItem(-id - 2, p);
  }
  bool insideItem(int item, Vec3 p) const {
    const CSGItem& it = sc->csg[item];
    bool a = insideId(it.a, p);
    if (it.b < 0) return a;
    bool b = insideId(it.b, p);
    switch (it.op) {
    case CSG_UNION: return a || b;
    case CSG_SUB: return a && !b;
    default: return a && b;
    }
  }
  void gatherId(int id, const Ray& rw, float tmax, std::vector<CSGSurf>& hits) const {
    if (id >= 0) {
      int slot = fc->idToSlot[id];
      if (slot >= 0) gatherLeaf(fc->obs[slot], rw, tmax, hits);
      return;
    }
    const CSGItem& c = sc->csg[-id - 2];
    gatherId(c.a, rw, tmax, hits);
    if (c.b >= 0) gatherId(c.b, rw, tmax, hits);
  }
  bool intersectItem(int item, const Ray& rw, float tmax, float& tHit, Vec3& nHit, int& srcOut) const {
    std::vector<CSGSurf> hits;
    const CSGItem& it = sc->csg[item];
    gatherId(it.a, rw, tmax, hits);
    if (it.b >= 0) gatherId(it.b, rw, tmax, hits);
    std::sort(hits.begin(), hits.end(),
              [](const CSGSurf& a, const CSGSurf& b) { return a.t < b.t; });
    for (size_t i = 0; i < hits.size(); i++) {
      float th = hits[i].t;
      if (th <= 1e-4f) continue;
      float e = 1e-3f * std::max(1.f, th);
      Vec3 before = rw.o + rw.d * std::max(0.f, th - e);
      Vec3 after = rw.o + rw.d * (th + e);
      if (!insideItem(item, before) && insideItem(item, after)) {
        tHit = th;
        Vec3 n = hits[i].n;
        nHit = dot(n, rw.d) > 0 ? -n : n;
        srcOut = hits[i].src;
        return true;
      }
    }
    return false;
  }
};

// --- terrain intersection ----------------------------------------------------
struct TerrainHit { float t; Vec3 p, n; };

// pixel world-size at distance t drives octave LOD while marching
static inline float pixelFootprint(float t) {
  return 0.0035f * t;
}

static bool marchTerrain(const FrameCtx& fc, const Ray& r, float tmin, float tmax, bool anyHit, TerrainHit& out) {
  const TerrainParams& tp = fc.sc->terrain;
  if (!tp.enabled || tmax <= tmin) return false;
  float slope = terrainSlopeBound(tp);
  float top = tp.height + tp.offset + 2.f;
  float bottom = std::min(tp.offset, fc.sc->water.enabled ? fc.sc->water.level : tp.offset) - 1.f;

  float tend = std::min(tmax, TERRAIN_FAR);
  if (r.d.y < -1e-7f) tend = std::min(tend, (bottom - r.o.y) / r.d.y);
  else {
    // upward (or horizontal) rays: cannot hit terrain above the global max
    if (r.o.y > top) return false;
    float dy = std::max(r.d.y, 1e-4f);
    tend = std::min(tend, (top - r.o.y) / dy);
  }
  if (tend <= tmin) return false;

  float t = tmin;
  float fpScale = anyHit ? 3.f : 1.f;
  Vec3 p0 = r.o + r.d * t;
  if (p0.y < terrainHeightLOD(tp, p0.x, p0.z, 0.f)) {
    out.t = t; out.p = p0; out.n = {0, 1, 0};
    return true;
  }

  float tPrev = t;
  int iter = 0;
  while (t < tend && iter++ < 200) {
    Vec3 p = r.o + r.d * t;
    float minWave = pixelFootprint(t) * fpScale;
    float h = terrainHeightLOD(tp, p.x, p.z, minWave);
    float gap = p.y - h;
    if (gap <= 0.f) {
      float lo = tPrev, hi = t;
      for (int k = 0; k < 14; k++) {
        float m = 0.5f * (lo + hi);
        Vec3 pm = r.o + r.d * m;
        if (pm.y - terrainHeightLOD(tp, pm.x, pm.z, minWave * 0.35f) > 0) lo = m; else hi = m;
      }
      float tf = 0.5f * (lo + hi);
      Vec3 pf = r.o + r.d * tf;
      float e = 0.05f * (1.f + tf * 0.02f);
      float nw = minWave * 0.35f;
      float hl = terrainHeightLOD(tp, pf.x - e, pf.z, nw);
      float hr = terrainHeightLOD(tp, pf.x + e, pf.z, nw);
      float hd = terrainHeightLOD(tp, pf.x, pf.z - e, nw);
      float hu = terrainHeightLOD(tp, pf.x, pf.z + e, nw);
      out.t = tf; out.p = pf;
      out.n = normalize(Vec3((hl - hr) / (2 * e), 1.f, (hd - hu) / (2 * e)));
      return true;
    }
    float step = gap / (slope + std::fabs(r.d.y) + 1e-6f) * 0.94f;
    float minStep = (anyHit ? 0.12f : 0.03f) + t * (anyHit ? 0.005f : 0.0022f);
    step = std::max(step, minStep);
    step = std::min(step, std::max(0.5f, t * 0.06f));
    tPrev = t;
    t += step;
  }
  return false;
}

// ---------------------------------------------------------------------------
// procedural textures
// ---------------------------------------------------------------------------
static Vec3 texColor(const Material& m, Vec3 lp) {
  Vec3 cA = unpackCol(m.colA), cB = unpackCol(m.colB);
  float s = m.texScale;
  switch (m.tex) {
  case TEX_SOLID: return cA;
  case TEX_CHECKER: {
    Vec3 q = lp * s;
    int x = (int)std::floor(q.x), y = (int)std::floor(q.y), z = (int)std::floor(q.z);
    return (((x + y + z) & 1) ? cA : cB);
  }
  case TEX_STRIPES: {
    Vec3 q = lp * s;
    float v = q.y * 2.f + q.x * 0.35f;
    float f = v - std::floor(v);
    return (f < 0.5f ? cA : cB);
  }
  case TEX_MARBLE: {
    Vec3 q = lp * s;
    float t = Noise::turbulence2(q.x + q.y * 0.35f, q.z + q.y * 0.35f, m.oct, 2.f, 0.55f);
    float v = std::sin((q.x + q.z) * 4.71f + t * 12.f * m.turb + q.y * 1.3f);
    return lerpf(cA, cB, v * 0.5f + 0.5f);
  }
  case TEX_GRANITE: {
    Vec3 q = lp * s;
    float n = Noise::fbm2(q.x * 3.f + q.y, q.z * 3.f, m.oct) * 0.5f + 0.5f;
    float sp = Noise::perlin2(q.x * 23.f, q.z * 23.f + q.y * 7.f) * 0.5f + 0.5f;
    n = smoothstep(0.5f - m.turb * 0.32f, 0.5f + m.turb * 0.32f, n);
    Vec3 c = lerpf(cA, cB, n);
    if (sp > 0.982f) c += Vec3(1, 1, 1) * ((sp - 0.982f) * 55.f);
    return c;
  }
  case TEX_WOOD: {
    Vec3 q = lp * s;
    float r = std::sqrt(q.x * q.x + q.z * q.z) * 3.f + Noise::fbm2(q.x * 0.5f, q.z * 0.5f, m.oct) * 4.f * m.turb;
    float v = std::sin(r * 6.283f) * 0.5f + 0.5f;
    return lerpf(cA, cB, smoothstep(0.25f, 0.75f, v));
  }
  case TEX_CLOUD: {
    Vec3 q = lp * s;
    float n = Noise::fbm2(q.x + q.y * 0.5f, q.z + q.y * 0.5f, m.oct) * 0.5f + 0.5f;
    return lerpf(cA, cB, smoothstep(0.35f, 0.75f, n));
  }
  case TEX_LATTICE: {
    Vec3 q = lp * s;
    float gx = std::fabs(q.x - std::round(q.x));
    float gy = std::fabs(q.y - std::round(q.y));
    float gz = std::fabs(q.z - std::round(q.z));
    float g = std::min({gx, gy, gz});
    float line = 1.f - smoothstep(0.015f, 0.05f, g);
    return lerpf(cA, cB, line);
  }
  case TEX_SPARKLE: {
    Vec3 q = lp * (s * 40.f);
    uint64_t hx = splitmix64(((uint64_t)(int)std::floor(q.x) * 0x9E37u) ^
                             ((uint64_t)(int)std::floor(q.y) * 0xBF58u) ^
                             ((uint64_t)(int)std::floor(q.z) * 0x94D0u));
    float g = hashFloat01(hx);
    return g > 0.978f ? cB : cA;
  }
  case TEX_TERRAIN_LAYERS:
  default:
    return cA;
  }
}

// full terrain surface colour: height/slope layered (Bryce terrain materials)
static Vec3 terrainColor(const FrameCtx& fc, Vec3 p, Vec3 n) {
  const Material& m = fc.sc->terrain.m;
  Vec3 low = unpackCol(m.colA), high = unpackCol(m.colB);
  float water = fc.sc->water.enabled ? fc.sc->water.level : fc.sc->terrain.offset;
  float hh = (p.y - water) / std::max(0.5f, fc.sc->terrain.height);
  float detail = Noise::fbm2(p.x * 0.3f, p.z * 0.3f, 3) * 0.5f + 0.5f;
  float detail2 = Noise::fbm2(p.x * 0.06f + 17.f, p.z * 0.06f - 9.f, 2) * 0.5f + 0.5f;

  // low-frequency variation only: high-freq mottling looks like noise, not rock
  Vec3 base = low * (0.9f + 0.18f * detail2);
  Vec3 rock = lerpf(low, high, 0.4f) * (0.85f + 0.18f * detail2);
  float rockAmt = smoothstep(0.95f, 0.25f, n.y) * (0.7f + 0.3f * detail2) * 0.75f;
  float topAmt = smoothstep(0.62f, 0.9f, hh) * smoothstep(0.5f, 0.8f, n.y);
  topAmt *= (0.75f + 0.25f * detail);

  Vec3 c = lerpf(base, rock, rockAmt);
  c = lerpf(c, high, topAmt);
  return lerpf(low * (0.95f + 0.1f * detail), c, fc.sc->terrain.colorMix);
}

// ---------------------------------------------------------------------------
// sky
// ---------------------------------------------------------------------------
static Vec3 skyClear(const FrameCtx& fc, Vec3 d) {
  const SkyParams& sp = fc.sc->sky;
  Vec3 zen = unpackCol(sp.zenith), hor = unpackCol(sp.horizon);
  float y = d.y;
  float t = std::pow(1.f - saturate1(y), 2.6f);
  Vec3 c = lerpf(zen, hor, t);
  if (y < 0.f) { // below horizon: darken ground haze
    c = lerpf(c, c * 0.55f, saturate1(-y * 3.f));
  }
  float mu = dot(d, fc.sunDir);
  if (mu > 0.f) {
    c += unpackCol(sp.sunCol) * sp.sunIntensity * (std::pow(mu, 12.f) * 0.16f + std::pow(mu, 96.f) * 0.45f) * sp.glow;
    float disk = smoothstep(1.f - sp.sunSize * 3.0f, 1.f - sp.sunSize * 0.5f, mu);
    c += unpackCol(sp.sunCol) * disk * sp.sunIntensity * 2.2f;
  }
  // horizon haze band
  float hz = std::exp(-std::fabs(y) * 6.5f) * sp.haze * 0.32f;
  c = lerpf(c, lerpf(hor, Vec3(1.f, 0.93f, 0.85f), 0.25f), saturate1(hz));
  return c;
}

static float cloudDensityAt(const FrameCtx& fc, Vec3 p) {
  const SkyParams& sp = fc.sc->sky;
  float cs = sp.cloudScale;
  float drift = fc.sc->time * sp.cloudDrift;
  // billowy top: low-frequency mounds modulate the effective cloud ceiling
  float mound = Noise::fbm2(p.x * cs * 0.7f + drift, p.z * cs * 0.7f + drift * 0.5f, 3) * 0.5f + 0.5f;
  float base = sp.cloudAlt;
  float topY = base + sp.cloudThick * (0.35f + 0.7f * mound);
  if (p.y > topY || p.y < base - 0.5f) return 0.f;
  // interior detail density
  float n = Noise::fbm3(p.x * cs + drift, p.y * cs * 0.8f, p.z * cs + drift * 0.6f, 4, 2.1f, 0.5f) * 0.5f + 0.5f;
  n += 0.18f * (Noise::perlin3(p.x * cs * 3.9f - drift, p.y * cs * 2.2f, p.z * cs * 3.9f) * 0.5f + 0.5f) - 0.09f;
  // vertical profile: fade in above base, fade out approaching the bumpy ceiling
  float vfade = smoothstep(base, base + sp.cloudThick * 0.28f, p.y)
              * smoothstep(topY, topY - sp.cloudThick * 0.45f, p.y);
  float dens = saturate1((n + sp.cloudCover - 0.94f) / 0.30f);
  return dens * vfade * sp.cloudDensity;
}

// March the volumetric cloud slab along o+t*d for t in [t0,t1].
// Returns premultiplied cloud colour and the remaining transmittance.
static Vec3 marchClouds(const FrameCtx& fc, Vec3 o, Vec3 d, float t0, float t1,
                        int steps, float& transmittance) {
  const SkyParams& sp = fc.sc->sky;
  float dt = (t1 - t0) / steps;
  Vec3 lightCol = unpackCol(sp.cloudLight), darkCol = unpackCol(sp.cloudDark);
  Vec3 acc(0);
  float accT = 1.f;
  float mu = std::fabs(dot(d, fc.sunDir));
  for (int i = 0; i < steps; i++) {
    float t = t0 + (i + 0.5f) * dt;
    Vec3 p = o + d * t;
    float dens = cloudDensityAt(fc, p);
    if (dens > 0.004f) {
      float lit = 1.f;
      float ls = sp.cloudThick * 0.5f;
      for (int k = 1; k <= 3; k++) {
        float dd = cloudDensityAt(fc, p + fc.sunDir * (ls * k * 0.5f));
        lit *= std::exp(-dd * ls * 1.1f);
      }
      lit = clampf(lit, 0.f, 1.f);
      float shade = lit * (0.35f + 0.65f * saturate1(fc.sunDir.y * 1.3f));
      Vec3 cc = lerpf(darkCol, lightCol, shade);
      cc += unpackCol(sp.sunCol) * std::pow(mu, 22.f) * 0.7f * lit;
      float a = 1.f - std::exp(-dens * dt * 0.7f);
      acc += Vec3(accT * cc.x * a, accT * cc.y * a, accT * cc.z * a);
      accT *= (1.f - a);
      if (accT < 0.02f) break;
    }
  }
  transmittance = accT;
  return acc;
}

// If ray o+t*d (t in [0, tcap]) crosses the cloud slab, fill t0/t1 and steps.
static bool cloudSpan(const FrameCtx& fc, Vec3 o, Vec3 d, float tcap, float stepScale,
                      float& t0, float& t1, int& steps) {
  const SkyParams& sp = fc.sc->sky;
  if (!(sp.clouds && sp.cloudCover > 0.003f)) return false;
  float base = sp.cloudAlt, top = sp.cloudAlt + sp.cloudThick * 1.06f;  // cover billowy ceiling
  if (std::fabs(d.y) < 1e-4f) {
    if (o.y < base || o.y > top) return false;
    t0 = 0.05f; t1 = std::min(tcap, 1800.f);
  } else {
    float inv = 1.f / d.y;
    t0 = (base - o.y) * inv;
    t1 = (top - o.y) * inv;
    if (t0 > t1) std::swap(t0, t1);
    if (t1 <= 0.05f) return false;
    t0 = std::max(t0, 0.05f);
    if (t1 <= t0) return false;
    t1 = std::min(t1, tcap);
    if (t1 <= t0) return false;
  }
  steps = (int)clampf((t1 - t0) * 0.09f * stepScale, 10.f, 30.f);
  return t1 > t0;
}

static Vec3 skyFull(const FrameCtx& fc, Vec3 d) {
  Vec3 clear = skyClear(fc, d);
  float t0, t1;
  int steps;
  if (!cloudSpan(fc, fc.camPos, d, 2200.f, 1.f, t0, t1, steps)) return clear;
  float accT;
  Vec3 acc = marchClouds(fc, fc.camPos, d, t0, t1, steps, accT);
  return acc + clear * accT;
}

static inline Vec3 skySample(const FrameCtx& fc, Vec3 d) {
  if (!fc.lut) return skyFull(fc, d);
  float u = (std::atan2(d.z, d.x) + 3.14159265f) * (1.f / (2 * 3.14159265f));
  float v = std::acos(clampf(d.y, -1.f, 1.f)) * (1.f / 3.14159265f);
  float fx = u * SKY_LW, fy = v * (SKY_LH - 1);
  int x0 = (int)fx, y0 = (int)fy;
  float tx = fx - x0, ty = fy - y0;
  int x1 = (x0 + 1) % SKY_LW, y1 = std::min(y0 + 1, SKY_LH - 1);
  x0 %= SKY_LW;
  const float* L = fc.lut;
  Vec3 c00(L[(y0 * SKY_LW + x0) * 3], L[(y0 * SKY_LW + x0) * 3 + 1], L[(y0 * SKY_LW + x0) * 3 + 2]);
  Vec3 c10(L[(y0 * SKY_LW + x1) * 3], L[(y0 * SKY_LW + x1) * 3 + 1], L[(y0 * SKY_LW + x1) * 3 + 2]);
  Vec3 c01(L[(y1 * SKY_LW + x0) * 3], L[(y1 * SKY_LW + x0) * 3 + 1], L[(y1 * SKY_LW + x0) * 3 + 2]);
  Vec3 c11(L[(y1 * SKY_LW + x1) * 3], L[(y1 * SKY_LW + x1) * 3 + 1], L[(y1 * SKY_LW + x1) * 3 + 2]);
  Vec3 a = c00 + (c10 - c00) * tx;
  Vec3 b = c01 + (c11 - c01) * tx;
  return a + (b - a) * ty;
}

// ---------------------------------------------------------------------------
// water
// ---------------------------------------------------------------------------
// lod = screen footprint in world units: high-frequency chop is dropped as it
// would alias into moire at grazing distances (classic LOD for water)
static float waterHeightAt(const Scene& sc, float x, float z, float lod) {
  const WaterParams& w = sc.water;
  float s = w.rippleScale * 0.4f, tm = sc.time * w.flow;
  float h = Noise::perlin2(x * s + tm, z * s + tm * 0.7f) * 0.6f;
  if (lod < 0.5f) h += Noise::perlin2(x * s * 2.7f + 13.f - tm * 1.4f, z * s * 2.7f) * 0.28f;
  if (lod < 0.2f) h += Noise::perlin2(x * s * 8.3f, z * s * 8.3f - tm * 2.2f) * 0.12f;
  return h * w.ripple;
}
static Vec3 waterNormal(const Scene& sc, Vec3 p, float lod) {
  float e = 0.12f + lod;
  float hL = waterHeightAt(sc, p.x - e, p.z, lod), hR = waterHeightAt(sc, p.x + e, p.z, lod);
  float hD = waterHeightAt(sc, p.x, p.z - e, lod), hU = waterHeightAt(sc, p.x, p.z + e, lod);
  float k = (1.f + sc.water.ripple * 3.f) * (1.f / (1.f + lod * 2.5f));
  return normalize(Vec3((hL - hR) * k / (2 * e) * 0.12f, 1.f, (hD - hU) * k / (2 * e) * 0.12f));
}

// ---------------------------------------------------------------------------
// scene intersection
// ---------------------------------------------------------------------------
struct Hit {
  float t = 1e30f;
  Vec3 p, n;
  const Material* m = nullptr;
  int id = -1;         // >=0 object, -(1000+item) csg, -2 terrain, -3 water
  Vec3 localP;
  bool isWater = false, isTerrain = false;
};

static bool intersectScene(const FrameCtx& fc, const Ray& r, float tmin, float tmax, bool skipWater, Hit& h) {
  float best = tmax;
  bool any = false;
  CSGEval ev{&fc, fc.sc};

  for (const ObJS& ob : fc.obs) {
    if (fc.consumed[ob.id]) continue;  // rendered via its CSG compound
    float t0, t1;
    if (!ob.bb.hit(r.o, r.d, t0, t1) || t0 >= best) continue;
    float t; Vec3 n;
    if (objHit(ob, r, tmin, t, n) && t < best) {
      best = t; any = true;
      h.t = t; h.n = n; h.m = &ob.o->m; h.id = ob.id;
      h.isWater = false; h.isTerrain = false;
      h.localP = ob.inv.px(r.o + r.d * t);
    }
  }
  for (auto& cp : fc.compounds) {
    float t0, t1;
    if (!cp.second.hit(r.o, r.d, t0, t1) || t0 >= best) continue;
    float t;
    Vec3 nn;
    int src = -1;
    if (ev.intersectItem(cp.first, r, best, t, nn, src) && t > tmin && t < best) {
      best = t; any = true;
      h.t = t; h.n = normalize(nn);
      const CSGItem& it = fc.sc->csg[cp.first];
      int matId = src >= 0 ? src : it.a;
      h.m = &fc.sc->objects[matId].m;
      h.id = -(1000 + cp.first);
      h.isWater = false; h.isTerrain = false;
      int ms = (matId >= 0 && matId < (int)fc.idToSlot.size()) ? fc.idToSlot[matId] : -1;
      h.localP = ms >= 0 ? fc.obs[ms].inv.px(r.o + r.d * t) : (r.o + r.d * t);
    }
  }
  const WaterParams& wp = fc.sc->water;
  if (!skipWater && wp.enabled && std::fabs(r.d.y) > 1e-9f) {
    float t = (wp.level - r.o.y) / r.d.y;
    if (t > tmin && t < best) {
      best = t; any = true;
      h.t = t; h.isWater = true; h.isTerrain = false;
      Vec3 p = r.o + r.d * t;
      Vec3 n = waterNormal(*fc.sc, p, t * 0.012f);
      h.n = dot(n, r.d) > 0 ? -n : n;
      h.m = nullptr; h.id = -3;
    }
  }
  if (fc.sc->terrain.enabled && best > 0.f) {
    TerrainHit th;
    if (marchTerrain(fc, r, tmin, std::min(best, TERRAIN_FAR), false, th)) {
      best = th.t; any = true;
      h.t = th.t; h.n = th.n; h.isTerrain = true; h.isWater = false;
      h.m = &fc.sc->terrain.m; h.id = -2;
      h.localP = th.p;
    }
  }
  if (any) h.p = r.o + r.d * h.t;
  return any;
}

static bool occluded(const FrameCtx& fc, Vec3 p, Vec3 L) {
  Ray r{p + L * 0.02f, L};
  for (const ObJS& ob : fc.obs) {
    if (!ob.o->m.shadow || fc.consumed[ob.id]) continue;
    float t0, t1;
    if (!ob.bb.hit(r.o, r.d, t0, t1)) continue;
    float t; Vec3 n;
    if (objHit(ob, r, 1e-3f, t, n)) return true;
  }
  CSGEval ev{&fc, fc.sc};
  for (auto& cp : fc.compounds) {
    float t0, t1;
    if (!cp.second.hit(r.o, r.d, t0, t1)) continue;
    const CSGItem& it = fc.sc->csg[cp.first];
    bool shadowable = fc.sc->objects[it.a].m.shadow && (it.b < 0 || fc.sc->objects[it.b].m.shadow);
    if (!shadowable) continue;
    float t; Vec3 n;
    int src;
    if (ev.intersectItem(cp.first, r, 1e30f, t, n, src)) return true;
  }
  TerrainHit th;
  if (marchTerrain(fc, r, 1e-3f, 600.f, true, th)) return true;
  return false;
}

// ---------------------------------------------------------------------------
// shading & recursive trace
// ---------------------------------------------------------------------------
static Vec3 bumpNormal(const ObJS* ob, Hit& h) {
  const Material& m = *h.m;
  if (m.bump <= 0.001f || !ob) return h.n;
  // tangent basis in local space
  Vec3 nl = normalize(ob->inv.pd(h.n));
  Vec3 a = std::fabs(nl.y) < 0.9f ? Vec3(0, 1, 0) : Vec3(1, 0, 0);
  Vec3 t1 = normalize(cross(nl, a)), t2 = cross(nl, t1);
  float e = 0.012f;
  auto lum = [&](Vec3 lp) {
    Vec3 c = texColor(m, lp);
    return c.x * 0.3f + c.y * 0.59f + c.z * 0.11f;
  };
  float l0 = lum(h.localP);
  float l1 = lum(h.localP + t1 * e), l2 = lum(h.localP + t2 * e);
  Vec3 wt1 = normalize(ob->fwd.pd(t1)), wt2 = normalize(ob->fwd.pd(t2));
  Vec3 nnw = h.n - wt1 * ((l1 - l0) / e) * m.bump * 0.035f - wt2 * ((l2 - l0) / e) * m.bump * 0.035f;
  return normalize(nnw);
}

static Vec3 traceRay(const FrameCtx& fc, const Ray& r0, int depth);

static Vec3 shadeHit(const FrameCtx& fc, Hit& h, const Ray& r, int depth) {
  const Scene& sc = *fc.sc;
  Vec3 n = h.n;
  const ObJS* ob = nullptr;
  if (h.id >= 0) { for (const ObJS& o2 : fc.obs) if (o2.id == h.id) { ob = &o2; break; } }

  Vec3 col;
  if (h.isTerrain) col = terrainColor(fc, h.p, n);
  else if (ob) col = texColor(*h.m, h.localP);
  else col = unpackCol(h.m->colA);

  if (!h.isTerrain && ob) n = bumpNormal(ob, h);

  float ndl = dot(n, fc.sunDir);
  float vis = ndl > 0.f ? (occluded(fc, h.p, fc.sunDir) ? 0.f : 1.f) : 0.f;

  Vec3 c(0);
  // sky ambient (tinted, brighter facing up) - very Bryce
  float upFac = 0.55f + 0.45f * saturate1(n.y);
  c += mul3(mul3(fc.ambCol, col), Vec3(1.05f, 1.f, 0.92f)) * (sc.sky.skyAmbient * h.m->amb * upFac);
  if (ndl > 0.f) {
    c += mul3(fc.sunCol, col) * (fc.sunInt * h.m->diff * ndl * vis);
    if (h.m->spec > 0.001f && vis > 0.f) {
      Vec3 hv2 = normalize(fc.sunDir - r.d);
      float nh = std::pow(saturate1(dot(n, hv2)), h.m->specPow);
      c += fc.sunCol * (fc.sunInt * h.m->spec * nh * vis);
    }
  }
  if (h.m->translucy > 0.001f) {
    float back = std::pow(saturate1(dot(-n, fc.sunDir)), 2.f);
    c += mul3(fc.sunCol, col) * (fc.sunInt * h.m->translucy * back * 0.6f);
  }
  c += col * h.m->glow;   // emissive follows surface texture

  if (depth < MAX_DEPTH) {
    // classic Whitted tree with an energy cutoff so deep bounces stay cheap
    float reflCut = depth >= 2 ? 0.15f : 0.02f;
    float refrCut = depth >= 2 ? 0.15f : 0.001f;
    if (h.m->refl > reflCut) {
      Ray rr{h.p + n * 0.005f, reflect(r.d, n)};
      c += h.m->refl * traceRay(fc, rr, depth + 1);
    }
    if (h.m->refr > refrCut) {
      bool entering = dot(n, r.d) < 0.f;
      float eta = entering ? (1.f / h.m->ior) : h.m->ior;
      Vec3 nface = entering ? n : -n;
      Vec3 rd2;
      if (refract(r.d, nface, eta, rd2)) {
        Ray rr{h.p + rd2 * 0.004f - n * 0.002f, rd2};
        Vec3 rc = traceRay(fc, rr, depth + 1);
        if (entering) rc = mul3(rc, unpackCol(h.m->refrCol));
        c += h.m->refr * rc;
      } else if (h.m->refl > reflCut) {
        Ray rr{h.p + n * 0.005f, reflect(r.d, n)};
        c += h.m->refl * traceRay(fc, rr, depth + 1);
      }
    }
  }
  return c;
}

static float fogAmount(const FrameCtx& fc, Vec3 from, float dist, Vec3 d) {
  float k = fc.sc->sky.haze * 0.0042f + 0.0009f;
  float avgY = from.y + d.y * dist * 0.5f;
  k *= std::exp(-std::max(0.f, avgY) * 0.028f);
  float v = dist * k;
  return 1.f - std::exp(-v * v * 1.15f);
}

static Vec3 shadeWater(const FrameCtx& fc, const Hit& h, const Ray& r, int depth) {
  const WaterParams& wp = fc.sc->water;
  Vec3 n = h.n;
  bool entering = r.d.y < 0.f;
  Vec3 wcol = unpackCol(wp.color);

  Vec3 c(0);
  // sun glint (tight Blinn on ripple normal)
  Vec3 hv2 = normalize(fc.sunDir - r.d);
  float glint = std::pow(saturate1(dot(n, hv2)), 220.f);
  c += unpackCol(wp.skyReflect) * glint * fc.sunInt * 2.4f;
  c += mul3(wcol, fc.ambCol) * (0.55f * fc.sc->sky.skyAmbient);

  if (entering) {
    // reflection + refraction with constant (non-Fresnel) split - classic Bryce
    Vec3 reflC(0), refrC(0);
    if (wp.refl > 0.001f && depth < MAX_DEPTH) {
      Ray rr{h.p + n * 0.006f, reflect(r.d, n)};
      reflC = traceRay(fc, rr, depth + 1);
    }
    Vec3 rd2;
    if (depth < MAX_DEPTH && refract(r.d, n, 1.f / wp.ior, rd2)) {
      Ray rr{h.p + rd2 * 0.008f, rd2};
      refrC = traceRay(fc, rr, depth + 1);
    }
    Vec3 tint = lerpf(Vec3(1, 1, 1), wcol * 2.1f, 0.3f);
    c += wcol * 0.28f + reflC * wp.refl + mul3(refrC, tint) * (1.f - wp.refl);
  } else {
    // exiting from below: absorb along underwater path, refract out or mirror (TIR)
    float under = std::max(0.f, (wp.level - r.o.y));
    float path = under / std::max(0.15f, std::fabs(r.d.y)) * 1.4f;
    Vec3 absorb = unpackCol(wp.color) * 2.f;
    Vec3 coef = (Vec3(1, 1, 1) - absorb) * (0.08f + wp.turbidity * 0.45f);
    Vec3 T = {std::exp(-coef.x * path), std::exp(-coef.y * path), std::exp(-coef.z * path)};
    Vec3 rd2;
    if (depth < MAX_DEPTH && refract(r.d, n, wp.ior, rd2)) {
      Ray rr{h.p + rd2 * 0.008f, rd2};
      c += mul3(T, traceRay(fc, rr, depth + 1));
    } else if (depth < MAX_DEPTH) {
      Ray rr{h.p + n * 0.006f, reflect(r.d, n)};
      c += mul3(T, traceRay(fc, rr, depth + 1));
    }
  }
  return c;
}

static Vec3 traceRay(const FrameCtx& fc, const Ray& r0, int depth) {
  Hit h;
  bool hit = intersectScene(fc, r0, 1e-4f, 1e30f, false, h);
  if (!hit) return skySample(fc, r0.d);
  float f = fogAmount(fc, r0.o, h.t, r0.d);
  Vec3 surf = h.isWater ? shadeWater(fc, h, r0, depth) : shadeHit(fc, h, r0, depth);
  Vec3 fogged = lerpf(surf, skySample(fc, r0.d), h.isWater ? f * 0.6f : f);
  // volumetric clouds floating in front of scene geometry (primary rays only)
  if (depth == 0) {
    float c0, c1;
    int steps;
    if (cloudSpan(fc, r0.o, r0.d, h.t, 1.4f, c0, c1, steps)) {
      float cT;
      Vec3 cAcc = marchClouds(fc, r0.o, r0.d, c0, c1, steps, cT);
      return cAcc + fogged * cT;
    }
  }
  return fogged;
}

} // namespace

// ---------------------------------------------------------------------------
// Renderer: sky LUT, linear render, tonemap+dither
// ---------------------------------------------------------------------------
static uint64_t hashSkyState(const Scene& s, const Camera& cam, bool clouds) {
  uint64_t h = 1469598103934665603ull;
  auto mix = [&h](float f) { uint32_t u; std::memcpy(&u, &f, 4); h ^= u; h *= 1099511628211ull; };
  const SkyParams& sp = s.sky;
  mix(sp.sunAzimuth); mix(sp.sunElevation); mix(sp.sunIntensity); mix(sp.sunSize);
  mix(sp.glow); mix(sp.haze); mix(sp.skyAmbient);
  mix(sp.cloudCover); mix(sp.cloudAlt); mix(sp.cloudThick); mix(sp.cloudDensity);
  mix(sp.cloudScale); mix(sp.cloudDrift);
  h ^= sp.zenith; h *= 1099511628211ull; h ^= sp.horizon; h *= 1099511628211ull;
  h ^= sp.sunCol; h *= 1099511628211ull; h ^= sp.ambientCol; h *= 1099511628211ull;
  h ^= sp.cloudLight; h *= 1099511628211ull; h ^= sp.cloudDark; h *= 1099511628211ull;
  h = h * 31 + (clouds ? 1 : 0) + (sp.clouds ? 2 : 0);
  mix(std::floor(s.time * 8.f));
  mix(std::floor(cam.pos.x * 1.f)); mix(std::floor(cam.pos.y * 0.5f)); mix(std::floor(cam.pos.z * 1.f));
  return h;
}

namespace {
static void fillSkyLUT(const FrameCtx& fc, float* lut, int threads) {
  const int rowsPerTask = 8;
  int tasks = (SKY_LH + rowsPerTask - 1) / rowsPerTask;
  Pool::get().parallel(tasks, threads, [&](int ti) {
    int y0 = ti * rowsPerTask, y1 = std::min(y0 + rowsPerTask, SKY_LH);
    for (int y = y0; y < y1; y++) {
      float v = (float)y / (SKY_LH - 1);   // v = acos(dy)/pi : row 0 is straight up
      float dy = std::cos(3.14159265f * v);
      for (int x = 0; x < SKY_LW; x++) {
        float az = (float)x / SKY_LW * 2.f * 3.14159265f - 3.14159265f;
        float sx = std::cos(az), sz = std::sin(az);
        float se = std::sin(3.14159265f * v);
        Vec3 d{sx * se, dy, sz * se};
        Vec3 c = skyFull(fc, d);
        size_t o = ((size_t)y * SKY_LW + x) * 3;
        lut[o] = c.x; lut[o + 1] = c.y; lut[o + 2] = c.z;
      }
    }
  });
}
} // namespace

static FrameCtx buildCtx(const Scene& sc, const Camera& cam) {
  FrameCtx fc;
  fc.sc = &sc;
  fc.camPos = cam.pos;
  fc.sunDir = sc.sky.sunDir();
  fc.sunCol = unpackCol(sc.sky.sunCol);
  fc.sunInt = sc.sky.sunIntensity;
  fc.ambCol = unpackCol(sc.sky.ambientCol);
  fc.consumed.assign(sc.objects.size(), 0);
  fc.idToSlot.assign(sc.objects.size(), -1);
  for (auto& it : sc.csg) {
    if (it.a >= 0 && it.a < (int)sc.objects.size()) fc.consumed[it.a] = 1;
    if (it.b >= 0 && it.b < (int)sc.objects.size()) fc.consumed[it.b] = 1;
  }
  for (size_t i = 0; i < sc.objects.size(); i++) {
    const Object& o = sc.objects[i];
    if (!o.visible) continue;
    ObJS ob;
    ob.o = &o;
    ob.id = (int)i;
    Mat4 f = makeTRS(o.pos, o.rotDeg, o.scale);
    ob.fwd = f;
    ob.inv = invertAffine(f);
    // invT: transpose of inv linear part
    Mat4 it;
    for (int r = 0; r < 3; r++) for (int c = 0; c < 3; c++) it.m[r * 4 + c] = ob.inv.m[c * 4 + r];
    ob.invT = it;
    // bounds: transform unit cube corners (plane: big slab)
    Box3 bb;
    if (o.type == PRIM_PLANE) {
      float R = 4000.f;
      bb.lo = {-R, o.pos.y - 0.01f, -R};
      bb.hi = {R, o.pos.y + 0.01f, R};
    } else if (o.type == PRIM_SPHERE) {
      for (int c = 0; c < 8; c++) {
        Vec3 cnc{c & 1 ? 1.f : -1.f, c & 2 ? 1.f : -1.f, c & 4 ? 1.f : -1.f};
        bb.grow(f.px(cnc));
      }
    } else {
      for (int c = 0; c < 8; c++) {
        Vec3 cnc{c & 1 ? .5f : -.5f, c & 2 ? .5f : -.5f, c & 4 ? .5f : -.5f};
        bb.grow(f.px(cnc));
      }
    }
    ob.bb = bb;
    fc.idToSlot[i] = (int)fc.obs.size();
    fc.obs.push_back(ob);
  }
  // compounds
  for (size_t i = 0; i < sc.csg.size(); i++) {
    const CSGItem& it = sc.csg[i];
    Box3 bb;
    auto addId = [&](int id, auto&& self) -> void {
      if (id >= 0 && id < (int)sc.objects.size()) {
        const Object& o = sc.objects[id];
        Mat4 f = makeTRS(o.pos, o.rotDeg, o.scale);
        if (o.type == PRIM_PLANE) { bb.grow({-4000, o.pos.y - .01f, -4000}); bb.grow({4000, o.pos.y + .01f, 4000}); }
        else {
          float e = o.type == PRIM_SPHERE ? 1.f : .5f;
          for (int c = 0; c < 8; c++)
            bb.grow(f.px({c & 1 ? e : -e, c & 2 ? e : -e, c & 4 ? e : -e}));
        }
      } else if (id < 0) {
        int ci = -id - 2;
        if (ci >= 0 && ci < (int)sc.csg.size()) {
          const CSGItem& c2 = sc.csg[ci];
          self(c2.a, self);
          if (c2.b >= 0) self(c2.b, self);
        }
      }
    };
    addId(it.a, addId);
    if (it.b >= 0) addId(it.b, addId);
    if (bb.valid()) fc.compounds.push_back({(int)i, bb});
  }
  return fc;
}

void Renderer::renderLinear(const Camera& cam, const RenderOpts& o) {
  const Scene& sc = *sc_;
  Noise::init(1337u);
  FrameCtx fc = buildCtx(sc, cam);
  uint64_t key = hashSkyState(sc, cam, o.clouds);
  if (skyLUT_.empty()) skyLUT_.assign((size_t)SKY_LW * SKY_LH * 3, 0);
  if (key != skyKey_) {
    fillSkyLUT(fc, skyLUT_.data(), effThreads(o.threads));
    skyKey_ = key;
  }
  fc.lut = skyLUT_.data();

  int w = o.width, h = o.height;
  lin_.resize((size_t)w * h * 3);

  Vec3 f = cam.dir();
  Vec3 rr = normalize(cross(f, {0, 1, 0}));
  Vec3 uu = cross(rr, f);
  float th = std::tan(cam.fov * 0.5f * 3.14159265f / 180.f);
  float aspect = (float)w / (float)h;
  int ss = std::max(1, std::min(4, o.ssaa));
  int nsub = ss * ss;

  int band = 4;
  int tasks = (h + band - 1) / band;
  Pool::get().parallel(tasks, effThreads(o.threads), [&](int ti) {
    int y0 = ti * band, y1 = std::min(y0 + band, h);
    for (int y = y0; y < y1; y++) {
      for (int x = 0; x < w; x++) {
        Vec3 acc(0);
        for (int sy = 0; sy < ss; sy++) {
          for (int sx = 0; sx < ss; sx++) {
            float jx = 0, jy = 0;
            if (nsub > 1) {
              uint64_t hs = splitmix64(((uint64_t)x * 1973u) + ((uint64_t)y * 9277u) + ((uint64_t)(sy * ss + sx) << 20) + 7u);
              jx = hashFloat01(hs) - 0.5f; jy = hashFloat01(hs ^ 0x5deece66dull) - 0.5f;
            } else { jx = jy = 0; }
            float px = (x + 0.5f + jx) / w, py = (y + 0.5f - jy) / h;
            Vec3 dir = normalize(f + rr * ((2 * px - 1) * th * aspect) + uu * ((1 - 2 * py) * th));
            Ray ray{cam.pos, dir};
            acc += traceRay(fc, ray, 0);
          }
        }
        float invn = 1.f / nsub;
        size_t idx = ((size_t)y * w + x) * 3;
        lin_[idx] = acc.x * invn; lin_[idx + 1] = acc.y * invn; lin_[idx + 2] = acc.z * invn;
      }
    }
  });
}

void Renderer::tonemapDither(const RenderOpts& o, std::vector<uint16_t>& out565) {
  int w = o.width, h = o.height;
  std::vector<float> disp((size_t)w * h * 3);
  int threads = effThreads(o.threads);
  int band = 32;
  int tasks = (h + band - 1) / band;
  float exposure = o.exposure;
  Pool::get().parallel(tasks, threads, [&](int ti) {
    int y0 = ti * band, y1 = std::min(y0 + band, h);
    for (size_t i = (size_t)y0 * w; i < (size_t)y1 * w; i++) {
      float r = lin_[i * 3] * exposure, g = lin_[i * 3 + 1] * exposure, b = lin_[i * 3 + 2] * exposure;
      // gentle shoulder keeps highlights from clipping harshly (Bryce-like soft roll-off)
      r = r / (1.f + r * 0.14f); g = g / (1.f + g * 0.14f); b = b / (1.f + b * 0.14f);
      // saturation boost for that saturated 90s CG look
      float lum = 0.299f * r + 0.587f * g + 0.114f * b;
      const float sat = 1.18f;
      r = lum + (r - lum) * sat; g = lum + (g - lum) * sat; b = lum + (b - lum) * sat;
      // gamma
      disp[i * 3] = std::pow(saturate1(r), 1.f / 2.2f);
      disp[i * 3 + 1] = std::pow(saturate1(g), 1.f / 2.2f);
      disp[i * 3 + 2] = std::pow(saturate1(b), 1.f / 2.2f);
    }
  });
  out565.resize((size_t)w * h);
  ditherRGB565(disp.data(), out565.data(), w, h, threads, DITHER_FS);
}

void Renderer::renderFrame(const Camera& cam, const RenderOpts& o, std::vector<uint16_t>& out565) {
  auto t0 = std::chrono::steady_clock::now();
  renderLinear(cam, o);
  auto t1 = std::chrono::steady_clock::now();
  tonemapDither(o, out565);
  auto t2 = std::chrono::steady_clock::now();
  lastRTms = std::chrono::duration<double, std::milli>(t1 - t0).count();
  lastDitherMs = std::chrono::duration<double, std::milli>(t2 - t1).count();
}

PickResult Renderer::pick(const Camera& cam, int w, int h, int px, int py) const {
  const Scene& sc = *sc_;
  FrameCtx fc = buildCtx(sc, cam);
  fc.lut = nullptr;
  Vec3 f = cam.dir();
  Vec3 rr = normalize(cross(f, {0, 1, 0}));
  Vec3 uu = cross(rr, f);
  float th = std::tan(cam.fov * 0.5f * 3.14159265f / 180.f);
  float aspect = (float)w / (float)h;
  float x = (px + 0.5f) / w, y = 1.f - (py + 0.5f) / h;
  Vec3 dir = normalize(f + rr * ((2 * x - 1) * th * aspect) + uu * ((2 * y - 1) * th));
  Ray ray{cam.pos, dir};
  Hit hh;
  PickResult pr;
  if (intersectScene(fc, ray, 1e-4f, 1e30f, false, hh)) {
    pr.point = hh.p;
    if (hh.isTerrain) pr.objIdx = -2;
    else if (hh.isWater) pr.objIdx = -3;
    else if (hh.id <= -1000) pr.objIdx = sc.csg[-hh.id - 1000].a; // pick maps csg to operand a
    else pr.objIdx = hh.id;
  }
  return pr;
}

} // namespace th
