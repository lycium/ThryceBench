#!/usr/bin/env python3
"""Stage 1 (Prepare): verify env, scaffold entries/<name>/<cpu|gpu>/ (+ Dear ImGui), and launch isolated sandbox."""
from __future__ import annotations
import argparse, io, json, os, platform, re, shutil, subprocess, sys, tarfile, tempfile, urllib.request
from pathlib import Path

ROOT = Path(__file__).resolve().parent
IMGUI_URL = "https://github.com/ocornut/imgui/archive/refs/tags/v1.91.9.tar.gz"
IMGUI_ROOT = ("imconfig.h","imgui.h","imgui_internal.h","imstb_rectpack.h","imstb_textedit.h","imstb_truetype.h",
              "imgui.cpp","imgui_demo.cpp","imgui_draw.cpp","imgui_tables.cpp","imgui_widgets.cpp","LICENSE.txt")
IMGUI_BACKENDS = ("imgui_impl_glfw.","imgui_impl_opengl2.","imgui_impl_opengl3","imgui_impl_vulkan.","imgui_impl_win32.","imgui_impl_osx.","imgui_impl_metal.")
HIST_DIRS = (".claude/projects",".claude/file-history",".claude/todos",".claude/shell-snapshots",
             ".gemini/antigravity-cli/brain",".gemini/antigravity-cli/logs",".gemini/tmp",".codex/sessions",".codex/log",
             ".pi/agent/sessions")

PKGS = {
    "arch":   {"cxx":"base-devel","cmake":"cmake","ninja":"ninja","git":"git","zlib":"zlib","glfw":"glfw","ffmpeg":"ffmpeg","bwrap":"bubblewrap","opengl":"libglvnd","glm":"glm","vulkan":"vulkan-headers vulkan-icd-loader","glslc":"shaderc","vktools":"vulkan-tools","val":"vulkan-validation-layers"},
    "debian": {"cxx":"build-essential","cmake":"cmake","ninja":"ninja-build","git":"git","zlib":"zlib1g-dev","glfw":"libglfw3-dev","ffmpeg":"ffmpeg","bwrap":"bubblewrap","opengl":"libgl1-mesa-dev","glm":"libglm-dev","vulkan":"libvulkan-dev","glslc":"glslc","vktools":"vulkan-tools","val":"vulkan-validationlayers"},
    "fedora": {"cxx":"gcc-c++","cmake":"cmake","ninja":"ninja-build","git":"git","zlib":"zlib-devel","glfw":"glfw-devel","ffmpeg":"ffmpeg","bwrap":"bubblewrap","opengl":"mesa-libGL-devel","glm":"glm-devel","vulkan":"vulkan-headers vulkan-loader-devel","glslc":"glslc","vktools":"vulkan-tools","val":"vulkan-validation-layers"},
    "macos":  {"cmake":"cmake","ninja":"ninja","git":"git","zlib":"zlib","glfw":"glfw","ffmpeg":"ffmpeg","glm":"glm","vulkan":"vulkan-headers vulkan-loader molten-vk","glslc":"shaderc","vktools":"vulkan-tools","val":"vulkan-validationlayers"},
}

def render_prompt(target: str) -> str:
    t = (ROOT / "prompt.md").read_text(encoding="utf-8").strip()
    return re.sub(r"\[([^|\]]+?)\s*\|\s*GPU:\s*([^\]]+?)\]", lambda m: m.group(1 if target == "cpu" else 2).strip(), t)

def run(cmd: list[str], timeout: int = 20, cwd: str | None = None) -> tuple[int, str, str]:
    try:
        p = subprocess.run(cmd, cwd=cwd, stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True, timeout=timeout)
        return p.returncode, p.stdout.strip(), p.stderr.strip()
    except (FileNotFoundError, subprocess.TimeoutExpired) as e:
        return 127, "", str(e)

def parse_ver(s: str) -> tuple[int, ...]:
    m = re.search(r"(\d+)\.(\d+)(?:\.(\d+))?", s)
    return tuple(int(x) for x in m.groups() if x) if m else (0, 0)

