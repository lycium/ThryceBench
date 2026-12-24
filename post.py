#!/usr/bin/env python3
"""Stage 3 (Post): build entry, benchmark 720p/4K, save 8 PNG thumbnails & <50MB x264rgb video."""
from __future__ import annotations
import argparse, datetime, json, math, os, platform, re, shutil, subprocess, sys, tempfile, time
from pathlib import Path
from prepare import stage_imgui

SRC_EXTS = {".c",".cc",".cpp",".cxx",".h",".hh",".hpp",".hxx",".glsl",".comp",".vert",".frag",".hlsl",".slang"}
SKIP_DIRS = {"build","preview","imgui",".git","_deps","__pycache__"}

def run(cmd: list[str], cwd: Path | None = None, timeout: int = 300) -> tuple[int, str, str, float]:
    t0 = time.perf_counter()
    p = subprocess.run(cmd, cwd=str(cwd) if cwd else None, stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True, timeout=timeout)
    return p.returncode, p.stdout, p.stderr, (time.perf_counter() - t0) * 1000.0

def count_src(d: Path) -> tuple[int, int]:
    f = l = 0
    for r, dirs, names in os.walk(d):
        dirs[:] = [x for x in dirs if x not in SKIP_DIRS]
        for n in names:
            p = Path(r) / n
            if n == "CMakeLists.txt" or p.suffix.lower() in SRC_EXTS:
                f += 1; l += sum(1 for _ in p.open("rb"))
    return f, l

def hw_name(target: str) -> str:
    if target == "gpu" and shutil.which("vulkaninfo"):
        rc, o, _, _ = run(["vulkaninfo", "--summary"], timeout=20)
        if rc == 0 and (m := re.search(r"deviceName\s*=\s*(.+)", o)): return m.group(1).strip()
    cpu = platform.processor() or (m.group(1).strip() if Path("/proc/cpuinfo").exists() and (m := re.search(r"model name\s*:\s*(.+)", Path("/proc/cpuinfo").read_text(errors="ignore"))) else platform.machine())
    return f"{cpu} ({os.cpu_count() or 1}T)"

def find_exe(bdir: Path) -> Path | None:
    cs = [p for p in bdir.rglob("*") if p.is_file() and os.access(p, os.X_OK) and not any(x in ("CMakeFiles","_deps","shaders") for x in p.parts) and p.suffix not in (".so",".a",".dylib",".spv",".sh",".py")]
    cs.sort(key=lambda p: (0 if "thryce" in p.name.lower() else 1, len(p.parts), len(p.name)))
    return cs[0] if cs else None

def parse_ms(txt: str) -> float | None:
    rt, dt = re.search(r"\bRT\s*[:=]\s*([0-9.]+)\s*ms", txt, re.I), re.search(r"\bDither\s*[:=]\s*([0-9.]+)\s*ms", txt, re.I)
    if rt and dt: return round(float(rt.group(1)) + float(dt.group(1)), 2)
    m = re.search(r"(?:total|frame|render)\s*[:=]?\s*([0-9.]+)\s*ms", txt, re.I)
    if m: return round(float(m.group(1)), 2)
    ms = re.findall(r"([0-9]+(?:\.[0-9]+)?)\s*ms", txt)
    return round(float(ms[-1]), 2) if ms else None

