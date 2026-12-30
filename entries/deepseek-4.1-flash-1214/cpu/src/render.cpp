#include "render.h"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>
#include "dither.h"
#include "noise.h"

namespace {

double nowMs() {
  using Clock = std::chrono::steady_clock;
  return std::chrono::duration<double, std::milli>(Clock::now().time_since_epoch()).count();
}

inline bool feq(float a, float b) { return a == b; }
inline bool veq(const Vec3& a, const Vec3& b) { return a.x == b.x && a.y == b.y && a.z == b.z; }

bool terrainGeomEqual(const Terrain& a, const Terrain& b) {
  return a.enabled == b.enabled && a.seed == b.seed && feq(a.size, b.size) && feq(a.height, b.height) &&
         feq(a.freq, b.freq) && a.octaves == b.octaves && feq(a.lacunarity, b.lacunarity) &&
         feq(a.gain, b.gain) && feq(a.offset, b.offset) && feq(a.ridged, b.ridged) && feq(a.warp, b.warp) &&
         feq(a.terrace, b.terrace) && a.terraceSteps == b.terraceSteps && feq(a.island, b.island) &&
         feq(a.islandStart, b.islandStart) && feq(a.islandEnd, b.islandEnd) && feq(a.lakeRadius, b.lakeRadius) &&
         feq(a.lakeDepth, b.lakeDepth) && feq(a.lakeX, b.lakeX) && feq(a.lakeZ, b.lakeZ);
}

// ------------------------------------------------------------- terrain grid

inline float terrainHeightSample(const TerrainCache& tc, float x, float z) {
  float fx = (x + tc.half) * tc.invCell, fz = (z + tc.half) * tc.invCell;
  int N = tc.N;
  fx = clampf(fx, 0.0f, float(N) - 1e-4f);
  fz = clampf(fz, 0.0f, float(N) - 1e-4f);
  int cx = int(fx), cz = int(fz);
  float u = fx - float(cx), v = fz - float(cz);
  const float* H = tc.h.data();
  int row = N + 1;
  float h00 = H[cz * row + cx], h10 = H[cz * row + cx + 1];
  float h01 = H[(cz + 1) * row + cx], h11 = H[(cz + 1) * row + cx + 1];
  float a = h00 + (h10 - h00) * u;
  float b = h01 + (h11 - h01) * u;
  return a + (b - a) * v;
}

void buildTerrainCache(TerrainCache& tc, const Terrain& t, ThreadPool& pool) {
  tc.valid = true;
  tc.geom = t;
  const int N = tc.N;
  tc.half = t.size * 0.5f;
  tc.cell = t.size / float(N);
  tc.invCell = 1.0f / tc.cell;
  tc.maxLevel = 6;
  const float half = tc.half, cell = tc.cell;
  tc.h.assign(size_t(N + 1) * size_t(N + 1), 0.0f);
  float* H = tc.h.data();
  pool.parallelFor(N + 1, [&](int z) {
    float wz = -half + float(z) * cell;
    for (int x = 0; x <= N; ++x) {
      float wx = -half + float(x) * cell;
      H[size_t(z) * size_t(N + 1) + size_t(x)] = terrainHeightRaw(t, wx, wz);
    }
  });
  float mn = 1e30f, mxv = -1e30f;
  for (size_t i = 0; i < tc.h.size(); ++i) {
    float v = H[i];
    if (v < mn) mn = v;
    if (v > mxv) mxv = v;
  }
  tc.minH = mn;
  tc.maxH = mxv;
  tc.mx[0].resize(size_t(N) * size_t(N));
  float* M = tc.mx[0].data();
  pool.parallelFor(N, [&](int z) {
    for (int x = 0; x < N; ++x) {
      const float* r0 = &H[size_t(z) * size_t(N + 1) + size_t(x)];
      const float* r1 = &H[size_t(z + 1) * size_t(N + 1) + size_t(x)];
      float m = r0[0] > r0[1] ? r0[0] : r0[1];
      float b = r1[0] > r1[1] ? r1[0] : r1[1];
      if (b > m) m = b;
      M[size_t(z) * size_t(N) + size_t(x)] = m;
    }
  });
  int levels = 1;
  for (int l = 1; l < 10; ++l) {
    int n = N >> l;
    if (n < 1) break;
    tc.mx[l].resize(size_t(n) * size_t(n));
    const float* prev = tc.mx[l - 1].data();
    int pn = N >> (l - 1);
    float* cur = tc.mx[l].data();
    for (int z = 0; z < n; ++z) {
      for (int x = 0; x < n; ++x) {
        const float* a = &prev[size_t(2 * z) * size_t(pn) + size_t(2 * x)];
        const float* b = &prev[size_t(2 * z + 1) * size_t(pn) + size_t(2 * x)];
        float m = a[0] > a[1] ? a[0] : a[1];
        float m2 = b[0] > b[1] ? b[0] : b[1];
        if (m2 > m) m = m2;
        cur[size_t(z) * size_t(n) + size_t(x)] = m;
      }
    }
    levels = l + 1;
  }
  if (tc.maxLevel >= levels) tc.maxLevel = levels - 1;
  if (tc.maxLevel < 0) tc.maxLevel = 0;
}

inline bool intersectTerrain(const TerrainCache& g, const Vec3& ro, const Vec3& rd, float tMin, float tMax,
                             float& tHit) {
  const float half = g.half, inv = g.invCell;
  float t0 = tMin, t1 = tMax;
  auto slab = [&](float o, float d, float lo, float hi, float& a, float& b) -> bool {
    if (std::fabs(d) < 1e-9f) return o >= lo && o <= hi;
    float u = (lo - o) / d, v = (hi - o) / d;
    if (u > v) std::swap(u, v);
    if (u > a) a = u;
    if (v < b) b = v;
    return a <= b;
  };
  if (!slab(ro.x, rd.x, -half, half, t0, t1)) return false;
  if (!slab(ro.z, rd.z, -half, half, t0, t1)) return false;
  if (!slab(ro.y, rd.y, g.minH - 0.02f, g.maxH + 0.02f, t0, t1)) return false;
  if (t0 > t1) return false;
  const int N = g.N;
  int level = g.maxLevel;
  float t = t0;
  Vec3 p = ro + rd * t;
  int lim = N >> level;
  int cx = int(std::floor((p.x + half) * inv)) >> level;
  int cz = int(std::floor((p.z + half) * inv)) >> level;
  if (cx < 0) cx = 0;
  if (cx >= lim) cx = lim - 1;
  if (cz < 0) cz = 0;
  if (cz >= lim) cz = lim - 1;
  const int sx = rd.x >= 0 ? 1 : -1, sz = rd.z >= 0 ? 1 : -1;
  const float cell = g.cell;
  const int row = N + 1;
  for (int guard = 0; guard < 4096; ++guard) {
    int nodes = N >> level;
    float nodeW = float(1 << level) * cell;
    float xLo = -half + float(cx) * nodeW, xHi = xLo + nodeW;
    float zLo = -half + float(cz) * nodeW, zHi = zLo + nodeW;
    float tx = rd.x > 0 ? (xHi - ro.x) / rd.x : (rd.x < 0 ? (xLo - ro.x) / rd.x : 1e30f);
    float tz = rd.z > 0 ? (zHi - ro.z) / rd.z : (rd.z < 0 ? (zLo - ro.z) / rd.z : 1e30f);
    float ex = tx > t ? tx : t, ez = tz > t ? tz : t;
    float out = ex < ez ? ex : ez;
    if (out > t1) out = t1;
    float top = g.mx[level][size_t(cz) * size_t(nodes) + size_t(cx)];
    float yLo = rd.y >= 0 ? (ro.y + rd.y * t) : (ro.y + rd.y * out);
    if (yLo > top) {
      // Node is entirely below the ray: skip it and advance to the next node.
      if (out >= t1) return false;
      bool xExit = tx <= tz;
      int ocx = cx, ocz = cz;
      if (xExit) cx += sx; else cz += sz;
      while (level < g.maxLevel) {
        int ncx = cx >> 1, ncz = cz >> 1;
        if (ncx != (ocx >> 1) || ncz != (ocz >> 1)) {
          cx = ncx; cz = ncz; level++; ocx = cx; ocz = cz;
        } else break;
      }
      int lim2 = N >> level;
      if (cx < 0 || cz < 0 || cx >= lim2 || cz >= lim2) return false;
      t = out + 1e-4f;
      // recompute clamped cell to be safe against float drift
      p = ro + rd * t;
      cx = int(std::floor((p.x + half) * inv)) >> level;
      cz = int(std::floor((p.z + half) * inv)) >> level;
      if (cx < 0 || cz < 0 || cx >= lim2 || cz >= lim2) return false;
      continue;
    }
    if (level > 0) {
      Vec3 pp = ro + rd * (t + 1e-5f);
      int fx = int(std::floor((pp.x + half) * inv));
      int fz = int(std::floor((pp.z + half) * inv));
      if (fx < 0) fx = 0;
      if (fx >= N) fx = N - 1;
      if (fz < 0) fz = 0;
      if (fz >= N) fz = N - 1;
      level--;
      cx = fx >> level;
      cz = fz >> level;
      continue;
    }
    // Leaf cell: solve the ray against the bilinear height patch.
    const float* H = g.h.data();
    float h00 = H[size_t(cz) * size_t(row) + size_t(cx)];
    float h10 = H[size_t(cz) * size_t(row) + size_t(cx + 1)];
    float h01 = H[size_t(cz + 1) * size_t(row) + size_t(cx)];
    float h11 = H[size_t(cz + 1) * size_t(row) + size_t(cx + 1)];
    float a = h10 - h00, b = h01 - h00, k = h11 - h10 - b;
    Vec3 pt = ro + rd * t;
    float u = (pt.x + half) * inv - float(cx);
    float v = (pt.z + half) * inv - float(cz);
    float dxc = rd.x * inv, dzc = rd.z * inv, dy = rd.y;
    float A = -k * dxc * dzc;
    float B = dy - a * dxc - b * dzc - k * (u * dzc + v * dxc);
    float C = pt.y - h00 - a * u - b * v - k * u * v;
    float span = out - t;
    if (span < 0) span = 0;
    float dt = -1.0f;
    if (std::fabs(A) < 1e-8f) {
      if (std::fabs(B) > 1e-10f) {
        float r = -C / B;
        if (r >= -1e-4f && r <= span + 1e-4f) dt = r < 0 ? 0.0f : r;
      }
    } else {
      float disc = B * B - 4.0f * A * C;
      if (disc >= 0) {
        float sq = std::sqrt(disc);
        float r0 = (-B - sq) / (2.0f * A), r1 = (-B + sq) / (2.0f * A);
        if (r0 > r1) std::swap(r0, r1);
        if (r0 >= -1e-4f && r0 <= span + 1e-4f) dt = r0 < 0 ? 0.0f : r0;
        else if (r1 >= -1e-4f && r1 <= span + 1e-4f) dt = r1 < 0 ? 0.0f : r1;
      }
    }
    if (dt >= 0.0f) {
      float th = t + dt;
      if (th >= t0 - 1e-3f && th <= t1 + 1e-3f) {
        tHit = th;
        return true;
      }
    }
    if (out >= t1) return false;
    bool xExit = tx <= tz;
    int ocx = cx, ocz = cz;
    if (xExit) cx += sx; else cz += sz;
    while (level < g.maxLevel) {
      int ncx = cx >> 1, ncz = cz >> 1;
      if (ncx != (ocx >> 1) || ncz != (ocz >> 1)) {
        cx = ncx; cz = ncz; level++; ocx = cx; ocz = cz;
      } else break;
    }
    int lim2 = N >> level;
    if (cx < 0 || cz < 0 || cx >= lim2 || cz >= lim2) return false;
    t = out + 1e-4f;
    p = ro + rd * t;
    cx = int(std::floor((p.x + half) * inv)) >> level;
    cz = int(std::floor((p.z + half) * inv)) >> level;
    if (cx < 0 || cz < 0 || cx >= lim2 || cz >= lim2) return false;
  }
  return false;
}

Vec3 terrainNormalAt(const TerrainCache& g, const Vec3& p) {
  // Smooth central differences over the height grid (avoids faceted cell normals).
  float e = g.cell * 0.8f;
  float hx = terrainHeightSample(g, p.x + e, p.z) - terrainHeightSample(g, p.x - e, p.z);
  float hz = terrainHeightSample(g, p.x, p.z + e) - terrainHeightSample(g, p.x, p.z - e);
  float inv = 1.0f / (2.0f * e);
  return normalize(Vec3(-hx * inv, 1.0f, -hz * inv));
}

// --------------------------------------------------------------- sky

struct CloudSample {
  Vec3 col;
  float alpha = 0.0f;
};

inline void cloudFieldWarp(float x, float y, float z, float& ox, float& oz) {
  ox = nz::fbm3(x * 0.9f + 1.7f, y * 0.9f + 9.2f, z * 0.9f + 3.3f, 2, 2.0f, 0.5f);
  oz = nz::fbm3(x * 0.9f - 4.1f, y * 0.9f + 2.6f, z * 0.9f - 1.7f, 2, 2.0f, 0.5f);
}

CloudSample evalClouds(const Scene& sc, const Vec3& d, float time) {
  CloudSample out;
  const Sky& k = sc.sky;
  if (k.cloudCoverage <= 0.001f || d.y <= 0.0f) return out;
  float freq = 2.6f * k.cloudScale;
  Vec3 wind = Vec3(0.72f, 0.05f, 0.34f) * (time * k.cloudSpeed * 4.0f);
  float x = d.x * freq + wind.x, y = d.y * freq * 1.35f + wind.y, z = d.z * freq + wind.z;
  float ox, oz;
  cloudFieldWarp(x, y, z, ox, oz);
  float fx = x + ox * 0.62f, fy = y, fz = z + oz * 0.62f;
  float f = nz::fbm3(fx, fy, fz, 5, 2.0f, 0.52f);
  float thr = -0.018f + (0.5f - k.cloudCoverage) * 0.43f;
  float thick = clampf(k.cloudThickness, 0.0f, 1.0f);
  float soft = mixf(0.30f, 0.10f, thick) + 0.02f;
  float dd = (f - thr) / soft;
  if (dd <= 0.0f) return out;
  float a = dd < 1.0f ? dd * dd * (3.0f - 2.0f * dd) : 1.0f;
  Vec3 sd = sunDirection(k);
  float fB = nz::fbm3(fx + sd.x * 0.55f, fy + sd.y * 0.55f, fz + sd.z * 0.55f, 4, 2.0f, 0.52f);
  float lit = clampf(0.5f + (f - fB) * 6.5f, 0.0f, 1.0f);
  float dcl = clampf(dd, 0.0f, 1.0f);
  lit = clampf(lit * (1.05f - 0.35f * dcl), 0.0f, 1.0f);
  Vec3 col = mix(k.cloudShade, k.cloudLit, lit) * (0.72f + 0.55f * lit);
  float rim = dcl * (1.0f - dcl) * 4.0f * (0.4f + 0.6f * lit);
  col += k.sunColor * (rim * 0.12f);
  float fade = smoothstep(0.0f, 0.10f, d.y);
  out.col = col;
  out.alpha = clampf(a * clampf(k.cloudDensity, 0.0f, 2.0f), 0.0f, 1.0f) * fade;
  return out;
}

// Smooth C1 sky gradient parameter: continuous value and slope at the horizon.
inline float skyHeightT(float up) {
  if (up >= 0.0f) return 1.0f - std::exp(-2.8f * clampf(up, 0.0f, 1.0f));
  float x = -up;
  return -2.8f * x / (1.0f + 3.4f * x);
}

Vec3 evalSky(const Scene& sc, const Vec3& d, float time) {
  const Sky& k = sc.sky;
  float up = d.y;
  Vec3 col = mix(k.horizon, k.zenith, skyHeightT(up));
  if (up < 0.0f) col = mix(col, k.horizon * 0.55f + k.zenith * 0.12f, smoothstep(0.25f, 1.0f, -up) * 0.6f);
  Vec3 sd = sunDirection(k);
  float cosA = dot(d, sd);
  if (cosA > 0.0f) {
    float halo = std::pow(cosA, 8.0f) * 0.22f + std::pow(cosA, 64.0f) * 0.45f;
    col += k.sunColor * (halo * k.sunGlow);
    float rad = clampf(k.sunSize, 0.2f, 10.0f) * 0.008726646f;
    float edge = std::cos(rad), inner = std::cos(rad * 0.82f);
    float disk = smoothstep(edge, inner, cosA);
    col += k.sunColor * (disk * 4.0f);
  }
  if (k.stars > 0.001f && up > 0.01f) {
    float az = std::atan2(d.x, d.z);
    float elv = std::asin(clampf(up, -1.0f, 1.0f));
    float gx = az * 40.0f, gy = elv * 40.0f;
    int ix = int(std::floor(gx)), iy = int(std::floor(gy));
    float fxp = gx - float(ix), fyp = gy - float(iy);
    uint32_t h = nz::hashU32(uint32_t(ix) * 374761393u + uint32_t(iy) * 668265263u + 12345u);
    if ((h & 1023u) < 85u) {
      uint32_t h2 = nz::hashU32(h);
      float rx = float(h2 & 255u) / 255.0f, ry = float((h2 >> 8) & 255u) / 255.0f;
      float rad = 0.10f + 0.28f * float((h2 >> 16) & 255u) / 255.0f;
      float dx = fxp - rx, dy = fyp - ry;
      float dist = std::sqrt(dx * dx + dy * dy);
      if (dist < rad) {
        float b = (1.0f - dist / rad);
        b *= b * (0.5f + 0.5f * float((h2 >> 24) & 255u) / 255.0f);
        col += Vec3(0.85f, 0.90f, 1.0f) * (b * k.stars * smoothstep(0.01f, 0.10f, up) * 2.2f);
      }
    }
  }
  CloudSample cs = evalClouds(sc, d, time);
  if (cs.alpha > 0.001f) col = mix(col, cs.col, clampf(cs.alpha, 0.0f, 1.0f));
  return col;
}

Vec3 evalHazeColor(const Sky& k, const Vec3& d) {
  return mix(k.horizon, k.zenith, skyHeightT(d.y) * 0.62f);
}

// ---------------------------------------------------------- primitives / CSG

inline bool quadInterval(float a, float b, float c, float& t0, float& t1) {
  const float eps = 1e-12f;
  if (std::fabs(a) < eps) {
    if (std::fabs(b) < eps) {
      if (c <= 0.0f) { t0 = -1e30f; t1 = 1e30f; return true; }
      return false;
    }
    float tr = -c / (2.0f * b);
    if (b > 0.0f) { t0 = -1e30f; t1 = tr; } else { t0 = tr; t1 = 1e30f; }
    return true;
  }
  float disc = b * b - a * c;
  if (disc < 0.0f) return false;
  float s = std::sqrt(disc);
  float r0 = (-b - s) / a, r1 = (-b + s) / a;
  if (r0 > r1) std::swap(r0, r1);
  t0 = r0; t1 = r1;
  return true;
}

inline bool clipPlane(float dist, float den, float& t0, float& t1) {
  if (std::fabs(den) < 1e-12f) return dist >= 0.0f;
  float t = dist / den;
  if (den > 0.0f) { if (t < t1) t1 = t; }
  else { if (t > t0) t0 = t; }
  return t0 <= t1;
}

inline bool intervalPrim(const Object& ob, const Vec3& ro, const Vec3& rd, float& t0, float& t1) {
  Vec3 o = ob.xf.toLocal(ro), d = ob.xf.dirToLocal(rd);
  t0 = -1e30f; t1 = 1e30f;
  switch (ob.type) {
    case PrimType::Sphere: {
      float a = dot(d, d), b = dot(o, d), c = dot(o, o) - 1.0f;
      if (!quadInterval(a, b, c, t0, t1)) return false;
      break;
    }
    case PrimType::Box: {
      if (!clipPlane(1.0f - o.x, d.x, t0, t1)) return false;
      if (!clipPlane(1.0f + o.x, -d.x, t0, t1)) return false;
      if (!clipPlane(1.0f - o.y, d.y, t0, t1)) return false;
      if (!clipPlane(1.0f + o.y, -d.y, t0, t1)) return false;
      if (!clipPlane(1.0f - o.z, d.z, t0, t1)) return false;
      if (!clipPlane(1.0f + o.z, -d.z, t0, t1)) return false;
      break;
    }
    case PrimType::Cylinder: {
      if (!clipPlane(1.0f - o.y, d.y, t0, t1)) return false;
      if (!clipPlane(1.0f + o.y, -d.y, t0, t1)) return false;
      float a = d.x * d.x + d.z * d.z, b = o.x * d.x + o.z * d.z, c = o.x * o.x + o.z * o.z - 1.0f;
      float q0, q1;
      if (!quadInterval(a, b, c, q0, q1)) return false;
      if (q0 > t0) t0 = q0;
      if (q1 < t1) t1 = q1;
      break;
    }
    case PrimType::Cone: {
      if (!clipPlane(1.0f - o.y, d.y, t0, t1)) return false;
      if (!clipPlane(1.0f + o.y, -d.y, t0, t1)) return false;
      float A = (1.0f - o.y) * 0.5f, B = d.y * 0.5f;
      float a = d.x * d.x + d.z * d.z - B * B;
      float b = o.x * d.x + o.z * d.z + A * B;
      float c = o.x * o.x + o.z * o.z - A * A;
      float q0, q1;
      if (!quadInterval(a, b, c, q0, q1)) return false;
      if (q0 > t0) t0 = q0;
      if (q1 < t1) t1 = q1;
      break;
    }
  }
  return t0 <= t1;
}

inline bool insidePrim(const Object& ob, const Vec3& pWorld) {
  Vec3 p = ob.xf.toLocal(pWorld);
  switch (ob.type) {
    case PrimType::Sphere:
      return dot(p, p) <= 1.0f;
    case PrimType::Box:
      return std::fabs(p.x) <= 1.0f && std::fabs(p.y) <= 1.0f && std::fabs(p.z) <= 1.0f;
    case PrimType::Cylinder:
      return std::fabs(p.y) <= 1.0f && p.x * p.x + p.z * p.z <= 1.0f;
    case PrimType::Cone: {
      if (std::fabs(p.y) > 1.0f) return false;
      float r = (1.0f - p.y) * 0.5f;
      return p.x * p.x + p.z * p.z <= r * r;
    }
  }
  return false;
}

inline Vec3 localNormal(const Object& ob, const Vec3& p) {
  switch (ob.type) {
    case PrimType::Sphere:
      return normalize(p);
    case PrimType::Box: {
      float ax = std::fabs(p.x), ay = std::fabs(p.y), az = std::fabs(p.z);
      if (ax >= ay && ax >= az) return Vec3(p.x > 0 ? 1.0f : -1.0f, 0.0f, 0.0f);
      if (ay >= az) return Vec3(0.0f, p.y > 0 ? 1.0f : -1.0f, 0.0f);
      return Vec3(0.0f, 0.0f, p.z > 0 ? 1.0f : -1.0f);
    }
    case PrimType::Cylinder: {
      float r2 = p.x * p.x + p.z * p.z;
      if (std::fabs(p.y) > 0.9995f && r2 < 0.99f) return Vec3(0.0f, p.y > 0 ? 1.0f : -1.0f, 0.0f);
      float l = std::sqrt(r2);
      return l > 1e-8f ? Vec3(p.x / l, 0.0f, p.z / l) : Vec3(0.0f, 1.0f, 0.0f);
    }
    case PrimType::Cone: {
      if (p.y <= -0.9995f) return Vec3(0.0f, -1.0f, 0.0f);
      return normalize(Vec3(p.x, (1.0f - p.y) * 0.25f, p.z));
    }
  }
  return Vec3(0.0f, 1.0f, 0.0f);
}

inline Vec3 primWorldNormal(const Object& ob, const Vec3& pWorld) {
  return ob.xf.normalToWorld(localNormal(ob, ob.xf.toLocal(pWorld)));
}

struct HitInfo {
  float t = 0.0f;
  Vec3 p;
  Vec3 geoN;
  int prim = -1;
  bool entering = true;
};

inline bool evalCsg(int op, const bool* inside, int n) {
  if (n <= 0) return false;
  if (op == 0) {
    for (int i = 0; i < n; ++i) if (inside[i]) return true;
    return false;
  }
  if (op == 1) {
    if (!inside[0]) return false;
    for (int i = 1; i < n; ++i) if (inside[i]) return false;
    return true;
  }
  for (int i = 0; i < n; ++i) if (!inside[i]) return false;
  return true;
}

bool csgTraceGroup(const Scene& sc, int g, const Vec3& ro, const Vec3& rd, float tMin, float tMax, HitInfo& out) {
  int prims[8];
  int n = 0;
  for (int i = 0; i < int(sc.objects.size()); ++i) {
    if (sc.objects[size_t(i)].group == g) {
      if (n < 8) prims[n] = i;
      ++n;
    }
  }
  if (n == 0) return false;
  if (n == 1) {
    const Object& ob = sc.objects[size_t(prims[0])];
    float a, b;
    if (!intervalPrim(ob, ro, rd, a, b)) return false;
    if (b <= tMin || a >= tMax) return false;
    float t;
    bool entering;
    if (a > tMin) { t = a; entering = true; }
    else if (b > tMin) { t = b; entering = false; }
    else return false;
    if (t >= tMax) return false;
    out.t = t;
    out.p = ro + rd * t;
    Vec3 gn = primWorldNormal(ob, out.p);
    float dn = dot(gn, rd);
    if ((dn < 0.0f) != entering) gn = -gn;
    out.geoN = gn;
    out.prim = prims[0];
    out.entering = entering;
    return true;
  }
  if (n > 8) n = 8;  // cap group size for fixed stack arrays
  struct Ev { float t; int idx; bool enter; };
  Ev ev[16];
  int ne = 0;
  float ta[8], tb[8];
  bool inside[8];
  const int op = g >= 0 && g < int(sc.groups.size()) ? sc.groups[size_t(g)].op : 0;
  for (int i = 0; i < n; ++i) {
    const Object& ob = sc.objects[size_t(prims[i])];
    if (!intervalPrim(ob, ro, rd, ta[i], tb[i])) { ta[i] = 1.0f; tb[i] = -1.0f; inside[i] = false; continue; }
    inside[i] = (ta[i] <= tMin && tb[i] > tMin);
    if (ta[i] > tMin && ta[i] < tMax) ev[ne++] = Ev{ta[i], i, true};
    if (tb[i] > tMin && tb[i] < tMax) ev[ne++] = Ev{tb[i], i, false};
  }
  for (int i = 0; i < ne; ++i)
    for (int j = i + 1; j < ne; ++j)
      if (ev[j].t < ev[i].t) std::swap(ev[i], ev[j]);
  bool prev = evalCsg(op, inside, n);
  for (int e = 0; e < ne; ++e) {
    inside[ev[e].idx] = ev[e].enter;
    bool cur = evalCsg(op, inside, n);
    if (cur != prev) {
      float t = ev[e].t;
      if (t >= tMax) return false;
      const Object& ob = sc.objects[size_t(prims[ev[e].idx])];
      out.t = t;
      out.p = ro + rd * t;
      Vec3 gn = primWorldNormal(ob, out.p);
      bool entering = cur;
      float dn = dot(gn, rd);
      if ((dn < 0.0f) != entering) gn = -gn;
      out.geoN = gn;
      out.prim = prims[ev[e].idx];
      out.entering = entering;
      return true;
    }
    prev = cur;
  }
  return false;
}

bool csgOccludedGroup(const Scene& sc, int g, const Vec3& ro, const Vec3& rd, float tMin, float tMax) {
  int prims[8];
  int n = 0;
  for (int i = 0; i < int(sc.objects.size()); ++i)
    if (sc.objects[size_t(i)].group == g) { if (n < 8) prims[n] = i; ++n; }
  if (n == 0) return false;
  if (n == 1) {
    float a, b;
    if (!intervalPrim(sc.objects[size_t(prims[0])], ro, rd, a, b)) return false;
    return b > tMin && a < tMax;
  }
  if (n > 8) n = 8;
  struct Ev { float t; int idx; bool enter; };
  Ev ev[16];
  int ne = 0;
  float ta[8], tb[8];
  bool inside[8];
  const int op = g >= 0 && g < int(sc.groups.size()) ? sc.groups[size_t(g)].op : 0;
  for (int i = 0; i < n; ++i) {
    if (!intervalPrim(sc.objects[size_t(prims[i])], ro, rd, ta[i], tb[i])) { inside[i] = false; continue; }
    inside[i] = (ta[i] <= tMin && tb[i] > tMin);
    if (ta[i] > tMin && ta[i] < tMax) ev[ne++] = Ev{ta[i], i, true};
    if (tb[i] > tMin && tb[i] < tMax) ev[ne++] = Ev{tb[i], i, false};
  }
  if (evalCsg(op, inside, n)) return true;
  for (int i = 0; i < ne; ++i)
    for (int j = i + 1; j < ne; ++j)
      if (ev[j].t < ev[i].t) std::swap(ev[i], ev[j]);
  for (int e = 0; e < ne; ++e) {
    inside[ev[e].idx] = ev[e].enter;
    if (evalCsg(op, inside, n)) return true;
  }
  return false;
}

// --------------------------------------------------------------- materials

Vec3 materialColor(const Material& m, const Vec3& lp, const Vec3& wp) {
  float sc = m.texScale;
  switch (TexType(m.tex)) {
    case TexType::Solid:
      return m.colA;
    case TexType::Checker: {
      int c = int(std::floor(lp.x * sc)) + int(std::floor(lp.y * sc)) + int(std::floor(lp.z * sc));
      return (c & 1) ? m.colB : m.colA;
    }
    case TexType::Marble: {
      float turb = nz::turbulence3(wp.x * sc * 0.45f, wp.y * sc * 0.45f, wp.z * sc * 0.45f, 4, 2.0f, 0.5f);
      float v = std::sin((lp.x * sc + lp.y * sc * 0.6f + lp.z * sc * 0.4f + turb * 3.0f) * 3.14159265f);
      float t = smoothstep(-0.35f, 0.35f, v);
      return mix(m.colB, m.colA, 0.22f + 0.78f * t);
    }
    case TexType::Granite: {
      float a = nz::fbm3(wp.x * sc, wp.y * sc, wp.z * sc, 4, 2.0f, 0.55f);
      float speck = nz::noise3(wp.x * sc * 6.0f, wp.y * sc * 6.0f, wp.z * sc * 6.0f);
      float t = clampf(0.5f + a * 1.5f + speck * 0.22f, 0.0f, 1.0f);
      return mix(m.colB, m.colA, t);
    }
    case TexType::Wood: {
      float r = std::sqrt(lp.x * lp.x + lp.z * lp.z) * sc;
      float turb = nz::fbm3(wp.x * sc * 0.5f, wp.y * sc * 0.5f, wp.z * sc * 0.5f, 3, 2.0f, 0.5f);
      float v = std::sin((r + turb * 1.6f + lp.y * 0.25f * sc) * 6.2831853f);
      return mix(m.colB, m.colA, smoothstep(-0.4f, 0.4f, v));
    }
    case TexType::Clouds: {
      float f = nz::fbm3(wp.x * sc, wp.y * sc, wp.z * sc, 4, 2.0f, 0.5f);
      return mix(m.colB, m.colA, clampf(f * 1.6f + 0.5f, 0.0f, 1.0f));
    }
    case TexType::Crystal: {
      float n = nz::noise3(lp.x * sc * 1.8f, lp.y * sc * 1.8f, lp.z * sc * 1.8f);
      float f = std::fabs(n);
      float t = smoothstep(0.01f, 0.30f, f);
      return mix(m.colA, m.colB, t * 0.8f);
    }
    case TexType::Lattice: {
      Vec3 q = lp * sc;
      float gx = std::fabs(q.x - std::round(q.x));
      float gy = std::fabs(q.y - std::round(q.y));
      float gz = std::fabs(q.z - std::round(q.z));
      float line = gx < gy ? gx : gy;
      if (gz < line) line = gz;
      float mask = 1.0f - smoothstep(0.04f, 0.11f, line);
      return mix(m.colB, m.colA, mask);
    }
    case TexType::Sparkle: {
      float n = nz::noise3(wp.x * sc * 1.7f, wp.y * sc * 1.7f, wp.z * sc * 1.7f);
      float sp = smoothstep(0.40f, 0.62f, n);
      return mix(m.colB, m.colA, sp);
    }
    case TexType::Stripes: {
      float v = std::sin((lp.y * sc + lp.x * 0.3f * sc) * 6.2831853f);
      return v > 0.0f ? m.colA : m.colB;
    }
    case TexType::Lava: {
      float a = nz::fbm3(wp.x * sc, wp.y * sc * 1.4f, wp.z * sc, 4, 2.0f, 0.55f);
      float crack = smoothstep(0.0f, 0.32f, std::fabs(a));
      return mix(m.colB, m.colA, crack);
    }
  }
  return m.colA;
}

// ------------------------------------------------------------ ray tracing

struct Ctx {
  const Scene* sc = nullptr;
  const TerrainCache* tc = nullptr;
  const std::vector<GroupBound>* bounds = nullptr;
  float time = 0.0f;
};

inline bool boundHit(const GroupBound& b, const Vec3& ro, const Vec3& rd, float tMin, float tMax) {
  Vec3 oc = ro - b.c;
  float bq = dot(oc, rd);
  float cq = dot(oc, oc) - b.r2;
  float disc = bq * bq - cq;
  if (disc < 0.0f) return false;
  float s = std::sqrt(disc);
  return (-bq - s) <= tMax && (-bq + s) >= tMin;
}

Vec3 traceRay(const Ctx& ctx, const Vec3& ro, const Vec3& rd, int depth, float* outDist);
bool occluded(const Ctx& ctx, const Vec3& ro, const Vec3& rd, float maxT) {
  const Scene& sc = *ctx.sc;
  const float tMin = 2e-3f;
  if (sc.terrain.enabled) {
    float t;
    if (intersectTerrain(*ctx.tc, ro, rd, tMin, maxT, t)) return true;
  }
  for (int g = 0; g < int(sc.groups.size()); ++g) {
    if (!boundHit((*ctx.bounds)[size_t(g)], ro, rd, tMin, maxT)) continue;
    if (csgOccludedGroup(sc, g, ro, rd, tMin, maxT)) return true;
  }
  return false;
}

Vec3 applyHaze(const Ctx& ctx, const Vec3& col, const Vec3& rd, float dist) {
  float hz = ctx.sc->sky.haze;
  if (hz <= 1e-7f) return col;
  float f = 1.0f - std::exp(-hz * dist);
  f = clampf(f, 0.0f, 0.92f);
  Vec3 hc = evalHazeColor(ctx.sc->sky, rd);
  return mix(col, hc, f);
}

Vec3 waterNormal(const Scene& sc, float x, float z, float time, float dist) {
  const Water& w = sc.water;
  float sca = w.rippleScale > 0.01f ? w.rippleScale : 0.01f;
  float t = time * w.rippleSpeed;
  auto hfun = [&](float px, float pz) {
    float fx = px * sca * 0.55f + t * 0.35f;
    float fz = pz * sca * 0.55f - t * 0.22f;
    return nz::fbm2(fx, fz, 2, 2.0f, 0.5f) + 0.16f * nz::noise2(fx * 3.1f + 7.0f, fz * 3.1f - 2.0f);
  };
  float eps = 0.30f / sca;
  float h0 = hfun(x, z);
  float hx = (hfun(x + eps, z) - h0) / eps;
  float hz = (hfun(x, z + eps) - h0) / eps;
  float atten = 1.0f / (1.0f + dist * dist * 0.0012f);
  float amp = w.rippleAmp * atten * 0.55f;
  return normalize(Vec3(-hx * amp, 1.0f, -hz * amp));
}

Vec3 shadeTerrain(const Ctx& ctx, const Vec3& p, const Vec3& nf, const Vec3& rd, float dist) {
  const Scene& sc = *ctx.sc;
  const Terrain& t = sc.terrain;
  // Height above sea level as a fraction of the full terrain relief.
  float hn = clampf(p.y / (2.0f * t.height), 0.0f, 1.0f);
  float slope = 1.0f - clampf(nf.y, 0.0f, 1.0f);
  float tx = p.x * t.texScale, ty = p.y * t.texScale * 1.25f + 11.0f, tz = p.z * t.texScale;
  float n1 = nz::fbm3(tx, ty, tz, 4, 2.0f, 0.5f);
  float n2 = nz::noise3(tx * 4.3f, ty * 4.3f, tz * 4.3f);
  Vec3 col = mix(t.colLow, t.colMid, smoothstep(t.grassLine * 0.4f, t.grassLine + 0.08f, hn + n1 * 0.03f));
  float rockMix = smoothstep(t.rockSlope - 0.12f, t.rockSlope + 0.15f, slope);
  rockMix = clampf(rockMix + 0.28f * smoothstep(0.15f, 0.45f, std::fabs(n2)), 0.0f, 1.0f);
  col = mix(col, t.colRock, rockMix);
  float snow = smoothstep(t.snowLine - 0.025f, t.snowLine + 0.05f, hn + n1 * 0.05f) *
               (1.0f - 0.50f * smoothstep(0.35f, 0.95f, slope));
  col = mix(col, t.colHigh, snow);
  col = col * (0.84f + 0.32f * (n1 * 0.5f + 0.5f));
  Vec3 L = sunDirection(sc.sky);
  float ndl = std::max(dot(nf, L), 0.0f);
  float shadow = 1.0f;
  if (ndl > 0.0f) shadow = occluded(ctx, p + nf * 0.03f, L, 420.0f) ? 0.0f : 1.0f;
  Vec3 amb = mix(sc.sky.horizon, sc.sky.zenith, 0.45f) * (sc.sky.ambient * (0.55f + 0.45f * (nf.y * 0.5f + 0.5f)));
  Vec3 lit = col * (amb + sc.sky.sunColor * (ndl * shadow * 1.15f));
  if (snow > 0.2f && ndl > 0.0f) {
    Vec3 H = normalize(L - rd);
    float sp = std::pow(std::max(dot(nf, H), 0.0f), 26.0f) * 0.22f * snow * shadow;
    lit += sc.sky.sunColor * sp;
  }
  return applyHaze(ctx, lit, rd, dist);
}

Vec3 shadeWater(const Ctx& ctx, const Vec3& p, const Vec3& rd, float dist, int depth) {
  const Scene& sc = *ctx.sc;
  const Water& w = sc.water;
  Vec3 n = waterNormal(sc, p.x, p.z, ctx.time, dist);
  Vec3 reflDir = reflectDir(rd, n);
  if (reflDir.y < 0.015f) { reflDir.y = 0.015f; reflDir = normalize(reflDir); }
  Vec3 reflCol = traceRay(ctx, p + Vec3(0, 3e-3f, 0), reflDir, depth + 1, nullptr);
  Vec3 underCol = w.color * (0.35f + 0.35f * sc.sky.ambient);
  Vec3 refrDir;
  if (refractDir(rd, n, 1.0f / 1.33f, refrDir)) {
    float tU = 300.0f;
    Vec3 uc = traceRay(ctx, p - Vec3(0, 3e-3f, 0), refrDir, depth + 1, &tU);
    float fade = 1.0f - std::exp(-w.turbidity * std::min(tU, 400.0f));
    fade = clampf(fade, 0.0f, 1.0f);
    Vec3 deep = w.color * (0.5f + 0.5f * sc.sky.ambient) + w.color * w.glow;
    underCol = mix(uc * 0.85f, deep, fade);
  }
  Vec3 L = sunDirection(sc.sky);
  float spec = 0.0f;
  if (dot(n, L) > 0.0f) {
    Vec3 H = normalize(L - rd);
    float s = std::pow(std::max(dot(n, H), 0.0f), 180.0f) * w.specular;
    if (s > 1e-4f && !occluded(ctx, p + n * 3e-3f, L, 350.0f)) spec = s * 2.5f;
  }
  float rf = clampf(w.reflect, 0.0f, 1.0f);
  Vec3 col = reflCol * rf + underCol * (1.0f - rf);
  col += sc.sky.sunColor * spec;
  col += w.color * w.glow;
  return applyHaze(ctx, col, rd, dist);
}

Vec3 shadeObject(const Ctx& ctx, const Object& ob, const Vec3& p, const Vec3& geoN, const Vec3& rd, bool entering,
                 float dist, int depth) {
  const Scene& sc = *ctx.sc;
  const Material& m = ob.mat;
  Vec3 nf = dot(geoN, rd) < 0.0f ? geoN : -geoN;
  Vec3 lp = ob.xf.toLocal(p);
  Vec3 base = materialColor(m, lp, p);
  if (m.bump > 1e-3f) {
    Vec3 t1 = normalize(cross(nf, std::fabs(nf.y) < 0.9f ? Vec3(0, 1, 0) : Vec3(1, 0, 0)));
    Vec3 t2 = cross(nf, t1);
    float bs = m.texScale;
    float e = 0.12f / (bs > 0.1f ? bs : 0.1f);
    float b0 = nz::fbm3(p.x * bs, p.y * bs, p.z * bs, 3, 2.0f, 0.5f);
    float b1 = nz::fbm3((p.x + t1.x * e) * bs, (p.y + t1.y * e) * bs, (p.z + t1.z * e) * bs, 3, 2.0f, 0.5f);
    float b2 = nz::fbm3((p.x + t2.x * e) * bs, (p.y + t2.y * e) * bs, (p.z + t2.z * e) * bs, 3, 2.0f, 0.5f);
    nf = normalize(nf - (t1 * (b1 - b0) + t2 * (b2 - b0)) * (m.bump * 6.0f));
  }
  Vec3 L = sunDirection(sc.sky);
  float ndl = std::max(dot(nf, L), 0.0f);
  float shadow = 1.0f;
  if (ndl > 0.0f) shadow = occluded(ctx, p + nf * 0.012f, L, 420.0f) ? 0.0f : 1.0f;
  Vec3 amb = mix(sc.sky.horizon, sc.sky.zenith, 0.45f) * sc.sky.ambient;
  Vec3 local = base * (amb * m.ambient + sc.sky.sunColor * (m.diffuse * ndl * shadow));
  if (m.translucency > 1e-3f) {
    float back = std::max(dot(-nf, L), 0.0f);
    local += base * sc.sky.sunColor * (m.translucency * back * 0.6f * shadow);
  }
  if (m.specular > 1e-4f && ndl > 0.0f) {
    Vec3 H = normalize(L - rd);
    float sp = std::pow(std::max(dot(nf, H), 0.0f), std::max(m.shininess, 1.0f)) * m.specular * shadow;
    local += sc.sky.sunColor * sp;
  }
  Vec3 col = local * (1.0f - clampf(m.reflect + m.refract, 0.0f, 0.92f) * 0.85f);
  col += base * m.glow;
  if (m.reflect > 1e-3f) {
    Vec3 rr = reflectDir(rd, nf);
    col += traceRay(ctx, p + nf * 3e-3f, rr, depth + 1, nullptr) * m.reflect;
  }
  if (m.refract > 1e-3f) {
    float eta = entering ? (1.0f / (m.ior > 1.001f ? m.ior : 1.001f)) : (m.ior > 1.001f ? m.ior : 1.001f);
    Vec3 rr;
    if (refractDir(rd, nf, eta, rr)) {
      Vec3 rc = traceRay(ctx, p + rr * 3.5e-3f, rr, depth + 1, nullptr);
      col += rc * m.refract * mix(Vec3(1.0f, 1.0f, 1.0f), base, 0.30f);
    } else {
      Vec3 rf = reflectDir(rd, nf);
      col += traceRay(ctx, p + rf * 3.5e-3f, rf, depth + 1, nullptr) * m.refract;
    }
  }
  return applyHaze(ctx, col, rd, dist);
}

Vec3 traceRay(const Ctx& ctx, const Vec3& ro, const Vec3& rd, int depth, float* outDist) {
  const Scene& sc = *ctx.sc;
  if (depth > sc.maxDepth) {
    if (outDist) *outDist = 1000.0f;
    return evalSky(sc, rd, ctx.time) * 0.6f;
  }
  const float tMin = 1e-4f;
  float bestT = 1e30f;
  int hitType = 0;  // 1 terrain, 2 water, 3 csg
  int hitPrim = -1;
  Vec3 hitP, hitGeoN;
  bool hitEntering = true;
  for (int g = 0; g < int(sc.groups.size()); ++g) {
    if (!boundHit((*ctx.bounds)[size_t(g)], ro, rd, tMin, bestT)) continue;
    HitInfo hi;
    if (csgTraceGroup(sc, g, ro, rd, tMin, bestT, hi)) {
      bestT = hi.t;
      hitType = 3;
      hitPrim = hi.prim;
      hitP = hi.p;
      hitGeoN = hi.geoN;
      hitEntering = hi.entering;
    }
  }
  float tWater = 1e30f;
  bool waterValid = false;
  if (sc.water.enabled && ro.y > sc.water.level && rd.y < -1e-6f) {
    float tw = (sc.water.level - ro.y) / rd.y;
    if (tw > tMin && tw < bestT) {
      Vec3 pw = ro + rd * tw;
      if (sc.terrain.enabled) {
        if (std::fabs(pw.x) <= ctx.tc->half && std::fabs(pw.z) <= ctx.tc->half &&
            terrainHeightSample(*ctx.tc, pw.x, pw.z) < sc.water.level) {
          tWater = tw;
          waterValid = true;
        }
      } else {
        tWater = tw;
        waterValid = true;
      }
    }
  }
  if (sc.terrain.enabled) {
    float tMaxT = bestT < tWater ? bestT : tWater;
    float tt;
    if (intersectTerrain(*ctx.tc, ro, rd, tMin, tMaxT, tt)) {
      bestT = tt;
      hitType = 1;
      hitP = ro + rd * tt;
    }
  }
  if (waterValid && tWater < bestT) {
    bestT = tWater;
    hitType = 2;
    hitP = ro + rd * tWater;
  }
  if (hitType == 0) {
    if (outDist) *outDist = 1000.0f;
    return evalSky(sc, rd, ctx.time);
  }
  if (outDist) *outDist = bestT;
  if (hitType == 1) {
    Vec3 n = terrainNormalAt(*ctx.tc, hitP);
    Vec3 nf = dot(n, rd) < 0.0f ? n : -n;
    return shadeTerrain(ctx, hitP, nf, rd, bestT);
  }
  if (hitType == 2) return shadeWater(ctx, hitP, rd, bestT, depth);
  const Object& ob = sc.objects[size_t(hitPrim)];
  return shadeObject(ctx, ob, hitP, hitGeoN, rd, hitEntering, bestT, depth);
}

}  // namespace

