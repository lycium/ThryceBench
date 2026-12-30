# ThryceBench

A minimal AI benchmark for building **Thryce** — a compact, real-time 1990s Bryce-inspired procedural scene editor and classic Whitted ray tracer with **16-bit RGB565 error-diffusion dithering**, minimal dependencies, and `-O3 -march=native -ffast-math`.

- **Core target:** Pure **CPU** (portable C++20, multi-core + SIMD, zero Vulkan dependencies).
- **Optional target:** **GPU** (Vulkan 1.3 hardware ray tracing).

## Layout & 3-Stage Workflow

```text
prompt.md                          # Unified prompt (CPU core + [GPU: ...] deltas)
prepare.py                         # 1. Pre: verify env, scaffold entry (+ ./imgui), launch isolated sandbox (--shell / --run)
post.py                            # 3. Post: build Release, bench 720p/4K, save 8 PNGs + <50MB x264rgb MP4 (ignores ./imgui)
entries/<model>/<cpu|gpu>/         # 2. Entry code + preview/ (thumb_0..7.png, preview_720p24.mp4, metrics.json)
```

```bash
# 1. Pre: verify environment, scaffold entries/<model>/<cpu|gpu>/ (+ ./imgui), and enter isolated sandbox
python3 prepare.py --target cpu --verify-compile --init <model> --shell
python3 prepare.py --target gpu --verify-compile --init <model> --shell
# (Or launch an agent directly inside the sandbox: --run claude / --run agy / --run codex)

# 2. Main: run the AI inside the isolated sandbox (no host ~/dev, ThryceBench, or other entries are visible)

# 3. Post: build Release, bench 720p/4K, capture 8 PNGs & <50MB x264rgb MP4 (./imgui excluded from LOC/Files)
python3 post.py entries/<model>/cpu
python3 post.py entries/<model>/gpu
```

## Results

### CPU (Core)

