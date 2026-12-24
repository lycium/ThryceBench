// Whitted ray tracer: 16-ray packets, max-mip heightfield marching, interval CSG, procedural shading in naive sRGB.
#include "render.h"
#include <bit>
#include <chrono>
#include "noise.h"

namespace {
constexpr float kFar = 1e6f, kEps = 2e-3f;
constexpr int kLevels = 10, kStride = kGrid + 1;
enum { kSky, kTerrain, kGround, kWater, kObject };  // hit ids; objects are kObject + primitive index

constexpr int mipOffset(int level) { int o = 0; for (int l = 0; l < level; ++l) o += (kGrid >> l) * (kGrid >> l); return o; }
alignas(64) constexpr std::array<float, 16> kMipOffset = [] { std::array<float, 16> a{}; for (int i = 0; i < 16; ++i) a[size_t(i)] = float(mipOffset(std::min(i, kLevels))); return a; }();

double now() { return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now().time_since_epoch()).count(); }

struct Tracer {
  const Frame& f;
  const float* height; const float* mips; const int* normal; float maxHeight;
  const Prim* prims; const Group* groups; const Material* mats;

  // --- heightfield --------------------------------------------------------------------------------
  M terrain(const V3& o, const V3& d, M act, F tMin, F& best) const {
    const float cell = f.ter.size / float(kGrid), inv = 1.f / cell, half = f.ter.size * .5f;
    const F tiny(1e-7f), n = F(float(kGrid));
    const F ox = (o.x + F(half)) * F(inv), oz = (o.z + F(half)) * F(inv);
    F dx = d.x * F(inv), dz = d.z * F(inv), dy = d.y;
    dx = sel(abs(dx) < tiny, tiny, dx); dz = sel(abs(dz) < tiny, tiny, dz); dy = sel(abs(dy) < tiny, tiny, dy);
    const F ix = F(1.f) / dx, iz = F(1.f) / dz, iy = F(1.f) / dy;
    const F ax = -ox * ix, bx = (n - ox) * ix, az = -oz * iz, bz = (n - oz) * iz;
    const F ty = (F(maxHeight) - o.y) * iy;
    F t = max(max(min(ax, bx), min(az, bz)), tMin), end = min(min(max(ax, bx), max(az, bz)), best);
    t = sel(dy < F(0.f), max(t, ty), t); end = sel(dy < F(0.f), end, min(end, ty));
    M live = act & (t < end), hit = none();
    if (!any(live)) return hit;
    const F nudge = F(2e-3f) * min(abs(ix), abs(iz));
    const I sx = sel(dx > F(0.f), I(1), I(0)), sz = sel(dz > F(0.f), I(1), I(0));
    I level(4);
    t += nudge;
    for (int guard = 0; guard < 2000; ++guard) {
      const F px = ox + dx * t, pz = oz + dz * t;
      const I last(kGrid - 1);
      const I cx = sarv(min(max(toI(px), I(0)), last), level), cz = sarv(min(max(toI(pz), I(0)), last), level);
      const F ex = (toF(shlv(cx + sx, level)) - ox) * ix, ez = (toF(shlv(cz + sz, level)) - oz) * iz;
      const F out = min(min(ex, ez), end);
      const I width = sarv(I(kGrid), level);
      const F top = gather(mips, table(level) + cz * width + cx);
      const F low = o.y + dy * sel(dy < F(0.f), max(out, t), t);
      const M over = low > top, leaf = (level == I(0)) & ~over & live;
      if (any(leaf)) {
        const I i = cz * I(kStride) + cx;
        const F h00 = gather(height, i), h10 = gather(height + 1, i), h01 = gather(height + kStride, i), h11 = gather(height + kStride + 1, i);
        const F a = h10 - h00, b = h01 - h00, k = h11 - h10 - b, u = px - toF(cx), v = pz - toF(cz);
        const F A0 = -k * dx * dz, B = dy - a * dx - b * dz - k * (u * dz + v * dx), C = o.y + dy * t - h00 - a * u - b * v - k * u * v;
        const F A = sel(abs(A0) < F(1e-9f), F(1e-9f), A0), disc = B * B - F(4.f) * A * C;
        const F q = F(-.5f) * (B + signOf(B) * sqrt(max(disc, 0.f)));
        const F r0 = q / A, r1 = C / sel(abs(q) < F(1e-12f), F(1e-12f), q), span = out - t + nudge;
        const F big(kFar), p0 = sel(r0 < F(0.f), big, r0), p1 = sel(r1 < F(0.f), big, r1);
        const F s = sel(C <= F(0.f), F(0.f), min(p0, p1));
        const M found = leaf & (disc >= F(0.f)) & (s <= span);
        best = sel(found, t + s, best);
        hit |= found; live &= ~found;
      }
      const M skip = over | (level == I(0));
      // Climb only when the exit crosses into a different parent cell.
      const M climb = ((ex < ez) & ((cx & I(1)) == sx)) | ((ez <= ex) & ((cz & I(1)) == sz));
      t = sel(skip, max(out, t) + nudge, t);
      level = sel(skip, sel(climb, min(level + I(1), I(kLevels - 1)), level), level - I(1));
      live &= t < end;
      if (!any(live)) break;
    }
    return hit;
  }
  static I table(I level) { return toI(table16(kMipOffset.data(), level)); }

