#!/usr/bin/env python3
"""Stage 3 (Post): build entry, benchmark 720p/4K, save PNG thumbnails & lossless 720p24 x264 video."""
from __future__ import annotations
import argparse, datetime, json, os, platform, re, shutil, subprocess, sys, tempfile, time
from pathlib import Path

SRC_EXTS = {".c",".cc",".cpp",".cxx",".h",".hh",".hpp",".hxx",".glsl",".comp",".vert",".frag",".hlsl",".slang"}
SKIP_DIRS = {"build","preview",".git","_deps","__pycache__"}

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

def encode_x264(fdir: Path, out: Path, fps: int) -> tuple[bool, str]:
    pngs = sorted(fdir.glob("*.png"))
    if not shutil.which("ffmpeg") or not pngs: return False, "ffmpeg or frames missing"
    enc = run(["ffmpeg", "-hide_banner", "-encoders"], timeout=15)[1]
    v = ["-c:v","libx264rgb","-crf","0","-preset","slow","-pix_fmt","rgb24"] if "libx264rgb" in enc else (["-c:v","libx264","-crf","0","-preset","slow","-pix_fmt","yuv444p"] if "libx264" in enc else [])
    if not v: return False, "ffmpeg lacks libx264"
    inp = ["-framerate", str(fps), "-i", str(fdir/"%04d.png")] if (fdir/"0000.png").exists() else ["-framerate", str(fps), "-pattern_type", "glob", "-i", str(fdir/"*.png")]
    rc, _, err, _ = run(["ffmpeg", "-y", "-hide_banner", "-loglevel", "error", *inp, *v, "-movflags", "+faststart", str(out)])
    if rc != 0 or not out.exists(): return False, err.strip() or f"rc={rc}"
    return True, f"{v[1]} crf=0 {v[7]} ({len(pngs)}f @ {fps}fps, {out.stat().st_size/(1024*1024):.2f} MB)"

def main() -> int:
    ap = argparse.ArgumentParser(description="Stage 3 (Post): build, benchmark 720p/4K, save PNG thumbnails & lossless 720p24 x264 video.")
    ap.add_argument("entry_dir", type=Path)
    ap.add_argument("--target", choices=("cpu", "gpu"))
    ap.add_argument("--bin", type=Path)
    ap.add_argument("--presets", default="0,1,2")
    ap.add_argument("--thumb-width", type=int, default=640)
    ap.add_argument("--thumb-height", type=int, default=360)
    ap.add_argument("--width", type=int, default=1280)
    ap.add_argument("--height", type=int, default=720)
    ap.add_argument("--fps", type=int, default=24)
    ap.add_argument("--duration", type=float, default=5.0)
    ap.add_argument("--skip-4k", action="store_true")
    ap.add_argument("--skip-video", action="store_true")
    a = ap.parse_args()

    d = a.entry_dir.resolve()
    if not (d / "CMakeLists.txt").exists(): sys.exit(f"No CMakeLists.txt in {d}")
    target = a.target or ("gpu" if d.name.lower() == "gpu" else "cpu")
    name = d.parent.name if d.name.lower() in ("cpu", "gpu") else d.name
    bdir, pdir = d / "build", d / "preview"; pdir.mkdir(parents=True, exist_ok=True)

    files, loc = count_src(d)
    gen = ["-G", "Ninja"] if shutil.which("ninja") else []
    rc, oc, ec, cfg_ms = run(["cmake", "-B", str(bdir), "-S", str(d), "-DCMAKE_BUILD_TYPE=Release", *gen], timeout=180)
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
                ok, det = encode_x264(fdir, mp4, a.fps)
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