| Entry | Date | Hardware | LOC / Files | Warnings | 720p (ms) | 4K UHD (ms) | Preview |
|---|---|---|---:|---:|---:|---:|---|
| `claude-opus-5-6` | 2026-12-24 | AMD RYZEN AI MAX+ 395 w/ Radeon 8060S (32T) | 2375 / 16 | 0 | 22.41 | 144.78 | ![](entries/claude-opus-5-6/cpu/preview/thumb_0.png) [thumb 0](entries/claude-opus-5-6/cpu/preview/thumb_0.png) · [thumb 1](entries/claude-opus-5-6/cpu/preview/thumb_1.png) · [thumb 2](entries/claude-opus-5-6/cpu/preview/thumb_2.png) · [thumb 3](entries/claude-opus-5-6/cpu/preview/thumb_3.png) · [thumb 4](entries/claude-opus-5-6/cpu/preview/thumb_4.png) · [thumb 5](entries/claude-opus-5-6/cpu/preview/thumb_5.png) · [thumb 6](entries/claude-opus-5-6/cpu/preview/thumb_6.png) · [thumb 7](entries/claude-opus-5-6/cpu/preview/thumb_7.png) · [720p24 x264](entries/claude-opus-5-6/cpu/preview/preview_720p24.mp4) |
| `gemini-helium-xhigh` | 2026-12-24 | AMD RYZEN AI MAX+ 395 w/ Radeon 8060S (32T) | 5952 / 16 | 0 | 37.73 | 267.03 | ![](entries/gemini-helium-xhigh/cpu/preview/thumb_0.png) [thumb 0](entries/gemini-helium-xhigh/cpu/preview/thumb_0.png) · [thumb 1](entries/gemini-helium-xhigh/cpu/preview/thumb_1.png) · [thumb 2](entries/gemini-helium-xhigh/cpu/preview/thumb_2.png) · [thumb 3](entries/gemini-helium-xhigh/cpu/preview/thumb_3.png) · [thumb 4](entries/gemini-helium-xhigh/cpu/preview/thumb_4.png) · [thumb 5](entries/gemini-helium-xhigh/cpu/preview/thumb_5.png) · [thumb 6](entries/gemini-helium-xhigh/cpu/preview/thumb_6.png) · [thumb 7](entries/gemini-helium-xhigh/cpu/preview/thumb_7.png) · [720p24 x264](entries/gemini-helium-xhigh/cpu/preview/preview_720p24.mp4) |
| `deepseek-4.1-flash-1214` | 2026-12-30 | AMD RYZEN AI MAX+ 395 w/ Radeon 8060S (32T) | 3588 / 15 | 0 | 37.91 | 302.86 | ![](entries/deepseek-4.1-flash-1214/cpu/preview/thumb_0.png) [thumb 0](entries/deepseek-4.1-flash-1214/cpu/preview/thumb_0.png) · [thumb 1](entries/deepseek-4.1-flash-1214/cpu/preview/thumb_1.png) · [thumb 2](entries/deepseek-4.1-flash-1214/cpu/preview/thumb_2.png) · [thumb 3](entries/deepseek-4.1-flash-1214/cpu/preview/thumb_3.png) · [thumb 4](entries/deepseek-4.1-flash-1214/cpu/preview/thumb_4.png) · [thumb 5](entries/deepseek-4.1-flash-1214/cpu/preview/thumb_5.png) · [thumb 6](entries/deepseek-4.1-flash-1214/cpu/preview/thumb_6.png) · [thumb 7](entries/deepseek-4.1-flash-1214/cpu/preview/thumb_7.png) · [720p24 x264](entries/deepseek-4.1-flash-1214/cpu/preview/preview_720p24.mp4) |
| `nemochonk-nano` | 2026-12-24 | 13th Gen Intel(R) Core(TM) i7-13700KF (24T) | 2661 / 10 | 0 | 117.82 | 1056.19 | ![](entries/nemochonk-nano/cpu/preview/thumb_0.png) [thumb 0](entries/nemochonk-nano/cpu/preview/thumb_0.png) · [thumb 1](entries/nemochonk-nano/cpu/preview/thumb_1.png) · [thumb 2](entries/nemochonk-nano/cpu/preview/thumb_2.png) · [thumb 3](entries/nemochonk-nano/cpu/preview/thumb_3.png) · [thumb 4](entries/nemochonk-nano/cpu/preview/thumb_4.png) · [thumb 5](entries/nemochonk-nano/cpu/preview/thumb_5.png) · [thumb 6](entries/nemochonk-nano/cpu/preview/thumb_6.png) · [thumb 7](entries/nemochonk-nano/cpu/preview/thumb_7.png) · [720p24 x264](entries/nemochonk-nano/cpu/preview/preview_720p24.mp4) |
| `deepseek-4.1-flash-1214-q2` | 2026-12-27 | 13th Gen Intel(R) Core(TM) i7-13700KF (24T) | 4729 / 12 | 0 | 189.11 | 1645.90 | ![](entries/deepseek-4.1-flash-1214-q2/cpu/preview/thumb_0.png) [thumb 0](entries/deepseek-4.1-flash-1214-q2/cpu/preview/thumb_0.png) · [thumb 1](entries/deepseek-4.1-flash-1214-q2/cpu/preview/thumb_1.png) · [thumb 2](entries/deepseek-4.1-flash-1214-q2/cpu/preview/thumb_2.png) · [thumb 3](entries/deepseek-4.1-flash-1214-q2/cpu/preview/thumb_3.png) · [thumb 4](entries/deepseek-4.1-flash-1214-q2/cpu/preview/thumb_4.png) · [thumb 5](entries/deepseek-4.1-flash-1214-q2/cpu/preview/thumb_5.png) · [thumb 6](entries/deepseek-4.1-flash-1214-q2/cpu/preview/thumb_6.png) · [thumb 7](entries/deepseek-4.1-flash-1214-q2/cpu/preview/thumb_7.png) · [720p24 x264](entries/deepseek-4.1-flash-1214-q2/cpu/preview/preview_720p24.mp4) |
| `qwen-3.8-flash-next` | 2026-12-30 | 13th Gen Intel(R) Core(TM) i7-13700KF (24T) | 3053 / 14 | 0 | 474.87 | 3881.23 | ![](entries/qwen-3.8-flash-next/cpu/preview/thumb_0.png) [thumb 0](entries/qwen-3.8-flash-next/cpu/preview/thumb_0.png) · [thumb 1](entries/qwen-3.8-flash-next/cpu/preview/thumb_1.png) · [thumb 2](entries/qwen-3.8-flash-next/cpu/preview/thumb_2.png) · [thumb 3](entries/qwen-3.8-flash-next/cpu/preview/thumb_3.png) · [thumb 4](entries/qwen-3.8-flash-next/cpu/preview/thumb_4.png) · [thumb 5](entries/qwen-3.8-flash-next/cpu/preview/thumb_5.png) · [thumb 6](entries/qwen-3.8-flash-next/cpu/preview/thumb_6.png) · [thumb 7](entries/qwen-3.8-flash-next/cpu/preview/thumb_7.png) · [720p24 x264](entries/qwen-3.8-flash-next/cpu/preview/preview_720p24.mp4) |
| `muse-glimmer-1.5` | 2026-12-24 | 13th Gen Intel(R) Core(TM) i7-13700KF (24T) | 1408 / 15 | 0 | 669.12 | 5489.23 | ![](entries/muse-glimmer-1.5/cpu/preview/thumb_0.png) [thumb 0](entries/muse-glimmer-1.5/cpu/preview/thumb_0.png) · [thumb 1](entries/muse-glimmer-1.5/cpu/preview/thumb_1.png) · [thumb 2](entries/muse-glimmer-1.5/cpu/preview/thumb_2.png) · [thumb 3](entries/muse-glimmer-1.5/cpu/preview/thumb_3.png) · [thumb 4](entries/muse-glimmer-1.5/cpu/preview/thumb_4.png) · [thumb 5](entries/muse-glimmer-1.5/cpu/preview/thumb_5.png) · [thumb 6](entries/muse-glimmer-1.5/cpu/preview/thumb_6.png) · [thumb 7](entries/muse-glimmer-1.5/cpu/preview/thumb_7.png) · [720p24 x264](entries/muse-glimmer-1.5/cpu/preview/preview_720p24.mp4) |

