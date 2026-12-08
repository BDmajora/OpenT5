#!/usr/bin/env python3
"""AST audit for function-pointer casts that change how an argument or the result is passed (64-bit port).

The decompile calls through casts that retype a parameter as an integer: `((void (*)(PhysObjUserData **, _DWORD))func)(ptr,
LODWORD(t))` where func takes (PhysObjUserData *, float). On 32-bit cdecl every argument travels on the stack, so the bits of
the float arrive intact as a dword. On x86-64 (System V and Windows) floats and integers use different registers, so the
callee reads garbage from xmm0 while the value sits in an integer register. The result type matters the same way (eax or xmm0).

  FNPTR_ABI   a cast between function-pointer types whose parameters (or result) differ in being floating-point or integer

The fix is to call through the function's real type. A cast that only changes pointer types or signedness is not reported.

  python3 tools/audit_fnptr_abi.py [--filter src/cgame] [--json out.json] [--config debug] [--file a.cpp]
Exit code 1 when anything is reported.
"""
import argparse
import ctypes
import json
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import audit_size_literals as base  # noqa: E402
from audit_size_literals import (CHILD_CONTINUE, CHILD_RECURSE, K_CSTYLECAST, K_CXX_REINTERPRET_CAST, K_PAREN,  # noqa: E402
                                 K_UNEXPOSED_EXPR, T_POINTER, VISITOR, ROOT, RESOURCE_DIR, posix_build)

T_FUNCTIONPROTO = 111
FLOAT_KINDS = {21, 22, 23, 24}  # Float, Double, LongDouble, NullPtr placeholder excluded below
# CXTypeKind: Float 21, Double 22, LongDouble 23, NullPtr 24, Overload 25 ... Float128 30; only 21..23 are floating point


class FnPtrAuditor(base.Auditor):
    def operand(self, cast):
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

    def proto(self, t):
        """The function-prototype type a pointer-to-function type points at, else None."""
        t = self.c.clang_getCanonicalType(t)
        if t.kind == T_FUNCTIONPROTO:  # a function name: it converts to a pointer to itself
            return t
        if t.kind != T_POINTER:
            return None
        f = self.c.clang_getCanonicalType(self.c.clang_getPointeeType(t))
        return f if f.kind == T_FUNCTIONPROTO else None

    def klass(self, t):
        t = self.c.clang_getCanonicalType(t)
        if t.kind in (21, 22, 23):
            return "float"
        if t.kind == 2:
            return "void"
        return "int"  # integers, pointers, enums, records by pointer

    def signature(self, f):
        n = self.c.clang_getNumArgTypes(f)
        return [self.klass(self.c.clang_getArgType(f, i)) for i in range(n)], self.klass(self.c.clang_getResultType(f))

    def visit(self, cur):
        if self.c.clang_getCursorKind(cur) not in (K_CSTYLECAST, K_CXX_REINTERPRET_CAST):
            return
        target = self.proto(self.c.clang_getCursorType(cur))
        if target is None:
            return
        e = self.operand(cur)
        source = self.proto(self.c.clang_getCursorType(e)) if e is not None else None
        if source is None:
            return
        sa, sr = self.signature(source)
        ta, tr = self.signature(target)
        if len(sa) != len(ta):
            return  # a different parameter count is its own defect, but no register class comparison is meaningful
        diff = [i for i in range(len(sa)) if sa[i] != ta[i]]
        if diff or sr != tr:
            what = ["argument %d is %s in the function and %s in the cast" % (i + 1, sa[i], ta[i]) for i in diff]
            if sr != tr:
                what.append("result is %s in the function and %s in the cast" % (sr, tr))
            self.report("FNPTR_ABI", cur, "cast", self.type_spelling(self.c.clang_getCursorType(e)), 0, 0, "; ".join(what))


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
        clang.clang_getNumArgTypes.restype = ctypes.c_int
        clang.clang_getNumArgTypes.argtypes = [base.CXType]
        clang.clang_getArgType.restype = base.CXType
        clang.clang_getArgType.argtypes = [base.CXType, ctypes.c_uint]
        clang.clang_getResultType.restype = base.CXType
        clang.clang_getResultType.argtypes = [base.CXType]
        aud = FnPtrAuditor(clang)
        root = clang.clang_getTranslationUnitCursor(tu)
        project = [os.path.join(ROOT, d) + os.sep for d in ("src", "tl", "DemonWare")]
        project.append(os.path.dirname(path) + os.sep)

        def walk(cur, parent, data):
            f, _ = aud.location(cur)
            if f and any(f.startswith(p) for p in project):
                try:
                    aud.parent = parent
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
        print(f'{f["file"]}:{f["line"]}: {f["kind"]} {f["note"]}')
    if args.json:
        with open(args.json, "w") as fh:
            json.dump(findings, fh, indent=1)
    print(f"{len(findings)} findings in {len(units)} units")
    return 1 if findings else 0


if __name__ == "__main__":
    sys.exit(main())
