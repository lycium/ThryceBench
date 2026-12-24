// Perlin noise and Musgrave fractals: identical functions to the CPU entry's noise.h.
const int HX = int(0x9E3779B1u), HY = int(0x85EBCA77u), HZ = int(0xC2B2AE3Du), HM = int(0x2C1B3C6Du);
uint hash4(int h) { const uint u = uint(h); return ((u ^ u >> 15) * uint(HM)) >> 28; }
float flip(float x, uint h, int bit) { return uintBitsToFloat(floatBitsToUint(x) ^ (h >> bit & 1u) << 31); }
vec2 grad2(uint h) {
  vec2 g = (h & 8u) != 0u ? vec2(.831, .556) : vec2(.981, .195);
  if ((h & 4u) != 0u) g = g.yx;
  return vec2(flip(g.x, h, 0), flip(g.y, h, 1));
}
vec3 grad3(uint h) {  // 12 cube edges, 4 repeated
  if (h < 4u) return vec3(flip(1., h, 0), flip(1., h, 1), 0.);
  if (h < 8u) return vec3(flip(1., h, 0), 0., flip(1., h, 1));
  if (h < 12u) return vec3(0., flip(1., h, 0), flip(1., h, 1));
  return (h & 1u) == 0u ? vec3(flip(1., h, 1), 1., 0.) : vec3(0., -1., flip(1., h, 1));
}
vec2 fade(vec2 t) { return t * t * t * (t * (t * 6. - 15.) + 10.); }
vec3 fade(vec3 t) { return t * t * t * (t * (t * 6. - 15.) + 10.); }
vec2 dfade(vec2 t) { const vec2 s = t * (t - 1.); return 30. * s * s; }
vec3 dfade(vec3 t) { const vec3 s = t * (t - 1.); return 30. * s * s; }

