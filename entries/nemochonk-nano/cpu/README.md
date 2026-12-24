# Thryce

Thryce is a compact C++20 procedural scene editor and classic Whitted CPU ray tracer with a deliberately mid-1990s look. It uses Perlin/Musgrave noise, procedural 3D materials, CSG primitives, rippling water, clouds, haze, reflections, and refractions. Every rendered frame is quantized to RGB565 with parallel error-diffusion dithering before it is presented or written as PNG.

## Build

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j
```

The build uses the pre-staged Dear ImGui sources in `imgui`, GLFW, OpenGL, ZLIB, and the system C++20 toolchain. Release builds use `-O3 -march=native -ffast-math`.

## Editor

Run `./build/thryce` with a desktop OpenGL 3.3 context. Drag the viewport to orbit, use the mouse wheel to zoom, and use WASD/QE to move the camera (Shift moves faster). The inspector exposes object transforms, primitive types, CSG parenting/operations, materials, terrain, water, and sky controls. Eight showcase presets and binary scene save/load are available in the Scene panel.

## Headless rendering

```sh
./build/thryce --headless --preset 0 --width 640 --height 360 --out alpine.png
./build/thryce --headless --preset 2 --width 640 --height 360 --frames 120 --fps 30 --out frames
```

Presets are numbered 0 through 7. Animation output is named `0000.png`, `0001.png`, and so on. `--samples 4` enables 2x2 supersampling. Optional `--load scene.bin` and `--save scene.bin` flags round-trip the scene format. Headless rendering does not initialize GLFW, create a window, or create an OpenGL context.

After warm-up, each headless run prints steady-state median timings:

```text
RT: 12.345 ms | Dither: 0.678 ms
```