  // --- primitives & CSG -----------------------------------------------------------------------------
  static V3 toLocal(const Prim& p, const V3& v, bool point) {
    const F w(point ? 1.f : 0.f);
    return {v.x * F(p.r0.x) + v.y * F(p.r0.y) + v.z * F(p.r0.z) + F(p.r0.w) * w, v.x * F(p.r1.x) + v.y * F(p.r1.y) + v.z * F(p.r1.z) + F(p.r1.w) * w,
            v.x * F(p.r2.x) + v.y * F(p.r2.y) + v.z * F(p.r2.z) + F(p.r2.w) * w};
  }
  static void plane(F dist, F den, F& t0, F& t1) {  // clip to dist - den * t >= 0
    den = sel(abs(den) < F(1e-9f), F(1e-9f), den);
    const F t = dist / den;
    t1 = sel(den > F(0.f), min(t1, t), t1); t0 = sel(den > F(0.f), t0, max(t0, t));
  }
  static void slab(F o, F d, F& t0, F& t1) { plane(F(1.f) - o, d, t0, t1); plane(F(1.f) + o, -d, t0, t1); }
  static void quadric(F a, F b, F c, F& t0, F& t1) {
    a = sel(abs(a) < F(1e-9f), F(1e-9f), a);
    const F disc = b * b - a * c, r = sqrt(max(disc, 0.f)), ia = F(1.f) / a;
    const M ok = F(0.f) <= disc;
    t0 = sel(ok, max(t0, (-b - r) * ia), F(kFar)); t1 = sel(ok, min(t1, (-b + r) * ia), F(-kFar));
  }
  static void interval(const Prim& p, const V3& wo, const V3& wd, F& t0, F& t1) {
    const V3 o = toLocal(p, wo, true), d = toLocal(p, wd, false);
    const F half(.5f), one(1.f);
    t0 = F(-kFar); t1 = F(kFar);
    switch (p.type) {
      case Sphere: quadric(dot(d, d), dot(o, d), dot(o, o) - one, t0, t1); break;
      case Box: slab(o.x, d.x, t0, t1); slab(o.y, d.y, t0, t1); slab(o.z, d.z, t0, t1); break;
      case Cylinder: slab(o.y, d.y, t0, t1); quadric(d.x * d.x + d.z * d.z, o.x * d.x + o.z * d.z, o.x * o.x + o.z * o.z - one, t0, t1); break;
      case Cone: {
        slab(o.y, d.y, t0, t1);
        const F h = (one - o.y) * half, k = d.y * half, a0 = d.x * d.x + d.z * d.z - k * k, a = sel(abs(a0) < F(1e-7f), F(1e-7f), a0);
        const F b = o.x * d.x + o.z * d.z + h * k, c = o.x * o.x + o.z * o.z - h * h, disc = b * b - a * c, r = sqrt(max(disc, 0.f)), ia = one / a;
        const F lo = min((-b - r) * ia, (-b + r) * ia), hi = max((-b - r) * ia, (-b + r) * ia);
        const M ok = F(0.f) <= disc, closed = F(0.f) < a, down = d.y < F(0.f);
        const F n0 = sel(closed, max(t0, lo), sel(down, max(t0, hi), t0)), n1 = sel(closed, min(t1, hi), sel(down, t1, min(t1, lo)));
        t0 = sel(ok, n0, F(kFar)); t1 = sel(ok, n1, F(-kFar));
        break;
      }
      case Pyramid: {
        plane(one + o.y, -d.y, t0, t1);
        const F h = (one - o.y) * half, k = d.y * half;
        plane(h - o.x, d.x + k, t0, t1); plane(h + o.x, k - d.x, t0, t1); plane(h - o.z, d.z + k, t0, t1); plane(h + o.z, k - d.z, t0, t1);
        break;
      }
      default:
        slab(o.x + o.y + o.z, d.x + d.y + d.z, t0, t1); slab(o.x + o.y - o.z, d.x + d.y - d.z, t0, t1);
        slab(o.x - o.y + o.z, d.x - d.y + d.z, t0, t1); slab(o.y + o.z - o.x, d.y + d.z - d.x, t0, t1);
    }
  }
  static V3 primNormal(const Prim& p, const V3& w) {  // unnormalised-gradient -> world
    const V3 q = toLocal(p, w, true), a{abs(q.x), abs(q.y), abs(q.z)};
    const F zero(0.f), r = sqrt(q.x * q.x + q.z * q.z);
    V3 n = q;
    switch (p.type) {
      case Sphere: break;
      case Box: {
        const M mx = (a.x >= a.y) & (a.x >= a.z), my = ~mx & (a.y >= a.z);
        n = {sel(mx, q.x, zero), sel(my, q.y, zero), sel(mx | my, zero, q.z)};
        break;
      }
      case Cylinder: { const M cap = a.y > r; n = {sel(cap, zero, q.x), sel(cap, q.y, zero), sel(cap, zero, q.z)}; break; }
      case Cone: {
        const F h = (F(1.f) - q.y) * F(.5f); const M cap = abs(q.y + F(1.f)) < abs(r - h);
        n = {sel(cap, zero, q.x), sel(cap, F(-1.f), h * F(.5f)), sel(cap, zero, q.z)};
        break;
      }
      case Pyramid: {
        const F h = (F(1.f) - q.y) * F(.5f); const M cap = abs(q.y + F(1.f)) < abs(max(a.x, a.z) - h), mx = a.x > a.z;
        n = {sel(cap | ~mx, zero, signOf(q.x)), sel(cap, F(-1.f), F(.5f)), sel(cap | mx, zero, signOf(q.z))};
        break;
      }
      default: n = {signOf(q.x), signOf(q.y), signOf(q.z)};
    }
    if (p.op == Negative) n = n * F(-1.f);
    return normalize(V3(p.r0.x, p.r0.y, p.r0.z) * n.x + V3(p.r1.x, p.r1.y, p.r1.z) * n.y + V3(p.r2.x, p.r2.y, p.r2.z) * n.z);
  }
  // A primitive surface at t bounds the solid iff toggling that primitive's inside flag toggles the CSG expression.
  void objects(const V3& o, const V3& d, M act, F tMin, F& best, I& id, int first, int last) const {
    auto safe = [](F x) { return F(1.f) / sel(abs(x) < F(1e-9f), F(1e-9f), x); };
    const V3 inv{safe(d.x), safe(d.y), safe(d.z)};
    for (int g = first; g < last; ++g) {
      const Group& G = groups[g];
      const V3 a = (V3(G.lo) - o) * inv, b = (V3(G.hi) - o) * inv;
      const F n = max(max(min(a.x, b.x), min(a.y, b.y)), max(min(a.z, b.z), tMin)), x = min(min(max(a.x, b.x), max(a.y, b.y)), min(max(a.z, b.z), best));
      const M in = act & (n <= x);
      if (!any(in)) continue;
      F t0[kMaxGroup], t1[kMaxGroup];
      for (int i = 0; i < G.count; ++i) interval(prims[G.first + i], o, d, t0[i], t1[i]);
      for (int i = 0; i < G.count; ++i) {
        const M solid = in & (t0[i] < t1[i]);
        if (!any(solid)) continue;
        for (const F& t : {t0[i], t1[i]}) {
          M cand = solid & (tMin < t) & (t < best);
          if (G.count > 1 && any(cand)) {
            const int op = prims[G.first + i].op;
            M pos = none(), neg = none(), both = full();
            for (int j = 0; j < G.count; ++j) {
              if (j == i) continue;
              const M inside = (t0[j] < t) & (t < t1[j]);
              switch (prims[G.first + j].op) { case Positive: pos |= inside; break; case Negative: neg |= inside; break; default: both &= inside; }
            }
            cand &= both & ~neg & (op == Positive ? ~pos : pos);
          }
          best = sel(cand, t, best); id = sel(cand, I(kObject + G.first + i), id);
        }
      }
    }
  }

