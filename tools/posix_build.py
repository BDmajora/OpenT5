#!/usr/bin/env python3
"""Portable build driver for the non-MSVC port (Linux/macOS/consoles), used until CMake carries every target.

Reads the translation-unit list from cmake_files.cmake (the one source of truth the MSVC build also uses),
compiles every unit in parallel with clang or gcc, and reports the result per unit.

  python3 tools/posix_build.py                 # compile everything with clang++, objects in build/posix-clang
  python3 tools/posix_build.py --cc gcc        # same with gcc / g++
  python3 tools/posix_build.py --syntax        # -fsyntax-only (fast; no objects)
  python3 tools/posix_build.py --filter src/universal   # only units whose path contains this text
  python3 tools/posix_build.py --report r.txt  # first error of every failing unit, grouped by message
  python3 tools/posix_build.py --link          # link build/posix-<cc>/bo1zombies once every unit compiles
  python3 tools/posix_build.py --config debug  # assertions on (no NDEBUG), -O0 -g; objects in build/posix-<cc>-debug
  python3 tools/posix_build.py --sanitize address,undefined   # instrumented objects (gcc ships the runtimes here)

Exit code 0 only when every selected unit compiled (and linked, with --link).
"""
import argparse
import collections
import concurrent.futures
import os
import re
import subprocess
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))

# Units the port does not build: Windows-only backends, closed SDK glue and vendored code replaced by
# portable backends. Each entry is a path prefix relative to the repo root.
EXCLUDE = [
    # Windows-desktop parts of src/win32; POSIX has its own in src/platform/posix (posix_units.txt). The rest of
    # src/win32 is portable platform logic and builds on POSIX through the Win32 bridge.
    "src/win32/win_syscon.cpp", "src/win32/win_wndproc.cpp", "src/win32/win_voice.cpp",
    "src/win32/win_steam.cpp", "src/win32/win_mini_dumper.cpp", "src/win32/win_splash.cpp",
    "src/nvapi/",            # NVIDIA driver API, Windows only, dropped (r_hw_nvidia stubs it)
    "src/tracy/",            # profiler, optional; only built when TRACY_ENABLE (MSVC Debug)
    "src/binklib/",          # closed Bink SDK glue (see src/platform/README.md, video)
    "src/groupvoice/play_dsound.cpp", "src/groupvoice/record_dsound.cpp",
]

INCLUDES = [
    "src/platform/posix/include",   # stand-ins for <windows.h> & co. on non-Windows hosts
    ".", "src", "src/libs",
    "src/libs/libtomcrypt-1.17/src/headers",
    "src/libs/libtommath-1.0",
    "src/libs/libvpx-1.5.0/include",
]

DEFINES = ["BO1_MP", "BO1_POSIX", "BO1_POSIX_SDL", "NDEBUG", "LTM_DESC", "LTC_NO_ASM"]


def pkg_config(*args):
    """Flags from pkg-config, or [] when the package or pkg-config is missing (the units that need it then fail
    with a missing-header error that names it)."""
    try:
        p = subprocess.run(["pkg-config", *args], capture_output=True, text=True)
    except OSError:
        return []
    return p.stdout.split() if p.returncode == 0 else []


# The SDL3 window provider, input bridge and the RHI's SDL headers (src/platform/posix_units.txt).
SDL_CFLAGS = pkg_config("--cflags", "sdl3")
SDL_LIBS = pkg_config("--libs", "sdl3")

COMMON_FLAGS = [
    "-include", "src/platform/pcompat.h",
    "-fwrapv", "-fno-strict-aliasing", "-fno-delete-null-pointer-checks",
    "-fPIC", "-g1", "-O1",
]


