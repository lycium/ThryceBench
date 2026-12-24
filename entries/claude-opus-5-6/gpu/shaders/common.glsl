#extension GL_EXT_scalar_block_layout : require
#extension GL_GOOGLE_include_directive : require
#include "../src/types.h"
layout(set = 0, binding = 0, scalar) readonly buffer FrameB { Frame f; };
layout(set = 0, binding = 1, scalar) readonly buffer PrimB { Prim prims[]; };
layout(set = 0, binding = 2, scalar) readonly buffer GroupB { Group groups[]; };
layout(set = 0, binding = 3, scalar) readonly buffer MatB { Material mats[]; };
float sat(float x) { return clamp(x, 0., 1.); }
vec3 unpackRgb(uint c) { return vec3(c & 2047u, c >> 11 & 2047u, c >> 22) * vec3(1. / 2047., 1. / 2047., 1. / 1023.); }
uint packRgb(vec3 c) { const uvec3 q = uvec3(clamp(c, 0., 1.) * vec3(2047., 2047., 1023.) + .5); return q.x | q.y << 11 | q.z << 22; }