  // --- atmosphere -----------------------------------------------------------------------------------
  F cumulus(F x, F z, F fw, int octaves, M act) const {
    const float s = .012f / f.sky.cloudScale;
    const F u = x * F(s) + F(f.time * f.sky.wind * .02f), v = z * F(s) + F(f.time * f.sky.wind * .007f);
    const F n = fbm2(u, v, lodOctaves(fw * F(s), octaves), f.sky.cloudDetail, act) * F(.62f) + F(.5f);
    const float edge = 1.f - f.sky.cover;
    return smooth(edge, edge + f.sky.cloudSoft, n);
  }
  F shellDistance(F oy, F dy, float h) const {  // cloud layer on a gently curved planet
    const F R(4000.f), b = R * dy;
    return sqrt(b * b + F(2.f) * R * max(F(h) - oy, 1.f)) - b;
  }
  V3 sky(const V3& o, const V3& d, F spread, M act) const {
    const Sky& s = f.sky;
    const F up = max(d.y, 0.f), mu = dot(d, V3(f.sun));
    V3 c = mix(V3(s.horizon), V3(s.zenith), pow(up, s.gradient));
    if (s.stars > 0) {
      const V3 q = d * F(170.f), i{floor(q.x), floor(q.y), floor(q.z)};
      I h = (toI(i.x) * I(kHX)) ^ (toI(i.y) * I(kHY)) ^ (toI(i.z) * I(kHZ));
      h = (h ^ shr(h, 15)) * I(kHM); h = h ^ shr(h, 13);
      const M on = (h & I(255)) < I(7);
      const V3 r = q - i - V3(.5f);
      const F b = sat(F(1.f) - dot(r, r) * F(9.f)) * toF(shr(h, 8) & I(255)) * F(s.stars / 200.f) * sat(up * F(5.f));
      c = c + V3(sel(on, b, F(0.f)));
    }
    const F m = sat(mu);
    c = c + V3(s.sunColor) * (pow(m, 7.f) * F(.22f * s.glow) + pow(m, 90.f) * F(.4f * s.glow));
    if (s.sunSize > 0) {
      const float edge = std::cos(s.sunSize * .0174533f), soft = std::max((1.f - edge) * .12f, 2e-6f);
      c = mix(c, V3(s.sunColor) * F(1.25f), smooth(edge - soft, edge, mu));
    }
    if (s.rainbow > 0) {
      const F x = (-mu - F(.743f)) * F(70.f);  // antisolar 42 degrees; red outermost
      auto band = [&](float at) { const F e = (x - F(at)) * F(1.7f); return exp(-e * e) * F(s.rainbow * .5f); };
      c = c + V3(band(-.6f), band(0.f), band(.6f));
    }
    const M above = act & (F(.002f) < d.y);
    if (s.cirrus > 0 && any(above)) {
      const F t = shellDistance(o.y, d.y, s.cloudHeight * 2.2f), k(.006f / s.cirrusScale);
      const F x = (o.x + d.x * t) * k + F(f.time * s.wind * .008f), z = (o.z + d.z * t) * k;
      const F fw = t * spread * k * F(2.f), bend = noise2(x * F(.7f), z * F(.7f)).v;
      const F n = fbm2(x * F(.8f) + bend * F(.6f), z * F(3.2f) + bend, lodOctaves(fw, 6), .58f, above);
      c = mix(c, mix(V3(s.cloudLit), c, .25f), sel(above, smooth(-.15f, 1.f, n) * F(s.cirrus), F(0.f)));
    }
    if (s.cover > 0 && any(above)) {
      const F t = shellDistance(o.y, d.y, s.cloudHeight), x = o.x + d.x * t, z = o.z + d.z * t, fw = t * spread;
      const F a = cumulus(x, z, fw, 8, above);
      if (any(above & (F(0.f) < a))) {
        const float reach = 9.f * s.cloudScale;  // relief: density difference toward the sun
        const F b = cumulus(x + F(f.sun.x * reach), z + F(f.sun.z * reach), fw, 5, above);
        const F light = sat(F(.62f) + (a - b) * F(.75f) - a * F(.30f)), rim = pow(m, 12.f) * (F(1.f) - a) * F(.6f * s.glow);
        const V3 cc = mix(V3(s.cloudDark), V3(s.cloudLit), light) + V3(s.sunColor) * rim;
        c = mix(c, cc, sel(above, a * F(.96f), F(0.f)));
      }
    }
    return c;
  }
  F hazeAmount(F oy, F dy, F t) const {  // analytic exponential-height optical depth
    const float H = f.sky.hazeHeight, base = f.wat.enabled ? f.wat.level : f.groundLevel;
    const F x = clamp(dy * t * F(1.f / H), -30.f, 60.f), slope = sel(abs(x) < F(1e-3f), F(1.f), (F(1.f) - exp(-x)) / sel(abs(x) < F(1e-3f), F(1.f), x));
    return F(1.f) - exp(-exp(-max(oy - F(base), 0.f) * F(1.f / H)) * F(f.sky.haze * .01f) * t * slope);
  }
  V3 hazeTint(const V3& d) const { return mix(V3(f.sky.hazeColor), V3(f.sky.sunColor), pow(sat(dot(d, V3(f.sun))), 8.f) * F(.45f * std::min(f.sky.glow, 1.5f))); }

