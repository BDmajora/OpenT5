#!/usr/bin/env python3
"""AST audit for the width-dependent decompiler macros applied to a type that grew on a 64-bit build.

HIBYTE(x), HIWORD(x), HIDWORD(x) and their S-variants address the *top* part of x, computed from sizeof(x). In the 32-bit
executable a `long`, a `size_t`, a pointer or a Winsock `u_long` was 4 bytes, so HIBYTE(x) was its top byte. Here those
types are 8 bytes and the macro reads byte 7: the value printed or tested is silently zero (NET_GetLocalAddress printed
127.0.1.1 as 0.0.1.1). The audit reports every such macro whose argument has a canonical type of `long`, `unsigned long`
or a pointer, 8 bytes wide. The fixed-index forms (LOBYTE, BYTE1 .. BYTE7, LOWORD, WORD1, LODWORD) read the same bytes at
both widths and are not reported.

  HIGH_PART   HIBYTE/HIWORD/HIDWORD/SHIBYTE/SHIWORD/SHIDWORD(x)   with sizeof(x) == 8 and x a long, unsigned long or pointer

The fix is to give the variable the fixed width the original had (uint32_t / DWORD / LONG), or to name the byte explicitly.
A use that is deliberate is marked `// audit:size-ok <reason>` on its line.

  python3 tools/audit_width_macros.py [--filter src/cgame] [--json out.json] [--config debug] [--file a.cpp]
Exit code 1 when anything is reported.
"""
import argparse
import ctypes
import json
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import audit_size_literals as base  # noqa: E402
from audit_size_literals import CHILD_CONTINUE, CHILD_RECURSE, T_POINTER, VISITOR, ROOT, RESOURCE_DIR, posix_build  # noqa: E402

# CXTypeKind values: ULong 10, Long 18 (the types that are 4 bytes on the 32-bit target), Pointer 101
LONG_KINDS = {10, 18}
SIZE_BASED = {"pcompat_byte_ref", "pcompat_word_ref", "pcompat_dword_ref", "pcompat_sbyte_ref", "pcompat_sword_ref",
              "pcompat_sdword_ref"}


class WidthMacroAuditor(base.Auditor):
    def location(self, cur):
        """Where the macro is *used*: the call's spelling location is inside pcompat.h's macro definition."""
        loc = self.c.clang_getCursorLocation(cur)
        f = ctypes.c_void_p()
        line = ctypes.c_uint()
        col = ctypes.c_uint()
        off = ctypes.c_uint()
        self.c.clang_getExpansionLocation(loc, ctypes.byref(f), ctypes.byref(line), ctypes.byref(col), ctypes.byref(off))
        name = ""
        if f.value:
            s = self.c.clang_getFileName(f.value)
            name = (self.c.clang_getCString(s) or b"").decode("utf-8", "replace")
            self.c.clang_disposeString(s)
            name = os.path.abspath(name)
        return name, line.value

    def unparen(self, cur):
        """Look through parentheses and implicit conversions only (an explicit cast is a node the callers inspect)."""
        for _ in range(8):
            if self.c.clang_getCursorKind(cur) in (base.K_PAREN, base.K_UNEXPOSED_EXPR):
                kids = self.children(cur)
                if not kids:
                    break
                cur = kids[-1]
            else:
                break
        return cur

    def wide_long_type(self, expr):
        """The canonical type of expr when it is a long, unsigned long or pointer that is 8 bytes wide, else None."""
        t = self.c.clang_getCanonicalType(self.c.clang_getCursorType(expr))
        if t.kind in LONG_KINDS or t.kind == T_POINTER:
            if self.c.clang_Type_getSizeOf(t) == 8:
                return t
        return None

    def visit(self, cur):
        k = self.c.clang_getCursorKind(cur)
        if k == base.K_CALL and self.spelling(cur) in SIZE_BASED:
            # pcompat.h's reference-returning forms: [callee, object, index]; HIxxx pass a non-literal (sizeof-derived) index
            kids = self.children(cur)
            if len(kids) < 3 or self.is_plain_literal(kids[2]):
                return
            t = self.wide_long_type(self.strip(kids[1]))
            if t is not None:
                self.report("HIGH_PART", cur, self.spelling(cur), self.type_spelling(t), 8, 4,
                            "macro derives the top part from sizeof(%s)" % self.type_spelling(t))
        elif k == base.K_BINARY:
            # q_shared.h's forms: ((part *)&(x)) + (sizeof(x) / sizeof(part) - 1), the address of the top part of x
            kids = self.children(cur)
            if len(kids) != 2:
                return
            lhs = self.unparen(kids[0])
            if self.c.clang_getCursorKind(lhs) != base.K_CSTYLECAST:
                return
            ptr = self.c.clang_getCanonicalType(self.c.clang_getCursorType(lhs))
            if ptr.kind != T_POINTER:
                return
            part = self.c.clang_Type_getSizeOf(self.c.clang_getPointeeType(ptr))
            cast_kids = self.children(lhs)
            if part <= 0 or not cast_kids:
                return
            addr = self.unparen(cast_kids[-1])
            if self.c.clang_getCursorKind(addr) != base.K_UNARY:
                return
            addr_type = self.c.clang_getCanonicalType(self.c.clang_getCursorType(addr))
            operand = self.children(addr)
            if addr_type.kind != T_POINTER or not operand or self.is_plain_literal(kids[1]):
                return
            t = self.wide_long_type(self.strip(operand[0]))
            index = self.const_int(kids[1])
            if t is not None and index is not None and (index + 1) * part == 8:
                self.report("HIGH_PART", cur, "HIGH_IND", self.type_spelling(t), 8, 4,
                            "macro derives the top part from sizeof(%s)" % self.type_spelling(t))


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
        aud = WidthMacroAuditor(clang)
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
        print(f'{f["file"]}:{f["line"]}: {f["kind"]} {f["call"]} on {f["type"]} ({f["sizeof"]} bytes): {f["note"]}')
    if args.json:
        with open(args.json, "w") as fh:
            json.dump(findings, fh, indent=1)
    print(f"{len(findings)} findings in {len(units)} units")
    return 1 if findings else 0


if __name__ == "__main__":
    sys.exit(main())