def read_units():
    text = open(os.path.join(ROOT, "cmake_files.cmake"), encoding="utf-8", errors="replace").read()
    units = []
    for m in re.finditer(r'"\$\{(SRC|TL|DW)_DIR\}/([^"]+\.(?:c|cpp))"', text):
        base = {"SRC": "src", "TL": "tl", "DW": "DemonWare"}[m.group(1)]
        units.append(f"{base}/{m.group(2)}")
    seen = set()
    out = []
    for u in units:
        if u in seen:
            continue
        seen.add(u)
        if any(u.startswith(e) or u == e for e in EXCLUDE):
            continue
        out.append(u)
    # Units named in posix_units.txt are the POSIX replacements for excluded ones (src/binklib/ is excluded, its
    # bink_dynamic.cpp stand-in is not): they are never filtered by EXCLUDE.
    extra_path = os.path.join(ROOT, "src", "platform", "posix_units.txt")
    if os.path.exists(extra_path):
        for line in open(extra_path, encoding="utf-8"):
            line = line.strip()
            if line and not line.startswith("#") and line not in seen:
                seen.add(line)
                out.append(line)
    return out


def compile_unit(args, unit):
    is_c = unit.endswith(".c")
    cc = {"clang": ("clang", "clang++"), "gcc": ("gcc", "g++")}[args.cc][0 if is_c else 1]
    cmd = [cc]
    cmd += ["-std=gnu11", "-Wno-incompatible-pointer-types", "-Wno-incompatible-function-pointer-types", "-Wno-implicit-function-declaration", "-Wno-int-conversion"] if is_c else ["-std=gnu++20", "-fpermissive" if args.cc == "gcc" else "-fno-ms-extensions"]
    if args.cc == "clang" and not is_c:
        cmd = [c for c in cmd if c != "-fno-ms-extensions"]
    flags = list(COMMON_FLAGS)
    defines = list(DEFINES)
    if args.config == "debug":
        flags = [f for f in flags if f not in ("-O1", "-g1")] + ["-O0", "-g"]
        defines = [d for d in defines if d != "NDEBUG"] + ["_DEBUG"]
    if args.sanitize:
        flags += ["-fsanitize=" + args.sanitize, "-fno-omit-frame-pointer"]
    cmd += flags
    # Decompiled code: warnings are off except the ones that find 64-bit bugs, which are errors.
    cmd += ["-Wno-everything"] if args.cc == "clang" else ["-w"]
    if not is_c:
        # The decompile narrows freely in enum and brace initialisers (MSVC accepts it); fixed over time.
        cmd += ["-Wno-c++11-narrowing", "-Wno-parentheses", "-Wno-invalid-offsetof",
                    # 64-bit: an int-sized value turned into a pointer is as wrong as the reverse
                    "-Werror=int-to-pointer-cast", "-Wint-to-pointer-cast"] if args.cc == "clang" else ["-Wno-narrowing"]
    if args.arch:
        cmd += [f"--target={args.arch}"] if args.cc == "clang" else []
    for d in defines:
        cmd.append("-D" + d)
    for i in INCLUDES:
        cmd.append("-I" + i)
    cmd += SDL_CFLAGS
    cmd += args.extra
    obj = None
    if args.syntax:
        cmd.append("-fsyntax-only")
    else:
        obj = os.path.join(args.out, "obj", unit + ".o")
        os.makedirs(os.path.dirname(obj), exist_ok=True)
        src_m = os.path.getmtime(os.path.join(ROOT, unit))
        if not args.force and os.path.exists(obj) and os.path.getmtime(obj) > src_m and not args.always:
            # headers are not tracked; pass --always after header edits
            return unit, 0, "", obj
        cmd += ["-c", "-o", obj]
    cmd += ["-ferror-limit=%d" % args.limit] if args.cc == "clang" else ["-fmax-errors=%d" % args.limit]
    cmd.append(unit)
    p = subprocess.run(cmd, cwd=ROOT, capture_output=True, text=True, errors="replace")
    return unit, p.returncode, p.stderr, obj