def detect_plat() -> str:
    s = platform.system().lower()
    if s == "darwin": return "macos"
    if s == "windows": return "windows"
    rel = Path("/etc/os-release").read_text(errors="ignore").lower() if Path("/etc/os-release").exists() else ""
    for plat, keys in (("arch", ("arch","cachyos","endeavouros","manjaro")), ("debian", ("debian","ubuntu","pop")), ("fedora", ("fedora","rhel","nobara"))):
        if any(k in rel for k in keys): return plat
    return "linux"

def pkg_ver(mod: str) -> str | None:
    if not shutil.which("pkg-config"): return None
    rc, out, _ = run(["pkg-config", "--modversion", mod])
    return out if rc == 0 and out else None

def find_hdr(rel: str) -> str | None:
    sdk = os.environ.get("VULKAN_SDK")
    roots = ([Path(sdk)/"include", Path(sdk)/"Include"] if sdk else []) + [Path("/usr/include"), Path("/usr/local/include"), Path("/opt/homebrew/include")]
    return next((str(r / rel) for r in roots if (r / rel).exists()), None)

def cpu_isa() -> str:
    flags = Path("/proc/cpuinfo").read_text(errors="ignore").lower() if Path("/proc/cpuinfo").exists() else (run(["sysctl", "-a"])[1].lower() if platform.system() == "Darwin" else "")
    isas = [lbl for lbl, tok in (("AVX-512","avx512f"),("AVX2","avx2"),("FMA","fma"),("NEON","asimd")) if tok in flags]
    if not isas and platform.machine() in ("arm64", "aarch64"): isas = ["NEON"]
    return f"{os.cpu_count() or 1} cores ({platform.machine()}, {'+'.join(isas) or platform.machine()})"

def stage_imgui(dest: Path) -> None:
    cdir = ROOT / ".cache" / "imgui"
    if not (cdir / "imgui.h").exists():
        (cdir / "backends").mkdir(parents=True, exist_ok=True)
        with urllib.request.urlopen(IMGUI_URL, timeout=30) as r:
            data = r.read()
        with tarfile.open(fileobj=io.BytesIO(data), mode="r:gz") as tf:
            for m in tf.getmembers():
                if not m.isfile(): continue
                ps = Path(m.name).parts[1:]
                if len(ps) == 1 and ps[0] in IMGUI_ROOT:
                    (cdir / ps[0]).write_bytes(tf.extractfile(m).read())
                elif len(ps) == 2 and ps[0] == "backends" and ps[1].startswith(IMGUI_BACKENDS):
                    (cdir / "backends" / ps[1]).write_bytes(tf.extractfile(m).read())
    dst = dest / "imgui"
    if dst.exists(): shutil.rmtree(dst)
    shutil.copytree(cdir, dst)

def probe_cmake(target: str) -> tuple[str, str]:
    with tempfile.TemporaryDirectory(prefix="thryce_probe_") as td:
        p = Path(td)
        pkgs, links = ["find_package(ZLIB REQUIRED)"], ["ZLIB::ZLIB"]
        if target in ("all", "cpu"): pkgs.append("find_package(OpenGL REQUIRED)"); links.append("OpenGL::GL")
        if target in ("all", "gpu"): pkgs += ["find_package(Vulkan REQUIRED)", "find_package(glm REQUIRED)"]; links += ["Vulkan::Vulkan", "glm::glm"]
        pkgs.append("find_package(glfw3 CONFIG QUIET)\nif(NOT TARGET glfw)\nfind_package(PkgConfig REQUIRED)\npkg_check_modules(GLFW REQUIRED IMPORTED_TARGET glfw3)\nadd_library(glfw ALIAS PkgConfig::GLFW)\nendif()")
        links.append("glfw")
        (p/"CMakeLists.txt").write_text(
            "cmake_minimum_required(VERSION 3.24)\nproject(p LANGUAGES CXX)\nset(CMAKE_CXX_STANDARD 20)\n"
            + "\n".join(pkgs) + f"\nadd_executable(p main.cpp)\ntarget_link_libraries(p PRIVATE {' '.join(links)})\n"
            'if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")\ntarget_compile_options(p PRIVATE -Wall -Wextra -O3 -march=native -ffast-math)\nendif()\n')
        (p/"main.cpp").write_text("#include <zlib.h>\n#include <GLFW/glfw3.h>\n" + ("#include <vulkan/vulkan.h>\n#include <glm/glm.hpp>\n" if target in ("all","gpu") else "") + "int main(){return int(crc32(0,0,0));}\n")
        gen = ["-G", "Ninja"] if shutil.which("ninja") else []
        rc, _, err = run(["cmake", "-B", "b", "-S", ".", "-DCMAKE_BUILD_TYPE=Release", *gen], 30, td)
        if rc != 0: return "FAIL", (err.splitlines() or ["configure failed"])[-1]
        rc2, _, err2 = run(["cmake", "--build", "b"], 30, td)
        return ("PASS", f"configured, compiled & linked ({target})") if rc2 == 0 else ("FAIL", (err2.splitlines() or ["build failed"])[-1])