def encode_x264(fdir: Path, out: Path, fps: int, max_mb: float = 50.0, preset: str = "veryslow") -> tuple[bool, str]:
    pngs = sorted(fdir.glob("*.png"))
    if not shutil.which("ffmpeg") or not pngs: return False, "ffmpeg or frames missing"
    enc = run(["ffmpeg", "-hide_banner", "-encoders"], timeout=15)[1]
    codec, pix = ("libx264rgb", "rgb24") if "libx264rgb" in enc else (("libx264", "yuv444p") if "libx264" in enc else ("", ""))
    if not codec: return False, "ffmpeg lacks libx264"
    inp = ["-framerate", str(fps), "-i", str(fdir/"%04d.png")] if (fdir/"0000.png").exists() else ["-framerate", str(fps), "-pattern_type", "glob", "-i", str(fdir/"*.png")]
    max_bytes = int(max_mb * 1_000_000)

    def enc_at(crf: float, tag: str) -> tuple[bool, Path, int, float | None, str]:
        dst = fdir / f"_enc_{tag}.mp4"
        cs = "0" if crf == 0 else f"{crf:.2f}".rstrip("0").rstrip(".")
        cmd = ["ffmpeg", "-y", "-hide_banner", "-loglevel", "info", *inp, "-c:v", codec, "-crf", cs, "-preset", preset,
               "-pix_fmt", pix, *(["-x264-params", "psnr=1"] if crf > 0 else []), "-movflags", "+faststart", str(dst)]
        rc, _, err, _ = run(cmd, cwd=fdir, timeout=600)
        if rc != 0 or not dst.exists(): return False, dst, 0, None, (err.strip().splitlines() or [f"rc={rc}"])[-1]
        pm = re.search(r"PSNR Mean .*? Global:([0-9.]+)", err)
        return True, dst, dst.stat().st_size, (float(pm.group(1)) if pm else None), ""

    ok, c0, sz0, _, err = enc_at(0.0, "0")
    if not ok: return False, err
    if sz0 < max_bytes:
        shutil.move(str(c0), str(out))
        return True, f"{codec} crf=0 lossless preset={preset} {pix} ({len(pngs)}f @ {fps}fps, {sz0/1e6:.2f} MB / {sz0/(1024*1024):.2f} MiB)"
    c0.unlink(missing_ok=True)

    lo_crf, lo_sz, aim = 0.0, sz0, 0.99 * max_bytes
    hi_crf = hi_sz = best_psnr = None
    best_p: Path | None = None
    crf = round(min(40.0, max(1.0, 8.5 * math.log2(sz0 / aim))), 2)

    for i in range(7):
        ok, cand, sz, psnr, err = enc_at(crf, str(i + 1))
        if not ok: return False, err
        if sz < max_bytes:
            if hi_crf is None or sz > hi_sz:
                if best_p: best_p.unlink(missing_ok=True)
                hi_crf, hi_sz, best_p, best_psnr = crf, sz, cand, psnr
            else: cand.unlink(missing_ok=True)
            if sz >= 0.98 * max_bytes or (hi_crf - lo_crf) <= 0.06: break
        else:
            cand.unlink(missing_ok=True); lo_crf, lo_sz = crf, sz
        if hi_crf is None:
            r = math.log2(max(1.02, sz0 / lo_sz))
            crf = min(51.0, max(lo_crf + 1.0, round(lo_crf * math.log2(sz0 / aim) / r, 2) if r > 0.05 else lo_crf + 4.0))
        else:
            t = min(0.85, max(0.15, math.log(lo_sz / aim) / max(1e-6, math.log(lo_sz / max(1, hi_sz)))))
            nxt = round(lo_crf + t * (hi_crf - lo_crf), 2)
            crf = nxt if lo_crf < nxt < hi_crf else round(0.5 * (lo_crf + hi_crf), 2)
            if crf in (lo_crf, hi_crf): break

    if best_p is None:
        ok, best_p, hi_sz, best_psnr, err = enc_at(min(51.0, lo_crf + 8.0), "fb")
        hi_crf = min(51.0, lo_crf + 8.0)
        if not ok or hi_sz >= max_bytes: return False, err or f"exceeded {max_mb} MB"

    shutil.move(str(best_p), str(out))
    ps = f", PSNR {best_psnr:.2f} dB" if best_psnr else ""
    return True, f"{codec} crf={hi_crf:g} preset={preset} {pix} ({len(pngs)}f @ {fps}fps, {hi_sz/1e6:.2f} MB / {hi_sz/(1024*1024):.2f} MiB{ps})"

