# Thryce

A compact, ultra-fast **C++20** real-time **1990s Bryce-inspired** procedural scene
editor and **pure-CPU Whitted ray tracer**. Deliberately retro: non-PBR,
non-Fresnel, no path tracing — just Perlin/Musgrave terrains and 3D textures,
dramatic skies, volumetric clouds, haze, rippled water, reflections and
refractions, CSG primitives, and every frame finished with clean **16-bit RGB565
error-diffusion dithering**.

## Build

Dependencies: CMake, ZLIB, GLFW3, system OpenGL, Dear ImGui pre-staged in `./imgui`.

```sh
cmake -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j
```

Built with `-O3 -march=native -ffast-math -Wall -Wextra`, warning-free.

## Headless CLI

```sh
# one frame of a showcase preset
./build/thryce --headless --preset 0 --width 640 --height 360 --out frame.png

# animated turntable sequence 0000.png, 0001.png, ...
./build/thryce --headless --preset 4 --width 640 --height 360 \
               --frames 120 --fps 24 --out ./anim
```

Steady-state median frame timing is printed after warm-up as:

```
RT: 58.4 ms | Dither: 1.1 ms
```

### Options

| flag | meaning |
|---|---|
| `--preset <0..7>` | showcase scene (see below) |
| `--width W --height H` | output resolution |
| `--out <path.png>` | single image, or directory when `--frames` is used |
| `--frames N --fps F` | render N-frame animated flythrough/turntable |
| `--ssaa <1..4>` | supersampling per axis |
| `--threads <T>` | worker threads (0 = all cores) |
| `--load f.thry` / `--save f.thry` | load/save scene files (bit-exact roundtrip) |
| `--fov <deg>` `--exposure <e>` | camera/exposure overrides |
| `--orbit-deg <deg>` | total camera sweep for animations |

`--headless` never creates a window or GL context.

### Presets

0 Dawn Valley · 1 Crystal Shrine · 2 CSG Monolith · 3 Alien Desert ·
4 Checker Sea Dream · 5 Frozen Peaks · 6 Cloud Kingdom · 7 Volcano Night

## Editor

Run without `--headless` (needs a display):

```sh
./build/thryce
```

* **Navigate**: WASD/QE fly, RMB-drag look, wheel dolly, LMB pick objects.
* **Objects**: add sphere/box/ground plane, multi-select, transform, drop onto
  terrain, and build CSG unions/subtractions/intersections from two selected
  objects.
* **Material**: colors, texture generator (solid/checker/marble/granite/wood/
  crystal/lattice/sparkle…), diffuse/ambient/specular/glow/bump/translucency,
  reflection/refraction with IOR.
* **Terrain**: seed, height, frequency, octaves, ridged blend, exponent, offset,
  domain warp, terracing, layered height/slope materials.
* **Sky & Atmosphere**: zenith/horizon/sun tints, sun position and glow, haze,
  ambient fill, volumetric clouds (coverage, altitude, thickness, density,
  drift).
* **Water**: level, tint, reflectivity, ripple amplitude/scale, flow, turbidity.
* **Render**: resolution scale, supersampling, exposure, thread count, PNG
  export; live RT/dither/fps stats.
* **Scene File**: save/load `.thry` text scenes (camera included).

## Rendering notes

* Classic Whitted recursion (depth 6) with an energy cutoff on deep bounces.
* Perlin noise + fbm/ridged-multifractal (Musgrave) for terrains, textures and
  cloud density; billowy procedural cloud ceilings lit by a cheap shadow march.
* Sky is baked into a 512×256 LUT (parallel, keyed on sky/camera/time) and the
  cloud slab composites in front of scene geometry.
* Terrain is a sphere-marched height field with octave-LOD driven by pixel
  footprint; water ripples drop high-frequency chop with distance.
* The whole 565 error-diffusion pass (Floyd–Steinberg/Sierra/Atkinson) runs in
  parallel over wide stripes with a wavefront schedule; the PNG writer re-expands
  the exact 565 levels.
