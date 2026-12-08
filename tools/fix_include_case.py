#!/usr/bin/env python3
"""Make every #include spell the included file's name with its real case (needed on case-sensitive filesystems).

Windows and macOS (by default) ignore case in paths; Linux, the Switch SD card's FAT/exFAT driver in some
configurations, and most console file systems don't. For each #include "x" / <x> in the engine sources this
resolves x relative to the including file and to the project's include directories, case-insensitively, and
rewrites the directive when the spelled path differs from the file on disk only by case.

  python3 tools/fix_include_case.py          # report
  python3 tools/fix_include_case.py --apply  # rewrite
"""
import os
import re
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
INCLUDE_DIRS = [".", "src", "src/libs", "src/libs/libtomcrypt-1.17/src/headers", "src/libs/libtommath-1.0",
                "src/libs/libvpx-1.5.0/include", "src/platform/posix/include"]
SKIP_DIRS = ("build", ".git", "data", "mods", "images")


def listing(d, cache={}):
    if d not in cache:
        try:
            cache[d] = {n.lower(): n for n in os.listdir(d)}
        except OSError:
            cache[d] = None
    return cache[d]


def resolve_ci(base, rel):
    """Return the real-case relative path if base/rel exists ignoring case, else None."""
    parts = re.split(r"[\\/]", rel)
    cur = base
    out = []
    for p in parts:
        if p in (".", ""):
            continue
        if p == "..":
            cur = os.path.dirname(cur)
            out.append(p)
            continue
        names = listing(cur)
        if not names or p.lower() not in names:
            return None
        real = names[p.lower()]
        out.append(real)
        cur = os.path.join(cur, real)
    return "/".join(out)


def main():
    apply = "--apply" in sys.argv
    fixes = 0
    for dirpath, dirnames, filenames in os.walk(ROOT):
        rel_dir = os.path.relpath(dirpath, ROOT)
        if rel_dir.split(os.sep)[0] in SKIP_DIRS:
            dirnames[:] = []
            continue
        for fn in filenames:
            if not fn.endswith((".h", ".hpp", ".c", ".cpp", ".inl", ".cc")):
                continue
            path = os.path.join(dirpath, fn)
            text = open(path, encoding="latin-1").read()
            changed = False

            def rep(m):
                nonlocal changed, fixes
                inc = m.group(3)
                if "\\" in inc:
                    pass
                bases = ([dirpath] if m.group(2) == '"' else []) + [os.path.join(ROOT, d) for d in INCLUDE_DIRS]
                for b in bases:
                    exact = os.path.join(b, inc.replace("\\", "/"))
                    if os.path.exists(exact) and "\\" not in inc:
                        return m.group(0)
                    real = resolve_ci(b, inc)
                    if real and real != inc:
                        fixes += 1
                        changed = True
                        print(f"{os.path.relpath(path, ROOT)}: {inc} -> {real}")
                        return f"{m.group(1)}{m.group(2)}{real}{m.group(4)}"
                    if real:
                        return m.group(0)
                return m.group(0)

            new = re.sub(r'^(\s*#\s*include\s*)(["<])([^">]+)([">])', rep, text, flags=re.M)
            if changed and apply:
                open(path, "w", encoding="latin-1").write(new)
    print(f"{fixes} include(s) {'fixed' if apply else 'to fix'}")


if __name__ == "__main__":
    main()