vec3 noise2d(vec2 p) {  // value, d/dx, d/dy
  const vec2 i = floor(p), a = p - i, b = a - 1., u = fade(a), du = dfade(a);
  const ivec2 h = ivec2(i) * ivec2(HX, HY), H = h + ivec2(HX, HY);
  const vec2 ga = grad2(hash4(h.x ^ h.y)), gb = grad2(hash4(H.x ^ h.y)), gc = grad2(hash4(h.x ^ H.y)), gd = grad2(hash4(H.x ^ H.y));
  const float va = dot(ga, a), vb = dot(gb, vec2(b.x, a.y)), vc = dot(gc, vec2(a.x, b.y)), vd = dot(gd, b), k = va - vb - vc + vd;
  return 1.5 * vec3(mix(mix(va, vb, u.x), mix(vc, vd, u.x), u.y), mix(mix(ga, gb, u.x), mix(gc, gd, u.x), u.y) + du * vec2(vb - va + u.y * k, vc - va + u.x * k));
}
float noise2(vec2 p) {
  const vec2 i = floor(p), a = p - i, b = a - 1., u = fade(a);
  const ivec2 h = ivec2(i) * ivec2(HX, HY), H = h + ivec2(HX, HY);
  return 1.5 * mix(mix(dot(grad2(hash4(h.x ^ h.y)), a), dot(grad2(hash4(H.x ^ h.y)), vec2(b.x, a.y)), u.x),
                   mix(dot(grad2(hash4(h.x ^ H.y)), vec2(a.x, b.y)), dot(grad2(hash4(H.x ^ H.y)), b), u.x), u.y);
}
float corner(uint h, vec3 p) {  // dot(grad3(h), p) without materialising the gradient
  if (h >= 12u) return dot(grad3(h), p);
  return flip(h < 8u ? p.x : p.y, h, 0) + flip(h < 4u ? p.y : p.z, h, 1);
}
float noise3(vec3 p) {
  const vec3 i = floor(p), a = p - i, b = a - 1., u = fade(a);
  const ivec3 h = ivec3(i) * ivec3(HX, HY, HZ), H = h + ivec3(HX, HY, HZ);
  const vec4 lo = vec4(corner(hash4(h.x ^ h.y ^ h.z), a), corner(hash4(h.x ^ H.y ^ h.z), vec3(a.x, b.y, a.z)), corner(hash4(h.x ^ h.y ^ H.z), vec3(a.xy, b.z)), corner(hash4(h.x ^ H.y ^ H.z), vec3(a.x, b.yz)));
  const vec4 hi = vec4(corner(hash4(H.x ^ h.y ^ h.z), vec3(b.x, a.yz)), corner(hash4(H.x ^ H.y ^ h.z), vec3(b.xy, a.z)), corner(hash4(H.x ^ h.y ^ H.z), vec3(b.x, a.y, b.z)), corner(hash4(H.x ^ H.y ^ H.z), b));
  const vec4 x = mix(lo, hi, u.x);
  const vec2 y = mix(x.xz, x.yw, u.y);
  return mix(y.x, y.y, u.z);
}
vec3 noise3grad(vec3 p) {
  const vec3 i = floor(p), a = p - i, b = a - 1., u = fade(a), du = dfade(a);
  const ivec3 h = ivec3(i) * ivec3(HX, HY, HZ), H = h + ivec3(HX, HY, HZ);
  vec4 e, de; vec3 g[4];
  for (int k = 0; k < 4; ++k) {
    const vec2 r = vec2((k & 1) != 0 ? b.y : a.y, (k & 2) != 0 ? b.z : a.z);
    const int yz = ((k & 1) != 0 ? H.y : h.y) ^ ((k & 2) != 0 ? H.z : h.z);
    const vec3 ga = grad3(hash4(h.x ^ yz)), gb = grad3(hash4(H.x ^ yz));
    const float va = dot(ga, vec3(a.x, r)), vb = dot(gb, vec3(b.x, r));
    e[k] = mix(va, vb, u.x); de[k] = vb - va; g[k] = mix(ga, gb, u.x);
  }
  const vec2 y = mix(e.xz, e.yw, u.y), dy = mix(de.xz, de.yw, u.y);
  return mix(mix(g[0], g[1], u.y), mix(g[2], g[3], u.y), u.z) + du * vec3(mix(dy.x, dy.y, u.z), mix(e.y - e.x, e.w - e.z, u.z), y.y - y.x);
}
float lodOctaves(float fw, int maxOct) { return clamp(-.5 - log2(max(fw, 1e-30)), 0., float(maxOct)); }
vec2 turn2(vec2 p) { return vec2(1.62 * p.x - 1.19 * p.y + 17.3, 1.19 * p.x + 1.62 * p.y + 9.1); }
vec3 turn3(vec3 p) { return p.yzx * 2.03 + vec3(11.3, 5.7, 7.9); }
float fbm2(vec2 p, float oct, float gain) {
  float sum = 0., amp = 1.;
  for (int i = 0; i < 12 && float(i) < oct; ++i, amp *= gain, p = turn2(p)) sum += noise2(p) * sat(oct - float(i)) * amp;
  return sum;
}
float fbm3(vec3 p, float oct, float gain, bool turbulence) {
  float sum = 0., amp = 1.;
  for (int i = 0; i < 12 && float(i) < oct; ++i, amp *= gain, p = turn3(p)) { const float n = noise3(p); sum += (turbulence ? abs(n) : n) * sat(oct - float(i)) * amp; }
  return sum;
}
vec3 bump3(vec3 p, float oct) {
  vec3 sum = vec3(0);
  int turn = 0;
  for (int i = 0; i < 8 && float(i) < oct; ++i, p = turn3(p)) {
    const vec3 d = noise3grad(p);
    sum += (turn == 0 ? d : turn == 1 ? d.zxy : d.yzx) * (sat(oct - float(i)) * .6);
    turn = (turn + 1) % 3;
  }
  return sum;
}