def run_checks(target: str, verify: bool) -> list[dict]:
    res: list[dict] = []
    add = lambda g, n, st, d, k=None: res.append({"group": g, "name": n, "status": st, "detail": d, "pkg": k})

    cxx = next((c for c in (os.environ.get("CXX"), "g++", "clang++", "c++", "cl") if c and shutil.which(c)), None)
    add("Common", "C++20 compiler", "PASS" if cxx else "FAIL", f"{cxx}: {(run([cxx,'--version'])[1] or cxx).splitlines()[0]}" if cxx else "missing g++/clang++", None if cxx else "cxx")
    if shutil.which("cmake"):
        out = run(["cmake", "--version"])[1].splitlines()[0]
        add("Common", "CMake >= 3.24", "PASS" if parse_ver(out) >= (3, 24) else "FAIL", out, None if parse_ver(out) >= (3, 24) else "cmake")
    else: add("Common", "CMake >= 3.24", "FAIL", "cmake not found", "cmake")
    add("Common", "Build tool", "PASS" if shutil.which("ninja") else ("WARN" if shutil.which("make") else "FAIL"),
        f"ninja {run(['ninja','--version'])[1]}" if shutil.which("ninja") else ("make (ninja recommended)" if shutil.which("make") else "missing"), None if shutil.which("ninja") else "ninja")
    add("Common", "Git", "PASS" if shutil.which("git") else "FAIL", run(["git","--version"])[1] if shutil.which("git") else "git not found", None if shutil.which("git") else "git")
    z = pkg_ver("zlib") or find_hdr("zlib.h")
    add("Common", "ZLIB", "PASS" if z else "FAIL", f"zlib {z}" if z else "zlib not found", None if z else "zlib")
    g = pkg_ver("glfw3") or find_hdr("GLFW/glfw3.h")
    add("Common", "GLFW3", "PASS" if g else "FAIL", f"glfw3 {g}" if g else "GLFW3 not found", None if g else "glfw")
    if shutil.which("ffmpeg"):
        enc = run(["ffmpeg", "-hide_banner", "-encoders"])[1]
        ver = (run(["ffmpeg", "-version"])[1].splitlines() or ["ffmpeg"])[0]
        st = "PASS" if "libx264rgb" in enc else ("WARN" if "libx264" in enc else "FAIL")
        add("Common", "FFmpeg (x264rgb)", st, f"{ver} [{'libx264rgb' if st=='PASS' else ('libx264' if st=='WARN' else 'no x264')}]", None if st=="PASS" else "ffmpeg")
    else: add("Common", "FFmpeg (x264rgb)", "FAIL", "ffmpeg not found (needed by post.py)", "ffmpeg")
    sysname = platform.system()
    if sysname == "Linux":
        bw = shutil.which("bwrap")
        add("Common", "Sandbox", "PASS" if bw else "WARN", f"bwrap ({bw})" if bw else "install bubblewrap for filesystem isolation", None if bw else "bwrap")
        d = os.environ.get("WAYLAND_DISPLAY") or os.environ.get("DISPLAY")
        add("Common", "Display", "PASS" if d else "WARN", f"active ({d})" if d else "headless only (no DISPLAY/WAYLAND_DISPLAY)")
    elif sysname == "Darwin":
        sb = shutil.which("sandbox-exec")
        add("Common", "Sandbox", "PASS" if sb else "WARN", f"Seatbelt ({sb})" if sb else "no sandbox-exec")
    elif sysname == "Windows":
        wsb = shutil.which("WindowsSandbox.exe")
        add("Common", "Sandbox", "PASS" if wsb else "WARN", f"Windows Sandbox ({wsb})" if wsb else "WindowsSandbox.exe optional (--wsb)")

    if target in ("all", "cpu"):
        add("CPU", "CPU & SIMD ISA", "PASS", cpu_isa())
        gl = "built-in" if sysname in ("Darwin","Windows") else (pkg_ver("gl") or pkg_ver("opengl") or find_hdr("GL/gl.h"))
        add("CPU", "OpenGL (UI blit)", "PASS" if gl else "FAIL", f"OpenGL ({gl})" if gl else "GL/gl.h not found", None if gl else "opengl")

    if target in ("all", "gpu"):
        vh = find_hdr("vulkan/vulkan.h")
        add("GPU", "Vulkan headers", "PASS" if vh else "FAIL", f"{pkg_ver('vulkan') or ''} ({vh})".strip() if vh else "vulkan/vulkan.h not found", None if vh else "vulkan")
        glslc = shutil.which("glslc") or (str(Path(os.environ["VULKAN_SDK"])/"bin"/"glslc") if os.environ.get("VULKAN_SDK") else None)
        if glslc and Path(glslc).exists():
            with tempfile.TemporaryDirectory() as td:
                s, o = Path(td)/"t.comp", Path(td)/"t.spv"
                s.write_text("#version 460\n#extension GL_EXT_ray_query : require\nlayout(local_size_x=8) in;\nlayout(set=0,binding=0) uniform accelerationStructureEXT a;\nvoid main(){rayQueryEXT q;rayQueryInitializeEXT(q,a,0u,0xFFu,vec3(0),0.1,vec3(0,0,1),10.0);}\n")
                rc, _, err = run([glslc, "--target-env=vulkan1.3", "-O", str(s), "-o", str(o)])
                add("GPU", "glslc (Vulkan 1.3 RT)", "PASS" if rc == 0 and o.exists() else "FAIL", f"{glslc} OK" if rc == 0 else err, None if rc == 0 else "glslc")
        else: add("GPU", "glslc (Vulkan 1.3 RT)", "FAIL", "glslc not found", "glslc")
        glm = find_hdr("glm/glm.hpp")
        add("GPU", "GLM", "PASS" if glm else "FAIL", glm or "glm/glm.hpp not found", None if glm else "glm")
        if shutil.which("vulkaninfo"):
            rc, sm, _ = run(["vulkaninfo", "--summary"])
            devs = re.findall(r"deviceName\s*=\s*(.+)", sm); apis = re.findall(r"apiVersion\s*=\s*([0-9.]+)", sm)
            ok13 = rc == 0 and any(parse_ver(a) >= (1, 3) for a in apis)
            add("GPU", "Vulkan 1.3 GPU", "PASS" if ok13 else "FAIL", ", ".join(f"{d.strip()} ({a})" for d, a in zip(devs, apis)) or "not found")
            _, full, _ = run(["vulkaninfo"], 25)
            req = ("VK_KHR_ray_query", "VK_KHR_acceleration_structure", "VK_KHR_deferred_host_operations")
            miss = [e for e in req if e not in full]
            add("GPU", "HW RT extensions", "PASS" if not miss else "FAIL", ", ".join(req) if not miss else f"missing {', '.join(miss)}")
            has_v = "VK_LAYER_KHRONOS_validation" in full
            add("GPU", "Validation layer (opt)", "PASS" if has_v else "WARN", "available" if has_v else "not installed", None if has_v else "val")
        else: add("GPU", "Vulkan GPU probe", "WARN", "vulkaninfo not installed", "vktools")

    if verify and shutil.which("cmake"):
        st, dt = probe_cmake(target)
        add("Probe", "CMake -march=native", st, dt)
    return res

