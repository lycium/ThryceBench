# Thryce

Compact, ultra-fast C++20 real-time 1990s Bryce-inspired procedural scene editor
and pure CPU Whitted ray tracer. Non-PBR, non-Fresnel, non-path-traced:
Perlin/Musgrave terrains & 3D textures, dramatic skies/clouds/haze, rippled
water, reflections/refractions, CSG primitives — every frame finished with
parallel 16-bit RGB565 Floyd–Steinberg error-diffusion dithering.

## Build

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j$(nproc)   # -O3 -march=native -ffast-math, zero warnings
```

## Headless CLI

```sh
./build/thryce --headless --preset 0 --width 640 --height 360 --out out.png
./build/thryce --headless --preset 3 --width 640 --height 360 --out frames/ --frames 48 --fps 24
# prints: RT: <ms> ms | Dither: <ms> ms   (median after warm-up)
```

Presets 0–7: Canyon Sunset, Crystal Lake, Alien Dunes, Crystal Forest,
Volcano Dusk, Arctic Mirage, Neon Monoliths (CSG), Temple of the Sun.
Optional: `--ssaa <1..4>`.

## Editor

Run `./build/thryce` (GLFW + Dear ImGui + OpenGL 2 only for presentation/UI).
WASD move, drag to look, wheel to dolly. Panels edit presets, camera,
terrain, sky, objects (incl. CSG union/intersect/subtract), materials, and
save/load scenes (`.thryce` text format).