// ------------------------------------------------------------- Renderer

void updateScene(Scene& s) {
  for (auto& o : s.objects) o.xf.update();
}

Renderer::Renderer(int threads) : pool_(threads) {}

void Renderer::prepare(const Scene& scene) {
  nz::seed(uint32_t(scene.terrain.seed) + 1u);
  if (scene.terrain.enabled) {
    if (!terrain_.valid || !terrainGeomEqual(terrain_.geom, scene.terrain)) {
      buildTerrainCache(terrain_, scene.terrain, pool_);
    }
  } else {
    terrain_.valid = false;
  }
  // Bounding spheres per CSG group.
  bounds_.assign(scene.groups.size(), GroupBound{});
  for (int g = 0; g < int(scene.groups.size()); ++g) {
    Vec3 c(0, 0, 0);
    int cnt = 0;
    for (const auto& o : scene.objects)
      if (o.group == g) { c += o.xf.pos; ++cnt; }
    if (cnt == 0) { bounds_[size_t(g)].r2 = -1.0f; continue; }
    c = c / float(cnt);
    float r = 0.0f;
    for (const auto& o : scene.objects) {
      if (o.group != g) continue;
      Vec3 sc(std::fabs(o.xf.scale.x), std::fabs(o.xf.scale.y), std::fabs(o.xf.scale.z));
      float ms = std::max(sc.x, std::max(sc.y, sc.z));
      Vec3 d = o.xf.pos - c;
      float rr = length(d) + ms * 2.05f + 0.05f;
      if (rr > r) r = rr;
    }
    bounds_[size_t(g)].c = c;
    bounds_[size_t(g)].r2 = r * r;
  }
}