def install_cmd(plat: str, keys: list[str]) -> list[str]:
    if plat not in PKGS: return []
    pkgs = list(dict.fromkeys(tok for k in keys for tok in PKGS[plat].get(k, "").split()))
    if not pkgs: return []
    return {"arch":["sudo","pacman","-S","--needed"], "debian":["sudo","apt-get","install","-y"], "fedora":["sudo","dnf","install","-y"], "macos":["brew","install"]}[plat] + pkgs

def launch_sandbox(edir: Path, cmd: list[str], use_wsb: bool = False) -> int:
    sysname, home = platform.system(), Path.home()
    masked = [p for m in ("/mnt","/media","/run/media") if (p := Path(m)).is_dir()] + [p for p in sorted(home.iterdir()) if p.is_dir() and not p.name.startswith(".")]
    if not any(ROOT.is_relative_to(m) for m in masked): masked.append(ROOT)

    if sysname == "Linux" and shutil.which("bwrap"):
        bw = ["bwrap", "--unshare-pid", "--die-with-parent", "--ro-bind", "/", "/", "--dev", "/dev", "--proc", "/proc", "--tmpfs", "/tmp"]
        for dev in ["/dev/dri", "/dev/kfd", *map(str, Path("/dev").glob("nvidia*"))]:
            if Path(dev).exists(): bw += ["--dev-bind", dev, dev]
        for m in masked: bw += ["--tmpfs", str(m)]
        for d in (".claude", ".gemini", ".codex", ".config", ".cache", ".pi/agent"):
            if (home / d).is_dir(): bw += ["--bind", str(home / d), str(home / d)]
        for h in HIST_DIRS:
            if (home / h).is_dir(): bw += ["--tmpfs", str(home / h)]
        for hf in (".claude/history.jsonl", ".codex/history.jsonl"):
            if (home / hf).is_file(): bw += ["--ro-bind", "/dev/null", str(home / hf)]
        if Path("/tmp/.X11-unix").exists(): bw += ["--ro-bind", "/tmp/.X11-unix", "/tmp/.X11-unix"]
        run_cmd = cmd or [os.environ.get("SHELL", "/bin/bash")]
        print(f"[sandbox] Linux bwrap isolation active -> /tmp/work (host code & ThryceBench hidden)")
        return subprocess.call([*bw, "--bind", str(edir), "/tmp/work", "--chdir", "/tmp/work", "--", *run_cmd])

    if sysname == "Darwin" and shutil.which("sandbox-exec"):
        er = edir.resolve()
        denies = [Path("/Volumes"), *[m.resolve() for m in masked], *[(home / h).resolve() for h in HIST_DIRS if (home / h).exists()]]
        rules = ["(version 1)", "(allow default)",
                 "(deny file-read-data file-write* " + " ".join(f'(subpath "{p}")' for p in denies) + ")",
                 f'(allow file-read* file-write* (subpath "{er}"))']
        with tempfile.NamedTemporaryFile("w", suffix=".sb", delete=False) as f:
            f.write("\n".join(rules) + "\n"); sb = f.name
        try:
            print(f"[sandbox] macOS Seatbelt isolation active -> {er} (host code & ThryceBench denied)")
            return subprocess.call(["sandbox-exec", "-f", sb, *(cmd or [os.environ.get("SHELL", "/bin/zsh")])], cwd=str(er))
        finally:
            Path(sb).unlink(missing_ok=True)

    if sysname == "Windows":
        wsb = edir.parent / f"{edir.name}.wsb"
        wsb.write_text(f"<Configuration><VGpu>Enable</VGpu><MappedFolders><MappedFolder><HostFolder>{edir}</HostFolder>"
                       f"<SandboxFolder>C:\\work</SandboxFolder><ReadOnly>false</ReadOnly></MappedFolder></MappedFolders></Configuration>\n", encoding="utf-8")
        if use_wsb and shutil.which("WindowsSandbox.exe"):
            return subprocess.call(["WindowsSandbox.exe", str(wsb)])
        print(f"[sandbox] Wrote Windows Sandbox config {wsb} (pass --wsb for full VM); launching in {edir}")

    return subprocess.call(cmd or [os.environ.get("SHELL") or os.environ.get("COMSPEC", "/bin/sh")], cwd=str(edir))