# The portable renderer (src/gfx_rhi and the engine's graphics device, src/gfx_d3d/r_device.cpp) is one static library, as
# CMake's `rhi` target defines it (src/gfx_rhi/CMakeLists.txt). Without CMake this tool builds it into build/renderer,
# rebuilding whenever any renderer source or header is newer than the archive (or with --always), so a link never uses a
# stale copy of the device or the backends.
RHI_LIB_SOURCES = ["gfx_rhi/rhi_common.cpp", "gfx_rhi/pipeline_store.cpp", "gfx_rhi/null/rhi_null.cpp", "gfx_rhi/shader/dxso.cpp", "gfx_rhi/shader/dxbc.cpp", "gfx_d3d/r_device.cpp",
                   "gfx_rhi/sdl/rhi_sdl.cpp", "gfx_rhi/vulkan/rhi_vulkan.cpp", "gfx_rhi/shader/glsl_to_spirv.cpp", "gfx_rhi/gl/rhi_gl.cpp"]
RHI_DEFINES = ["-DRHI_WITH_SDL3", "-DRHI_WITH_VULKAN", "-DRHI_WITH_GL", "-DRHI_GL_EGL"]


def build_rhi(args):
    """Build build/renderer/librhi.a when out of date. Returns False when a compile or archive step fails."""
    out = os.path.join(ROOT, "build", "renderer")
    objdir = os.path.join(out, "obj")
    os.makedirs(objdir, exist_ok=True)
    newest = 0.0
    for base, _dirs, files in os.walk(os.path.join(ROOT, "src", "gfx_rhi")):
        for fn in files:
            if fn.endswith((".cpp", ".h", ".inl")):
                newest = max(newest, os.path.getmtime(os.path.join(base, fn)))
    for extra in ("src/gfx_d3d/r_device.cpp", "src/gfx_d3d/r_device.h"):
        newest = max(newest, os.path.getmtime(os.path.join(ROOT, extra)))
    cxx = {"clang": "clang++", "gcc": "g++"}[args.cc]
    flags = ["-std=c++20", "-O2", "-g1", "-fPIC", "-pthread", "-I" + os.path.join(ROOT, "src")] + RHI_DEFINES + \
            pkg_config("--cflags", "sdl3", "vulkan", "egl", "gl", "spirv")
    libs = (("librhi.a", RHI_LIB_SOURCES),)
    for lib, sources in libs:
        archive = os.path.join(out, lib)
        if not args.always and os.path.exists(archive) and os.path.getmtime(archive) >= newest:
            continue
        objects = []
        for rel in sources:
            obj = os.path.join(objdir, os.path.basename(rel)[:-4] + ".o")
            p = subprocess.run([cxx, *flags, "-c", os.path.join(ROOT, "src", rel), "-o", obj], capture_output=True, text=True, errors="replace")
            if p.returncode != 0:
                print(f"renderer: {rel} failed to compile\n{p.stderr[-2000:]}")
                return False
            objects.append(obj)
        tmp = archive + ".tmp"
        if os.path.exists(tmp):
            os.unlink(tmp)
        p = subprocess.run(["ar", "rcs", tmp] + objects, capture_output=True, text=True)
        if p.returncode != 0:
            print(f"renderer: archive {lib} failed\n{p.stderr}")
            return False
        os.replace(tmp, archive)
        print(f"renderer: built {os.path.relpath(archive, ROOT)}")
    return True