def main() -> int:
    ap = argparse.ArgumentParser(description="Stage 3 (Post): build, benchmark 720p/4K, save 8 PNG thumbs & <50MB x264rgb video.")
    ap.add_argument("entry_dir", type=Path)
    ap.add_argument("--target", choices=("cpu", "gpu"))
    ap.add_argument("--bin", type=Path)
    ap.add_argument("--presets", default="0,1,2,3,4,5,6,7")
    ap.add_argument("--thumb-width", type=int, default=640)
    ap.add_argument("--thumb-height", type=int, default=360)
    ap.add_argument("--width", type=int, default=1280)
    ap.add_argument("--height", type=int, default=720)
    ap.add_argument("--fps", type=int, default=24)
    ap.add_argument("--duration", type=float, default=5.0)
    ap.add_argument("--max-video-mb", type=float, default=50.0)
    ap.add_argument("--video-preset", default="veryslow")
    ap.add_argument("--skip-4k", action="store_true")
    ap.add_argument("--skip-video", action="store_true")
    a = ap.parse_args()

    d = a.entry_dir.resolve()
    cm = d / "CMakeLists.txt"
    if not cm.exists(): sys.exit(f"No CMakeLists.txt in {d}")
    shutil.rmtree(d / ".git", ignore_errors=True)
    if "FetchContent" not in cm.read_text(errors="ignore") and not (d / "imgui" / "imgui.h").exists():
        stage_imgui(d)
    target = a.target or ("gpu" if d.name.lower() == "gpu" else "cpu")
    name = d.parent.name if d.name.lower() in ("cpu", "gpu") else d.name
    bdir, pdir = d / "build", d / "preview"; pdir.mkdir(parents=True, exist_ok=True)

    files, loc = count_src(d)
    gen = ["-G", "Ninja"] if shutil.which("ninja") else []
    rc, oc, ec, _ = run(["cmake", "-B", str(bdir), "-S", str(d), "-DCMAKE_BUILD_TYPE=Release", *gen], timeout=180)
    if rc != 0: sys.exit(f"CMake configure failed:\n{oc}\n{ec}")
    rc, ob, eb, bld_ms = run(["cmake", "--build", str(bdir), "-j", str(os.cpu_count() or 4)], timeout=600)
    if rc != 0: sys.exit(f"Build failed:\n{ob}\n{eb}")
    warns = len(re.findall(r"(?:^|\s)warning:", ob + "\n" + eb, re.M))
    exe = a.bin.resolve() if a.bin else find_exe(bdir)
    if not exe or not exe.exists(): sys.exit(f"Executable not found in {bdir}")

    _, ho, he, _ = run([str(exe), "--help"], d, 15)
    use_val = target == "gpu" and "--validation" in (ho + he)
    val_errs = 0
    def render(args: list[str], timeout: int = 300) -> tuple[int, str, float]:
        nonlocal val_errs
        rc_r, o, e, ms = run([str(exe), "--headless", *(["--validation"] if use_val else []), *args], d, timeout)
        txt = o + "\n" + e; val_errs += len(re.findall(r"\[Vulkan\]|VUID-|Validation Error", txt))
        return rc_r, txt, ms

    print(f"[post] {name} ({target.upper()}) | {loc} LOC / {files} files | build {bld_ms/1000:.2f}s | warnings={warns}")
    thumbs: dict[str, dict] = {}
    for pid in [x.strip() for x in a.presets.split(",") if x.strip()]:
        out = pdir / f"thumb_{pid}.png"
        rc_r, _, _ = render(["--preset", pid, "--width", str(a.thumb_width), "--height", str(a.thumb_height), "--out", str(out)])
        if rc_r == 0 and out.exists():
            kb = round(out.stat().st_size / 1024.0, 1)
            thumbs[pid] = {"path": str(out.relative_to(d)), "size_kb": kb}
            print(f"[post] thumb_{pid}.png ({a.thumb_width}x{a.thumb_height}, {kb} KB)")

    ms720 = ms4k = None
    with tempfile.TemporaryDirectory(prefix="thryce_bench_") as td:
        t7 = Path(td) / "b720.png"
        rc_r, lg, w = render(["--preset", "0", "--width", str(a.width), "--height", str(a.height), "--out", str(t7)])
        if rc_r == 0 and t7.exists(): ms720 = parse_ms(lg) or round(w, 1); print(f"[post] bench {a.width}x{a.height}: {ms720} ms")
        if not a.skip_4k:
            t4 = Path(td) / "b4k.png"
            rc_r, lg, w = render(["--preset", "0", "--width", "3840", "--height", "2160", "--out", str(t4)], 600)
            if rc_r == 0 and t4.exists(): ms4k = parse_ms(lg) or round(w, 1); print(f"[post] bench 3840x2160: {ms4k} ms")

    vid: dict = {"created": False, "detail": "skipped"}
    if not a.skip_video:
        nf, mp4 = max(1, int(round(a.duration * a.fps))), pdir / f"preview_{a.height}p{a.fps}.mp4"
        with tempfile.TemporaryDirectory(prefix="thryce_vid_") as td:
            fdir = Path(td)
            rc_v, _, wv = render(["--preset", "0", "--width", str(a.width), "--height", str(a.height), "--frames", str(nf), "--fps", str(a.fps), "--out", str(fdir)], 600)
            if rc_v == 0 and any(fdir.glob("*.png")):
                ok, det = encode_x264(fdir, mp4, a.fps, a.max_video_mb, a.video_preset)
                vid = {"created": ok, "path": str(mp4.relative_to(d)) if ok else None, "frames": nf, "fps": a.fps, "render_s": round(wv/1000, 2), "detail": det}
            else: vid = {"created": False, "detail": f"--frames failed (rc={rc_v})"}
            print(f"[post] video: {vid['detail']}")

    hw, today = hw_name(target), datetime.date.today().isoformat()
    metrics = {"entry": name, "target": target, "date": today, "hardware": hw, "loc": loc, "files": files,
               "warnings": warns, "validation_errors": val_errs if use_val else None, "bench_720p_ms": ms720,
               "bench_4k_ms": ms4k, "thumbnails": thumbs, "video": vid}
    (pdir / "metrics.json").write_text(json.dumps(metrics, indent=2) + "\n", encoding="utf-8")

    wcol = f"{warns} / {val_errs}" if target == "gpu" else f"{warns}"
    links = [f"[thumb {k}](entries/{name}/{target}/{v['path']})" for k, v in thumbs.items()]
    if vid.get("created"): links.append(f"[720p24 x264](entries/{name}/{target}/{vid['path']})")
    img = f"![](entries/{name}/{target}/{thumbs['0']['path']}) " if "0" in thumbs else ""
    print(f"\n| `{name}` | {today} | {hw} | {loc} / {files} | {wcol} | {ms720 or '-'} | {ms4k or '-'} | {img}{' · '.join(links)} |")
    return 0

if __name__ == "__main__":
    raise SystemExit(main())