float Renderer::heightAt(float x, float z) const {
  if (!terrain_.valid) return 0.0f;
  return terrainHeightSample(terrain_, x, z);
}

int Renderer::pick(const Scene& scene, const Vec3& ro, const Vec3& rd, float& outT) {
  Ctx ctx;
  ctx.sc = &scene;
  ctx.tc = &terrain_;
  ctx.bounds = &bounds_;
  float bestT = 1e30f;
  int best = -1;
  for (int g = 0; g < int(scene.groups.size()); ++g) {
    if (!boundHit(bounds_[size_t(g)], ro, rd, 1e-4f, bestT)) continue;
    HitInfo hi;
    if (csgTraceGroup(scene, g, ro, rd, 1e-4f, bestT, hi)) {
      bestT = hi.t;
      best = hi.prim;
    }
  }
  outT = bestT;
  return best;
}

const std::vector<uint16_t>& Renderer::render(const Scene& scene, int w, int h, float time) {
  w = std::max(1, w);
  h = std::max(1, h);
  if (int(rgb.size()) != w * h * 3) rgb.assign(size_t(w) * size_t(h) * 3, 0.0f);
  if (int(fb.size()) != w * h) fb.assign(size_t(w) * size_t(h), 0);
  const Ctx ctx_base{&scene, &terrain_, &bounds_, time};

  // Camera basis.
  Vec3 fwd = normalize(scene.cam.target - scene.cam.pos);
  Vec3 right = normalize(cross(fwd, Vec3(0, 1, 0)));
  if (length(cross(fwd, Vec3(0, 1, 0))) < 1e-5f) right = Vec3(1, 0, 0);
  Vec3 up = cross(right, fwd);
  float aspect = float(w) / float(h);
  float tanHalf = std::tan(clampf(scene.cam.fov, 5.0f, 150.0f) * 0.5f * 3.14159265358979323846f / 180.0f);
  int ss = std::max(1, std::min(4, scene.ssaa));
  int tileW = 32, tileH = 32;
  int tilesX = (w + tileW - 1) / tileW, tilesY = (h + tileH - 1) / tileH;
  int tileCount = tilesX * tilesY;
  float* out = rgb.data();

  double t0 = nowMs();
  pool_.parallelFor(tileCount, [&](int ti) {
    int tx = ti % tilesX, ty = ti / tilesX;
    int x0 = tx * tileW, x1 = std::min(w, x0 + tileW);
    int y0 = ty * tileH, y1 = std::min(h, y0 + tileH);
    for (int y = y0; y < y1; ++y) {
      for (int x = x0; x < x1; ++x) {
        Vec3 acc(0, 0, 0);
        for (int sy = 0; sy < ss; ++sy) {
          for (int sx = 0; sx < ss; ++sx) {
            float jx = (float(sx) + 0.5f) / float(ss);
            float jy = (float(sy) + 0.5f) / float(ss);
            float u = ((float(x) + jx) / float(w) * 2.0f - 1.0f) * aspect * tanHalf;
            float v = (1.0f - (float(y) + jy) / float(h) * 2.0f) * tanHalf;
            Vec3 dir = normalize(fwd + right * u + up * v);
            acc += traceRay(ctx_base, scene.cam.pos, dir, 0, nullptr);
          }
        }
        float inv = 1.0f / float(ss * ss);
        size_t i = (size_t(y) * size_t(w) + size_t(x)) * 3;
        out[i + 0] = acc.x * inv;
        out[i + 1] = acc.y * inv;
        out[i + 2] = acc.z * inv;
      }
    }
  });
  double t1 = nowMs();
  ditherRgb565(pool_, rgb.data(), w, h, scene.exposure, fb.data());
  double t2 = nowMs();
  stats.rtMs = t1 - t0;
  stats.ditherMs = t2 - t1;
  return fb;
}