  // --- shading --------------------------------------------------------------------------------------
  struct Surface { V3 color, n; F ambient, diffuse, specular, shininess, reflect, transmit, ior, metal; };

  static void bumpNormal(V3& n, const V3& g, F amount) { const F along = dot(g, n); n = normalize(n - (g - n * along) * amount); }

  void terrainSurface(const V3& p, const V3& n0, F fw, M act, Surface& s) const {
    const Terrain& t = f.ter;
    const float ref = f.wat.enabled ? f.wat.level : f.groundLevel, ih = 1.f / std::max(t.height, 1.f);
    V3 n = n0;
    if (t.bump > 0) bumpNormal(n, bump3(p * F(.8f), lodOctaves(fw * F(.8f), 6), act), t.bump);
    const F jitter = fbm3(p * F(.21f), lodOctaves(fw * F(.21f), 5), .55f, act), alt = (p.y - F(ref)) * F(ih) + jitter * F(.07f), flat = n0.y * F(.6f) + n.y * F(.4f) + jitter * F(.05f);
    const F bands = noise2(p.y * F(t.strata) + jitter * F(1.2f), jitter * F(.4f) + F(3.7f)).v;
    V3 c = mix(V3(t.rock), V3(t.rock2), smooth(-.25f, .35f, bands));
    c = mix(c, V3(t.grass), smooth(t.slope - .08f, t.slope + .06f, flat) * (F(1.f) - smooth(t.grassLine - .08f, t.grassLine + .08f, alt)));
    c = mix(c, V3(t.sand), smooth(.55f, .75f, flat) * (F(1.f) - smooth(t.sandLine - .02f, t.sandLine + .03f, alt)));
    c = mix(c, V3(t.snow), smooth(.42f, .60f, flat) * smooth(t.snowLine - .06f, t.snowLine + .06f, alt));
    const F grain = fbm3(p * F(2.7f), lodOctaves(fw * F(2.7f), 5), .6f, act);
    s.color = sel(act, c * (F(1.f) + grain * F(.45f * t.grain)), s.color);
    s.n = sel(act, n, s.n);
  }
  void materialSurface(const Material& m, const V3& q0, F fw, M act, Surface& s) const {
    const V3 q = q0 * F(m.scale);
    const F lod = fw * F(m.scale), oct = lodOctaves(lod, m.octaves);
    F v(0.f);
    auto vein = [](F x) { return x * x * x; };
    if (m.pattern == 2 || m.pattern == 4 || m.pattern == 7) {
      const F a = fbm3<true>(q, oct, .5f, act);
      v = m.pattern == 2 ? vein(F(.5f) + F(.5f) * sinTau(q.x * F(.35f) + q.y * F(.2f) + a * F(.45f * m.turb))) : m.pattern == 4 ? a * F(1.1f * std::max(m.turb, .1f)) : sat(F(1.f) - a * F(1.6f)) ;
    } else if (m.pattern == 6) {
      const F s0 = floor(q.x + F(.003f)) + floor(q.y + F(.003f)) + floor(q.z + F(.003f)), h = s0 * F(.5f);
      v = mix(sel(F(.25f) < h - floor(h), F(1.f), F(0.f)), F(.5f), smooth(.4f, 1.2f, lod));
    } else if (m.pattern) {
      const F a = fbm3(q, oct, .5f, act);
      if (m.pattern == 1) v = F(.5f) + a * F(.75f * m.turb);
      else if (m.pattern == 3) { const F r = sqrt(q.x * q.x + q.z * q.z) * F(1.6f) + a * F(.5f * m.turb), g = r - floor(r); v = mix(g * smooth(1.f, .82f, g), F(.4f), smooth(.3f, 1.f, lod)); }
      else v = F(.5f) + noise2(q.y * F(2.4f) + a * F(.6f * m.turb), a * F(.3f)).v * F(.8f);
    }
    v = sat((v - F(.5f)) * F(m.contrast) + F(.5f));
    const V3 c = mix(mix(V3(m.a), V3(m.b), sat(v * F(2.f))), V3(m.c), sat(v * F(2.f) - F(1.f)));
    s.color = sel(act, c, s.color);
    if (m.bump > 0) { V3 n = s.n; bumpNormal(n, bump3(q * F(2.f), lodOctaves(lod * F(2.f), 5), act), m.bump * .5f); s.n = sel(act, n, s.n); }
    auto put = [&](F& dst, float x) { dst = sel(act, F(x), dst); };
    put(s.ambient, m.ambient); put(s.diffuse, m.diffuse); put(s.specular, m.specular); put(s.shininess, m.shininess);
    put(s.reflect, m.reflect_); put(s.transmit, m.transmit); put(s.ior, m.ior); put(s.metal, m.metal);
  }
  V3 gridNormal(const V3& p) const {
    const float inv = float(kGrid) / f.ter.size, half = f.ter.size * .5f;
    const F hi(float(kGrid) - .001f), x = clamp((p.x + F(half)) * F(inv), 0.f, hi), z = clamp((p.z + F(half)) * F(inv), 0.f, hi);
    const F ix = floor(x), iz = floor(z), u = x - ix, v = z - iz;
    const I i = toI(iz) * I(kStride) + toI(ix), n00 = gather(normal, i), n10 = gather(normal + 1, i), n01 = gather(normal + kStride, i), n11 = gather(normal + kStride + 1, i);
    auto lerp = [&](auto get) { return mix(mix(get(n00), get(n10), u), mix(get(n01), get(n11), u), v) * F(16.f / 32767.f); };
    return normalize({-lerp([](I a) { return toF(sar(a << 16, 16)); }), F(1.f), -lerp([](I a) { return toF(sar(a, 16)); })});
  }
  V3 shadow(const V3& p, const V3& n, M act) const {
    V3 light(1.f);
    if (f.sun.y < -.02f) return V3(0.f);
    const V3 o = p + n * F(.02f), d(f.sun);
    M live = act & (F(0.f) < dot(n, d));
    light = sel(live, light, V3(0.f));  // surfaces facing away are dark, whatever their bump says
    if (!any(live)) return light;
    if (f.ter.enabled) {
      const float bias = f.ter.size / float(kGrid) * .35f;
      F t(kFar);
      const M hit = terrain(o + n * F(bias), d, live, F(0.f), t);
      light = sel(hit, V3(0.f), light); live &= ~hit;
    }
    for (int g = 0; g < f.groups && any(live); ++g) {  // glass tints the light once per solid
      F t(kFar); I id(0);
      objects(o, d, live, F(kEps), t, id, g, g + 1);
      unsigned left = bits(live & (id >= I(kObject)));
      int ids[W]; store(ids, id);
      while (left) {
        const int k = ids[std::countr_zero(left)];
        const M same = live & (id == I(k));
        const Material& m = mats[prims[k - kObject].mat];
        light = sel(same, light * V3(m.a) * F(m.transmit), light);
        if (m.transmit <= 0) live &= ~same;
        left &= ~bits(same);
      }
    }
    if (f.sky.cloudShadow > 0 && f.sky.cover > 0 && f.sun.y > .05f) {
      const F t = min((F(f.sky.cloudHeight) - p.y) * F(1.f / f.sun.y), 2000.f);
      light = light * (F(1.f) - cumulus(p.x + d.x * t, p.z + d.z * t, F(.5f), 3, act) * F(f.sky.cloudShadow));
    }
    return light;
  }

