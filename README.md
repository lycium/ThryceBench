# ThryceBench

A minimal AI benchmark for building **Thryce** — a compact, real-time 1990s Bryce-inspired procedural scene editor and classic Whitted ray tracer with **16-bit RGB565 blue-noise error-diffusion dithering**, minimal dependencies, and `-O3 -march=native -ffast-math`.

- **Core target:** Pure **CPU** (portable C++20, multi-core + SIMD, zero Vulkan dependencies).
- **Optional target:** **GPU** (Vulkan 1.3 hardware ray tracing).

## Layout & 3-Stage Workflow

```text
prompt.md                          # Unified prompt (CPU core + [GPU: ...] deltas)
prepare.py                         # 1. Verify env (incl. ffmpeg x264), scaffold entry, emit CPU- or GPU-only prompt
post.py                            # 3. Build Release, bench 720p/4K, save PNG thumbnails + lossless 720p24 x264 video
entries/<model>/<cpu|gpu>/         # 2. Entry code + generated preview/ (thumb_*.png, preview_720p24.mp4, metrics.json)
```

```bash
# 1. Prepare environment & scaffold entry (writes resolved CPU-only or GPU-only PROMPT.md)
python3 prepare.py --target cpu --verify-compile --init <model>
python3 prepare.py --target gpu --verify-compile --init <model>

# Or print the single-target prompt directly
python3 prepare.py --prompt cpu
python3 prepare.py --prompt gpu

# 2. Run the AI inside entries/<model>/<cpu|gpu>/ with its resolved PROMPT.md

# 3. Build, benchmark, capture PNG thumbnails & lossless 720p24 x264 video
python3 post.py entries/<model>/cpu
python3 post.py entries/<model>/gpu
```

## Results

### CPU (Core)

| Entry | Date | Hardware | LOC / Files | Warnings | 720p (ms) | 4K UHD (ms) | Preview |
|---|---|---|---:|---:|---:|---:|---|
| *(pending)* | | | | | | | |

### GPU (Vulkan 1.3 Hardware RT)

| Entry | Date | Hardware | LOC / Files | Warnings / Val | 720p (ms) | 4K UHD (ms) | Preview |
|---|---|---|---:|---:|---:|---:|---|
| *(pending)* | | | | | | | |
