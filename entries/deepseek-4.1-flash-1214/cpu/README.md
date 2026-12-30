# Thryce

A compact, ultra-fast **C++20** real-time **1990s Bryce-inspired** procedural scene
editor and **pure-CPU Whitted ray tracer**. Deliberately retro: non-PBR,
non-Fresnel, no path tracing — just Perlin/Musgrave terrains and 3D textures,
dramatic skies, billowy procedural clouds, distance haze, rippled water with
reflections and refractions, CSG primitives, and every frame finished with clean
**16-bit RGB565 error-diffusion dithering**.

## Build

Dependencies: CMake, ZLIB, GLFW3, system OpenGL, Dear ImGui pre-staged in `./imgui`.

```sh
cmake -B build -S . -DCMAKE_BUILD_TYPE=Release
cmake --build build -j
```

Compiled with `-O3 -march=native -ffast-math -Wall -Wextra -Wpedantic`, warning-free.

## Headless CLI

```sh
# one frame of a showcase preset
./build/thryce --headless --preset 0 --width 1280 --height 720 --out frame.png

# animated flythrough/turntable sequence 0000.png, 0001.png, ...
./build/thryce --headless --preset 0 --width 1280 --height 720 \
               --frames 120 --fps 24 --out ./anim
```

Steady-state median frame timing is printed after warm-up as:

```
RT: 37.265 ms | Dither: 2.468 ms
```

### Options

| flag | meaning |
|---|---|
| `--preset <0..7>` | showcase scene (see below) |
| `--width W --height H` | output resolution |
| `--out <path.png>` | single image, or directory when `--frames` is used |
| `--frames N --fps F` | render N-frame animated flythrough/turntable (`0000.png..`) |
| `--orbit-deg <deg>` | total camera orbit sweep for animations (default 24) |
| `--ssaa <1..4>` | supersampling per axis |
| `--threads <T>` | worker threads (0 = all cores) |
| `--time <s>` | animation time for clouds/water on a single frame |
| `--load f.thry` / `--save-scene f.thry` | load a scene / save preset & exit |
| `--res-scale <s>` | interactive viewport resolution scale |

`--headless` never creates a window or an OpenGL context. Single frames are
rendered with two warm-up passes first, then the median of three timed frames.

### Presets

0 Dawn Valley · 1 Crystal Shrine · 2 CSG Monolith · 3 Alien Desert ·
4 Checker Sea Dream · 5 Frozen Peaks · 6 Cloud Kingdom · 7 Volcano Night

## Editor

Run without `--headless` (needs a display):

```sh
./build/thryce
```

* **Navigate**: WASD fly, Q/E down/up, Shift fast, RMB-drag look, wheel dolly,
  LMB click picks the primitive under the cursor.
* **Objects**: add sphere/box/cylinder/cone, delete, select from the list or by
  clicking, transform position/rotation/scale, drop onto terrain, and pick a CSG
  group operation (union / subtract / intersect) for each object's group.
* **Material**: two colors, procedural 3D texture generator (solid, checker,
  marble, granite, wood, clouds, crystal, lattice, sparkle, stripes, lava),
  scale, diffuse/ambient/specular/shininess, reflect/refract/IOR, glow, bump and
  translucency.
* **Terrain**: seed, size, height, frequency, octaves, lacunarity, gain, offset,
  ridged blend, warp, terracing, island falloff, lake basin carving, palette
  colors and shore/snow/rock-slope thresholds.
* **Sky & Clouds**: zenith/horizon/sun colors, sun position/size/glow, haze,
  ambient, procedural cloud cover/scale/density/thickness/speed/lit/shade, stars.
* **Water**: level, color, reflectivity, ripple amplitude/scale/speed,
  turbidity, specular and glow (lava).
* **Camera & Render**: camera pos/target/FOV, exposure, supersampling, bounce
  depth, resolution scale, live stats (RT / Dither / fps).
* **Scene file**: save/load `.thry` text scenes (bit-exact roundtrip).
* **Animation**: animate clouds and ripples in real time.

## Rendering notes

* Classic Whitted recursion (default depth 5) with fixed, non-Fresnel
  reflection/refraction coefficients and an energy cutoff on deep bounces.
* Terrain is a 1024×1024 Perlin/Musgrave (fbm + ridged multifractal) heightfield
  with domain warp, terraces, island falloff and lake carving. Rays travel a
  hierarchical max-mip quadtree and finish on analytical bilinear patches;
  normals come from smooth central differences.
* Procedural 3D clouds are evaluated per sky ray with domain-warped 3D fbm and
  a directional sun-side density sample for billowy shading, drifting with time.
  The sky gradient is C1-continuous across the horizon; stars are hashed cells.
* Water combines recursive mirror reflections (distance-attenuated ripple
  normals), refracted turbid-depth color, and a shadowed specular sun glint.
* CSG groups (union/subtract/intersect) are solved exactly from convex
  primitive interval events, with bounding-sphere rejection and analytic
  normals; materials come from the primitive owning the surface.
* Haze, terrain shadows and object shadows use a shared occlusion query against
  the terrain quadtree and CSG bounds.
* The image is rendered in parallel tiles, then quantized by a **parallel
  Floyd–Steinberg RGB565 error-diffusion pass**: the frame is split into
  horizontal bands streaming two rows of error state, with a second refinement
  pass handing the neighbour's boundary error across seams.
* Rendering parallelizes across persistent worker threads with dynamic tile
  scheduling, atomic work stealing and no per-frame allocations for the hot
  path. PNG output uses zlib with per-row adaptive filtering.