  // w: per-channel ray weight; dist: path length so far (texture LOD); acc: accumulated colour.
  void trace(const V3& o, const V3& d, M act, const V3& w, F dist, int depth, V3& acc) const {
    act &= F(.012f) < max(w.x, max(w.y, w.z));
    if (!any(act)) return;
    const M under = f.wat.enabled ? act & (o.y + d.y * F(1e-3f) < F(f.wat.level)) : none();
    F t = sel(under, F(4.f / f.wat.density), F(kFar)); I id(0);  // murk hides everything beyond this
    const F tMin(kEps);
    objects(o, d, act, tMin, t, id, 0, f.groups);
    if (f.ter.enabled) id = sel(terrain(o, d, act, F(0.f), t), I(kTerrain), id);
    if (f.wat.enabled) {
      const F s = (F(f.wat.level) - o.y) / sel(abs(d.y) < F(1e-7f), F(1e-7f), d.y);
      const M hit = (tMin < s) & (s < t);
      t = sel(hit, s, t); id = sel(hit, I(kWater), id);
    }
    if (f.groundMat >= -1) {
      const F s = (F(f.groundLevel) - o.y) / sel(abs(d.y) < F(1e-7f), F(1e-7f), d.y);
      const M hit = (tMin < s) & (s < t);
      t = sel(hit, s, t); id = sel(hit, I(kGround), id);
    }
    const M solid = act & ~(id == I(kSky)), miss = act & ~solid & ~under;
    const F spread(f.pixel), total = dist + t;
    const F murk = F(1.f) - exp(-t * F(f.wat.density)), haze = sel(under, murk, hazeAmount(o.y, d.y, min(t, 6000.f)));
    const V3 fogColor = sel(under, V3(f.wat.color) * F(.4f + .8f * std::max(f.sun.y, 0.f)), hazeTint(d));
    const F clear = F(1.f) - haze;
    V3 color(0.f);
    if (any(miss)) color = sky(o, d, spread, miss);
    Surface s;
    V3 p, face;
    M entering = full();
    if (any(solid)) {
      p = o + d * sel(solid, t, F(0.f));
      const F fw = total * spread;
      s = {V3(0.f), V3(0.f, 1.f, 0.f), .85f, .95f, .04f, 12.f, 0.f, 0.f, 1.f, 0.f};
      face = s.n;
      const M land = solid & (id == I(kTerrain)), ground = solid & (id == I(kGround)), water = solid & (id == I(kWater));
      if (any(land)) face = sel(land, gridNormal(p), face);
      M earth = land;
      if (f.groundMat >= 0) { s.n = face; if (any(ground)) materialSurface(mats[f.groundMat], p, fw, ground, s); }
      else earth |= ground;
      if (any(earth)) terrainSurface(p, face, fw, earth, s);
      if (any(water)) {
        const Water& q = f.wat;
        const float k = .55f / q.rippleScale;
        V3 n(0.f, 1.f, 0.f);
        F x = p.x * F(k), z = p.z * F(k), gx(0.f), gz(0.f);
        constexpr float kPersist[5] = {1.f, .8f, .62f, .45f, .3f};
        const F oct = lodOctaves(fw * F(k) * F(2.f), 5);
        for (int i = 0; i < 5; ++i) {
          const float drift = f.time * (.35f + .12f * float(i)) * (i & 1 ? -1.f : 1.f);
          const N2 r = noise2<true>(x + F(drift), z + F(drift * .6f));
          const F a = sat(oct - F(float(i))) * F(kPersist[i]);
          if (i & 1) { gx += r.dy * a; gz += r.dx * a; } else { gx += r.dx * a; gz += r.dy * a; }
          const F nx = z * F(1.93f) + F(3.1f); z = x * F(1.93f) + F(7.7f); x = nx;
        }
        n = normalize({-gx * F(q.ripple), F(1.f), -gz * F(q.ripple)});
        s.n = sel(water, n, s.n); s.color = sel(water, V3(q.color), s.color);
        auto put = [&](F& dst, F v) { dst = sel(water, v, dst); };
        put(s.reflect, sel(under, F(0.f), F(q.reflect_))); put(s.transmit, sel(under, F(1.f), F(q.clarity * (1.f - q.reflect_)))); put(s.ior, q.ior); put(s.specular, q.specular); put(s.shininess, 220.f);
        put(s.diffuse, .5f); put(s.ambient, .8f);
      }
      const M object = solid & (id >= kObject);
      if (any(object)) {
        int ids[W]; store(ids, id);
        for (unsigned left = bits(object); left;) {
          const int k = ids[std::countr_zero(left)] - kObject;
          const Prim& q = prims[k];
          const M same = object & (id == I(k + kObject));
          left &= ~bits(same);
          const V3 n = primNormal(q, p);
          face = sel(same, n, face); s.n = sel(same, n, s.n);
          V3 local = toLocal(q, p, true);  // undo the scale: textures keep world density
          auto len = [](const vec4& r) { return F(1.f / std::sqrt(r.x * r.x + r.y * r.y + r.z * r.z)); };
          local = {local.x * len(q.r0), local.y * len(q.r1), local.z * len(q.r2)};
          materialSurface(mats[q.mat], local, fw, same, s);
        }
      }
      entering = dot(d, face) < F(0.f);
      const F flip = sel(entering, F(1.f), F(-1.f));
      face = face * flip; s.n = s.n * flip;
      const V3 sun(f.sun);
      const F nl = max(dot(s.n, sun), 0.f);
      const M lit = solid & (F(0.f) < nl);
      V3 light(0.f);
      if (any(lit)) light = shadow(p, face, lit) * V3(f.sky.sunColor);
      const F mirror = max(dot(d, sun) - F(2.f) * dot(d, s.n) * dot(s.n, sun), 0.f);
      const F dome = F(.62f) + F(.38f) * s.n.y, local = sat(F(1.f) - s.reflect - s.transmit);
      V3 c = s.color * (V3(f.sky.ambientColor) * (s.ambient * dome * F(f.sky.ambient * 1.6f)) + light * (s.diffuse * nl)) * local;
      c = c + light * (s.specular * pow(mirror, s.shininess));
      color = sel(solid, c, color);
    }
    acc = acc + sel(act, w * (color * clear + fogColor * haze), V3(0.f));
    if (depth <= 0 || !any(solid)) return;

    const V3 mirrorDir = normalize(d - s.n * (F(2.f) * dot(d, s.n)));
    M bounce = solid & (F(0.f) < s.reflect);
    if (any(bounce)) {
      V3 r = mirrorDir;
      const F below = dot(r, face);  // rippled mirrors must not aim through their own surface
      r = sel(below < F(.01f), normalize(r + face * (F(.02f) - below)), r);
      trace(p + face * F(kEps), r, bounce, w * mix(V3(1.f), s.color, s.metal) * (s.reflect * clear), total * sel(id >= I(kObject), F(3.f), F(1.5f)), depth - 1, acc);
    }
    const M through = solid & (F(0.f) < s.transmit);
    if (any(through)) {
      const M wet = id == I(kWater);
      const F eta = sel(wet, sel(under, s.ior, F(1.f) / s.ior), sel(entering, F(1.f) / s.ior, s.ior));
      const F c = -dot(d, s.n), k = F(1.f) - eta * eta * (F(1.f) - c * c);
      const M total_ = k < F(0.f);
      const V3 bent = normalize(d * eta + s.n * (eta * c - sqrt(max(k, 0.f))));
      trace(p + face * sel(total_, F(kEps), F(-kEps)), sel(total_, mirrorDir, bent), through, w * sel(wet, V3(1.f), s.color) * (s.transmit * clear), total, depth - 1, acc);
    }
  }
  V3 camera(F x, F y) const {  // pixel coordinates -> ray direction
    const F u = (x - F(float(f.width) * .5f)) * F(f.pixel), v = (F(float(f.height) * .5f) - y) * F(f.pixel);
    return normalize(V3(f.fwd) + V3(f.right) * u + V3(f.up) * v);
  }
  V3 radiance(F x, F y, M act) const {
    V3 acc(0.f);
    trace(V3(f.eye), camera(x, y), act, V3(1.f), F(0.f), f.depth, acc);
    return {sat(acc.x), sat(acc.y), sat(acc.z)};
  }
};

