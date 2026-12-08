#!/usr/bin/env python3
"""AST audit for casts to a pointer type from an integer or enum narrower than a pointer (64-bit port).

The decompile keeps pointers in 32-bit slots (a free-list link in an enum member, a handle in an int) and turns them back
with a cast. On a 64-bit build the slot holds half the pointer. The compiler's -Wint-to-pointer-cast reports plain `int`
operands but not enumerations, and not every typedef path, so this audit looks at the cast expressions themselves:

  INT2PTR   (T *)expr   where expr is an integer or enum type of fewer than 8 bytes

Not reported: a constant that means the same thing at both widths (zero, negative values such as the (HWND)-1 idiom, positive
values below 2^31). A constant of 2^31 or more is reported: (HWND)0xFFFFFFFE is not -2 once pointers are 64 bits.
A cast that is deliberate is marked `// audit:size-ok <reason>` on its line.

  python3 tools/audit_int2ptr.py [--filter src/cgame] [--json out.json] [--config debug] [--file a.cpp]
Exit code 1 when anything is reported.
"""
import argparse
import ctypes
import json
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import audit_size_literals as base  # noqa: E402
from audit_size_literals import (CHILD_CONTINUE, CHILD_RECURSE, K_CSTYLECAST, K_CXX_FUNCTIONAL_CAST, K_CXX_REINTERPRET_CAST,  # noqa: E402
                                 K_CXX_STATIC_CAST, K_PAREN, K_UNEXPOSED_EXPR, T_ENUM, T_POINTER, VISITOR, ROOT, RESOURCE_DIR,
                                 posix_build)

# CXTypeKind values of the integer types (libclang 22): Bool 3, Char_U 4 .. UInt128 12, Char_S 13 .. Int128 20
INTEGER_KINDS = set(range(3, 13)) | set(range(13, 21))


class Int2PtrAuditor(base.Auditor):
    def operand(self, cast):
        """The expression being cast, looking through parentheses and implicit conversions only."""
        kids = self.children(cast)
        if not kids:
            return None
        e = kids[-1]
        for _ in range(8):
            if self.c.clang_getCursorKind(e) in (K_PAREN, K_UNEXPOSED_EXPR):
                inner = self.children(e)
                if not inner:
                    break
                e = inner[-1]
            else:
                break
        return e

    def visit(self, cur):
        if self.c.clang_getCursorKind(cur) not in (K_CSTYLECAST, K_CXX_REINTERPRET_CAST, K_CXX_STATIC_CAST, K_CXX_FUNCTIONAL_CAST):
            return
        target = self.c.clang_getCanonicalType(self.c.clang_getCursorType(cur))
        if target.kind != T_POINTER:
            return
        e = self.operand(cur)
        if e is None:
            return
        src = self.c.clang_getCanonicalType(self.c.clang_getCursorType(e))
        if src.kind != T_ENUM and src.kind not in INTEGER_KINDS:
            return
        size = self.c.clang_Type_getSizeOf(src)
        if size <= 0 or size >= 8:
            return
        value = self.const_int(e)
        if value is not None and (value <= 0 or value < 0x80000000):
            return
        self.report("INT2PTR", cur, "cast", self.type_spelling(src), size, 8,
                    "to %s" % self.type_spelling(target) + (", constant 0x%X" % value if value is not None else ""))


def audit_unit(unit):
    clang = base.load_clang()
    idx = clang.clang_createIndex(0, 0)
    args = ["-std=gnu++20", "-include", "src/platform/pcompat.h", "-fno-strict-aliasing", "-fwrapv", "-Wno-everything",
            "-Wno-c++11-narrowing", "-fno-ms-extensions", "-resource-dir", RESOURCE_DIR]
    args += ["-D" + d for d in posix_build.DEFINES]
    args += ["-I" + i for i in posix_build.INCLUDES]
    args += posix_build.SDL_CFLAGS
    arr = (ctypes.c_char_p * len(args))(*[a.encode() for a in args])
    path = os.path.join(ROOT, unit)
    os.chdir(ROOT)
    tu = clang.clang_parseTranslationUnit(idx, path.encode(), arr, len(args), None, 0, 0x2)
    out = []
    if tu:
        aud = Int2PtrAuditor(clang)
        root = clang.clang_getTranslationUnitCursor(tu)
        project = [os.path.join(ROOT, d) + os.sep for d in ("src", "tl", "DemonWare")]
        project.append(os.path.dirname(path) + os.sep)

        def walk(cur, parent, data):
            f, _ = aud.location(cur)
            if f and any(f.startswith(p) for p in project):
                try:
                    aud.visit(cur)
                except Exception as e:  # keep scanning the rest of the unit
                    print(f"{unit}: {e!r}", file=sys.stderr)
                return CHILD_RECURSE
            if f == "":
                return CHILD_RECURSE
            return CHILD_CONTINUE

        clang.clang_visitChildren(root, VISITOR(walk), None)
        out = aud.findings
        clang.clang_disposeTranslationUnit(tu)
    clang.clang_disposeIndex(idx)
    return unit, out


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--filter", action="append", default=[])
    ap.add_argument("--json", default="")
    ap.add_argument("-j", type=int, default=os.cpu_count())
    ap.add_argument("--file", action="append", default=[], help="audit this source file instead of the project's units")
    ap.add_argument("--config", choices=["release", "debug"], default="release", help="debug audits the code with assertions enabled")
    args = ap.parse_args()
    if args.config == "debug":
        os.environ["BO1_AUDIT_CONFIG"] = "debug"
        posix_build.DEFINES = [d for d in posix_build.DEFINES if d != "NDEBUG"] + ["_DEBUG"]
    units = [os.path.abspath(f) for f in args.file] if args.file else posix_build.read_units()
    if args.filter:
        units = [u for u in units if any(f in u for f in args.filter)]
    seen = {}
    with base.audit_worker_pool(args.j) as ex:
        for unit, found in ex.map(audit_unit, units):
            for f in found:
                seen.setdefault((f["file"], f["line"], f["call"], f["type"]), f)
    findings = sorted(seen.values(), key=lambda f: (f["file"], f["line"]))
    for f in findings:
        print(f'{f["file"]}:{f["line"]}: {f["kind"]} cast from {f["type"]} ({f["sizeof"]} bytes) {f["note"]}')
    if args.json:
        with open(args.json, "w") as fh:
            json.dump(findings, fh, indent=1)
    print(f"{len(findings)} findings in {len(units)} units")
    return 1 if findings else 0


if __name__ == "__main__":
    sys.exit(main())