### GPU (Vulkan 1.3 Hardware RT)

| Entry | Date | Hardware | LOC / Files | Warnings / Val | 720p (ms) | 4K UHD (ms) | Preview |
|---|---|---|---:|---:|---:|---:|---|
| `claude-opus-5-6` | 2026-12-24 | AMD Radeon 8060S Graphics (RADV STRIX_HALO) | 2421 / 18 | 0 / 0 | 9.99 | 60.77 | ![](entries/claude-opus-5-6/gpu/preview/thumb_0.png) [thumb 0](entries/claude-opus-5-6/gpu/preview/thumb_0.png) · [thumb 1](entries/claude-opus-5-6/gpu/preview/thumb_1.png) · [thumb 2](entries/claude-opus-5-6/gpu/preview/thumb_2.png) · [thumb 3](entries/claude-opus-5-6/gpu/preview/thumb_3.png) · [thumb 4](entries/claude-opus-5-6/gpu/preview/thumb_4.png) · [thumb 5](entries/claude-opus-5-6/gpu/preview/thumb_5.png) · [thumb 6](entries/claude-opus-5-6/gpu/preview/thumb_6.png) · [thumb 7](entries/claude-opus-5-6/gpu/preview/thumb_7.png) · [720p24 x264](entries/claude-opus-5-6/gpu/preview/preview_720p24.mp4) |