I pack(const V3& c) { return toI(c.x * F(2047.f) + F(.5f)) | (toI(c.y * F(2047.f) + F(.5f)) << 11) | (toI(c.z * F(1023.f) + F(.5f)) << 22); }
constexpr int kTile = 32, kPacketX = 4, kPacketY = W / kPacketX;
struct Lanes { alignas(64) float x[W], y[W]; };
constexpr Lanes kLanes = [] { Lanes l{}; for (int i = 0; i < W; ++i) { l.x[i] = float(i % kPacketX); l.y[i] = float(i / kPacketX); } return l; }();
float r2x(int i) { return fract(.5f + float(i) * .7548776662f); }
float r2y(int i) { return fract(.5f + float(i) * .5698402910f); }
}  // namespace

void Renderer::buildTerrain(const Terrain& t) {
  height_.resize(size_t(kStride * kStride) + W);
  normal_.resize(size_t(kStride * kStride) + W);
  mips_.resize(size_t(mipOffset(kLevels + 1)));
  const float cell = t.size / float(kGrid), half = t.size * .5f;
  pool_.run(kStride, [&](int z) {
    alignas(64) float lane[W], tail[W];
    for (int i = 0; i < W; ++i) lane[i] = float(i);
    for (int x = 0; x < kStride; x += W) {
      const F h = terrainHeight(t, (load(lane) + F(float(x))) * F(cell) - F(half), F(float(z) * cell - half));
      store(tail, h);
      std::memcpy(&height_[size_t(z * kStride + x)], tail, sizeof(float) * size_t(std::min(W, kStride - x)));
    }
  });
  pool_.run(kStride, [&](int z) {
    const int z0 = std::max(z - 1, 0), z1 = std::min(z + 1, kGrid);
    for (int x = 0; x < kStride; ++x) {
      const int x0 = std::max(x - 1, 0), x1 = std::min(x + 1, kGrid);
      auto quant = [](float s) { return int(std::clamp(s, -15.9f, 15.9f) * (32767.f / 16.f)); };
      const float gx = (height_[size_t(z * kStride + x1)] - height_[size_t(z * kStride + x0)]) / (float(x1 - x0) * cell);
      const float gz = (height_[size_t(z1 * kStride + x)] - height_[size_t(z0 * kStride + x)]) / (float(z1 - z0) * cell);
      normal_[size_t(z * kStride + x)] = int(unsigned(quant(gx)) & 0xffffu) | int(unsigned(quant(gz)) << 16);
    }
    if (z == kGrid) return;
    const float* h = &height_[size_t(z * kStride)];
    for (int x = 0; x < kGrid; ++x) mips_[size_t(z * kGrid + x)] = std::max(std::max(h[x], h[x + 1]), std::max(h[x + kStride], h[x + kStride + 1]));
  });
  for (int l = 1; l <= kLevels; ++l) {
    const int n = kGrid >> l;
    const float* src = &mips_[size_t(mipOffset(l - 1))];
    float* dst = &mips_[size_t(mipOffset(l))];
    for (int z = 0; z < n; ++z) for (int x = 0; x < n; ++x) {
      const float* s = src + z * 4 * n + x * 2;
      dst[z * n + x] = std::max(std::max(s[0], s[1]), std::max(s[2 * n], s[2 * n + 1]));
    }
  }
}