def main() -> int:
    ap = argparse.ArgumentParser(description="Stage 1 (Prepare): verify env, scaffold entry (+ ./imgui), and launch isolated sandbox.")
    ap.add_argument("--target", choices=("cpu", "gpu", "all"), default="cpu")
    ap.add_argument("--verify-compile", action="store_true")
    ap.add_argument("--install", action="store_true")
    ap.add_argument("--yes", action="store_true")
    ap.add_argument("--json", action="store_true")
    ap.add_argument("--prompt", choices=("cpu", "gpu"), help="Print ONLY the CPU or GPU prompt from prompt.md")
    ap.add_argument("--init", metavar="NAME", help="Scaffold entries/<NAME>/<cpu|gpu>/ with PROMPT.md + ./imgui")
    ap.add_argument("--shell", action="store_true", help="Open an OS-isolated shell inside the scaffolded entry")
    ap.add_argument("--run", nargs=argparse.REMAINDER, metavar="CMD", help="Run CMD inside the OS-isolated entry")
    ap.add_argument("--wsb", action="store_true", help="On Windows, launch WindowsSandbox.exe (.wsb VM)")
    a = ap.parse_args()
    if a.prompt: print(render_prompt(a.prompt)); return 0
    if (a.shell or a.run) and not a.init: ap.error("--shell and --run require --init <NAME>")
    if a.init and a.target == "all": ap.error("--init requires --target cpu or --target gpu")

    plat = detect_plat()
    res = run_checks(a.target, a.verify_compile)
    fail = [r for r in res if r["status"] == "FAIL"]
    warn = [r for r in res if r["status"] == "WARN"]
    cmd = install_cmd(plat, [r["pkg"] for r in (fail or warn) if r["pkg"]])

    if a.json:
        print(json.dumps({"platform": plat, "target": a.target, "ready": not fail, "checks": res, "install": " ".join(cmd) or None}, indent=2))
        return 0 if not fail else 1

    tty = sys.stdout.isatty() and not os.environ.get("NO_COLOR")
    col = {k: (f"\033[{c}m{k}\033[0m" if tty else k) for k, c in (("PASS",36),("WARN",33),("FAIL",35))}
    print(f"ThryceBench Prepare | target={a.target} | platform={plat}")
    grp = None
    for r in res:
        if r["group"] != grp: grp = r["group"]; print(f"\n[{grp}]")
        print(f"  [{col[r['status']]}] {r['name']:<24s} {r['detail']}")
    print()
    if fail:
        print(f"MISSING {len(fail)} item(s) for target='{a.target}'.")
        if cmd:
            print("Suggested install:\n  " + " ".join(cmd))
            if a.install and (a.yes or input("Run install now? [y/N] ").strip().lower() in ("y", "yes")):
                return subprocess.call(cmd)
        return 1
    print(f"READY ({a.target})." + (f" Optional: {' '.join(cmd)}" if warn and cmd else ""))
    if a.init:
        slug = re.sub(r"[^a-zA-Z0-9._-]+", "_", a.init).strip("_") or "entry"
        d = ROOT / "entries" / slug / a.target
        d.mkdir(parents=True, exist_ok=True)
        txt = render_prompt(a.target)
        (d / "PROMPT.md").write_text(txt + "\n", encoding="utf-8")
        stage_imgui(d)
        if shutil.which("git") and not (d / ".git").exists():
            run(["git", "init", "-q"], cwd=str(d))
        print(f"\nScaffolded {d} (PROMPT.md + ./imgui/)\nNext: python3 post.py entries/{slug}/{a.target}")
        if a.run is not None or a.shell:
            rcmd = (a.run[1:] if a.run and a.run[0] == "--" else list(a.run)) if a.run is not None else []
            return launch_sandbox(d, rcmd, a.wsb)
    return 0

if __name__ == "__main__":
    raise SystemExit(main())