def first_error(stderr):
    for line in stderr.splitlines():
        if ": error:" in line or ": fatal error:" in line:
            return line
    return stderr.strip().splitlines()[0] if stderr.strip() else "(no message)"


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--cc", choices=["clang", "gcc"], default="clang")
    ap.add_argument("--arch", default="", help="clang --target triple, e.g. aarch64-linux-gnu")
    ap.add_argument("--syntax", action="store_true")
    ap.add_argument("--filter", action="append", default=[])
    ap.add_argument("--report", default="")
    ap.add_argument("--link", action="store_true")
    ap.add_argument("--always", action="store_true", help="rebuild objects even if newer than the source")
    ap.add_argument("--force", action="store_true")
    ap.add_argument("-j", type=int, default=os.cpu_count())
    ap.add_argument("--list", action="store_true")
    ap.add_argument("--config", choices=["release", "debug"], default="release", help="release: -O1 -DNDEBUG (default); debug: -O0 -g with assertions")
    ap.add_argument("--sanitize", default="", help="comma list for -fsanitize= (address,undefined,thread)")
    ap.add_argument("--limit", type=int, default=50, help="errors per unit (0 = no limit)")
    ap.add_argument("--show", action="store_true", help="print full stderr of failing units")
    ap.add_argument("extra", nargs="*", help="extra compiler flags after --")
    args = ap.parse_args()
    args.out = os.path.join(ROOT, "build", f"posix-{args.cc}" + (f"-{args.arch}" if args.arch else "")
                            + ("-debug" if args.config == "debug" else "") + ("-san" if args.sanitize else ""))

    units = read_units()
    if args.filter:
        units = [u for u in units if any(f in u for f in args.filter)]
    if args.list:
        print("\n".join(units))
        return 0

    failed = {}
    objs = []
    with concurrent.futures.ThreadPoolExecutor(max_workers=args.j) as ex:
        for unit, rc, err, obj in ex.map(lambda u: compile_unit(args, u), units):
            if rc != 0:
                failed[unit] = err
            elif obj:
                objs.append(obj)

    n_err = 0
    by_msg = collections.Counter()
    lines = []
    for unit in sorted(failed):
        err = failed[unit]
        n = err.count(": error:") + err.count(": fatal error:")
        n_err += n
        fe = first_error(err)
        msg = re.sub(r"^.*?(fatal )?error: ", "", fe)
        by_msg[re.sub(r"'[^']*'", "'X'", msg)] += 1
        lines.append(f"{unit}: {n} errors\n    {fe}")
        if args.show:
            print(err)
    print(f"{len(units) - len(failed)}/{len(units)} units OK, {len(failed)} failing, {n_err} errors (first 50 per unit)")
    if args.report:
        with open(args.report, "w") as f:
            f.write("== first-error kinds ==\n")
            for m, c in by_msg.most_common():
                f.write(f"{c:5} {m}\n")
            f.write("\n== units ==\n" + "\n".join(lines) + "\n")
    elif failed and not args.show:
        print("\n".join(lines[:40]))

    if failed:
        return 1
    if args.link and not args.syntax:
        exe = os.path.join(args.out, "bo1zombies")
        cxx = {"clang": "clang++", "gcc": "g++"}[args.cc]
        rsp = os.path.join(args.out, "link.rsp")
        with open(rsp, "w") as f:
            # Response files are split like a command line: quote every path (the checkout may contain spaces).
            f.write("\n".join('"' + o.replace("\\", "\\\\").replace('"', '\\"') + '"' for o in sorted(objs)))
        # The engine links the portable RHI (src/gfx_rhi: build/renderer, by CMake or by build_rhi above) and SDL3.
        if not build_rhi(args):
            return 1
        rhi_libs = [os.path.join(ROOT, "build", "renderer", "librhi.a")]
        have_rhi = all(os.path.exists(l) for l in rhi_libs)
        # The renderer's own dependencies (Vulkan loader, EGL/GL, glslang and SPIRV-Tools) come with the archives.
        rhi_deps = (pkg_config("--libs", "vulkan", "egl", "gl", "spirv") + ["-lSPIRV", "-lglslang-default-resource-limits"]) if have_rhi else []
        cmd = [cxx, "-o", exe, f"@{rsp}"] + [l for l in rhi_libs if os.path.exists(l)] + rhi_deps + SDL_LIBS + ["-pthread", "-ldl", "-lm"]
        p = subprocess.run(cmd, cwd=ROOT, capture_output=True, text=True, errors="replace")
        if p.returncode != 0:
            undef = sorted(set(re.findall(r"undefined reference to [`']([^']+)'", p.stderr)))
            out = os.path.join(args.out, "undefined.txt")
            with open(out, "w") as f:
                f.write("\n".join(undef) + "\n")
            print(f"link failed: {len(undef)} undefined symbols (list in {out})")
            print(p.stderr[-3000:] if not undef else "\n".join(undef[:60]))
            return 1
        stale = os.path.join(args.out, "undefined.txt")
        if os.path.exists(stale):
            os.unlink(stale)  # a successful link leaves no unresolved-symbol list behind for link_report.py to read
        print(f"linked {exe}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