void Renderer::setScene(const Scene& s) {
  if (!built_ || std::memcmp(&terrain_, &s.ter, sizeof(Terrain)) != 0) {
    const double t = now();
    buildTerrain(s.ter);
    terrain_ = s.ter; built_ = true;
    timing.terrain = float(now() - t);
  }
  mats_ = s.mats;
  if (mats_.empty()) mats_.push_back(make<Material>());
  buildPrims(s, prims_, groups_);
}

float Renderer::heightAt(float x, float z) const {
  if (!built_ || !terrain_.enabled) return -1e9f;
  const float g = float(kGrid) / terrain_.size, u = (x + terrain_.size * .5f) * g, v = (z + terrain_.size * .5f) * g;
  if (u < 0 || v < 0 || u >= float(kGrid) || v >= float(kGrid)) return terrain_.base;
  const int i = int(v) * kStride + int(u);
  return std::max({height_[size_t(i)], height_[size_t(i + 1)], height_[size_t(i + kStride)], height_[size_t(i + kStride + 1)]});
}

const std::vector<uint16_t>& Renderer::render(const Scene& scene, int w, int h, float time, int aa, int accumulate) {
  setScene(scene);
  const double start = now();
  Frame f = makeFrame(scene, w, h, time);
  f.groups = int(groups_.size());
  const Tracer tr{f, height_.data(), mips_.data(), normal_.data(), mips_.back() + .01f, prims_.data(), groups_.data(), mats_.data()};
  const int stride = w + 2 + kTile, tx = (w + kTile - 1) / kTile, ty = (h + kTile - 1) / kTile;
  const size_t cells = size_t(stride) * size_t(h + 2 + kTile);
  base_.resize(cells); final_.resize(cells); out_.resize(size_t(w) * size_t(h));
  uint32_t* base = base_.data() + stride + 1;  // one-pixel apron for the edge detector
  uint32_t* fin = final_.data() + stride + 1;
  const float jx = accumulate >= 0 ? r2x(accumulate) : .5f, jy = accumulate >= 0 ? r2y(accumulate) : .5f;
  if (accumulate >= 0) accum_.resize(cells * 3);

  pool_.run(tx * ty, [&](int tile) {
    const int x0 = tile % tx * kTile, y0 = tile / tx * kTile, x1 = std::min(x0 + kTile, w), y1 = std::min(y0 + kTile, h);
    for (int y = y0; y < y1; y += kPacketY) for (int x = x0; x < x1; x += kPacketX) {
      V3 c = tr.radiance(load(kLanes.x) + F(float(x) + jx), load(kLanes.y) + F(float(y) + jy), full());
      if (accumulate >= 0) {
        float* a = &accum_[(size_t(y / kPacketY) * size_t(tx * kTile / kPacketX) + size_t(x / kPacketX)) * size_t(W) * 3];
        if (accumulate) c = c + V3(load(a), load(a + W), load(a + 2 * W));
        store(a, c.x); store(a + W, c.y); store(a + 2 * W, c.z);
        c = c * F(1.f / float(accumulate + 1));
      }
      int px[W]; store(px, pack(c));
      for (int r = 0; r < kPacketY; ++r) std::memcpy(base + (y + r) * stride + x, px + r * kPacketX, sizeof(int) * kPacketX);
    }
  });

  const bool refine = aa > 0 && accumulate < 0;
  if (refine) {
    for (int y = 0; y < h; ++y) { base[y * stride - 1] = base[y * stride]; base[y * stride + w] = base[y * stride + w - 1]; }
    std::memcpy(base - stride - 1, base - 1, size_t(w + 2) * 4);
    std::memcpy(base + h * stride - 1, base + (h - 1) * stride - 1, size_t(w + 2) * 4);
    pool_.run(tx * ty, [&](int tile) {
      const int x0 = tile % tx * kTile, y0 = tile / tx * kTile, x1 = std::min(x0 + kTile, w), y1 = std::min(y0 + kTile, h);
      int list[kTile * kTile], count = 0;
      for (int y = y0; y < y1; ++y) {
        const uint32_t* s = base + y * stride;
        std::memcpy(fin + y * stride + x0, s + x0, size_t(x1 - x0) * 4);
        int edge[kTile];
        for (int x = x0; x < x1; ++x) {  // vectorises
          auto far = [](uint32_t a, uint32_t b) {
            const int r = int(a & 2047u) - int(b & 2047u), g = int(a >> 11 & 2047u) - int(b >> 11 & 2047u), l = 2 * (int(a >> 22) - int(b >> 22));
            return std::max(std::max(r < 0 ? -r : r, g < 0 ? -g : g), l < 0 ? -l : l);
          };
          edge[x - x0] = std::max(std::max(far(s[x], s[x - 1]), far(s[x], s[x + 1])), std::max(far(s[x], s[x - stride]), far(s[x], s[x + stride]))) > 180;
        }
        for (int x = x0; x < x1; ++x) if (edge[x - x0]) list[count++] = y << 16 | x;
      }
      // Compact edge pixels: each packet holds W samples of (at most) a few neighbouring pixels.
      const int total = count * aa;
      float sum[kTile * kTile][3];
      for (int i = 0; i < count; ++i) {
        const uint32_t c = base[(list[i] >> 16) * stride + (list[i] & 0xffff)];
        sum[i][0] = float(c & 2047u) / 2047.f; sum[i][1] = float(c >> 11 & 2047u) / 2047.f; sum[i][2] = float(c >> 22) / 1023.f;
      }
      for (int i = 0; i < total; i += W) {
        alignas(64) float x[W], y[W], c[3][W];
        const int n = std::min(W, total - i);
        for (int k = 0; k < W; ++k) {
          const int j = i + std::min(k, n - 1), q = list[j / aa], s = j % aa + 1;
          x[k] = float(q & 0xffff) + r2x(s); y[k] = float(q >> 16) + r2y(s);
        }
        const V3 r = tr.radiance(load(x), load(y), maskFrom((1u << n) - 1u));
        store(c[0], r.x); store(c[1], r.y); store(c[2], r.z);
        for (int k = 0; k < n; ++k) for (int j = 0; j < 3; ++j) sum[(i + k) / aa][j] += c[j][k];
      }
      const float scale = 1.f / float(aa + 1);
      for (int i = 0; i < count; ++i) {
        const float* c = sum[i];
        fin[(list[i] >> 16) * stride + (list[i] & 0xffff)] = uint32_t(c[0] * scale * 2047.f + .5f) | uint32_t(c[1] * scale * 2047.f + .5f) << 11 | uint32_t(c[2] * scale * 1023.f + .5f) << 22;
      }
    });
  }
  const double traced = now();
  ditherRgb565(pool_, refine ? fin : base, stride, w, h, out_.data());
  timing.rt = float(traced - start); timing.dither = float(now() - traced);
  return out_;
}
