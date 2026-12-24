// Scene parameter blocks. Included by both C++ and GLSL (scalar layout), so: plain members only.
#ifndef THRYCE_TYPES
#define THRYCE_TYPES

struct Sky {
  float sunAz, sunEl, sunSize, glow;
  vec3 sunColor;     float ambient;
  vec3 zenith;       float gradient;
  vec3 horizon;      float haze;
  vec3 hazeColor;    float hazeHeight;
  vec3 ambientColor; float stars;
  vec3 cloudLit;     float cover;
  vec3 cloudDark;    float cloudScale;
  float cloudHeight, cloudSoft, cloudDetail, cloudShadow;
  float cirrus, cirrusScale, wind, rainbow;
};

struct Terrain {
  int enabled, type, seed, octaves;
  float size, freq, height, base;
  float gain, lacunarity, offset, warp;
  float terrace, terraces, sharp, edge;
  vec3 sand;  float sandLine;
  vec3 grass; float grassLine;
  vec3 rock;  float strata;
  vec3 rock2; float slope;
  vec3 snow;  float snowLine;
  float bump, grain;
  float basin, basinX, basinZ;
};

struct Water {
  int enabled;
  float level, density, reflect_;
  vec3 color; float clarity;
  float ripple, rippleScale, ior, specular;
};

struct Material {
  vec3 a; int pattern;
  vec3 b; float scale;
  vec3 c; float turb;
  float contrast, bump, ambient, diffuse;
  float specular, shininess, reflect_, transmit;
  float ior, metal; int octaves;
};

struct Prim {              // world -> unit-object space rows, plus ids
  vec4 r0, r1, r2;
  int type, op, mat, object;
};

struct Group { vec3 lo; int first; vec3 hi; int count; };  // one CSG solid

struct Frame {
  Sky sky; Terrain ter; Water wat;
  vec3 sun;    float time;
  vec3 eye;    float pixel;         // pixel: world footprint per unit distance
  vec3 right;  float jx;
  vec3 up;     float jy;
  vec3 fwd;    float groundLevel;
  int width, height, groups, groundMat;  // groundMat: -2 none, -1 terrain shading, else material
  int depth, sample_, aa, grid;
};

#endif
