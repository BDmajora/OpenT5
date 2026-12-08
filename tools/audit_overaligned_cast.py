#!/usr/bin/env python3
"""AST audit for casts that promise more alignment than the memory has (64-bit port).

The decompile views float arrays as SIMD values: `quat = *(float4 *)modelSurf->placement.base.quat;`. float4,
phys_vec3, phys_mat44 and __m128 require 16-byte alignment, and a compiler may use aligned SSE moves for them. The
executable got away with it where the 32-bit layout happened to put the field on a 16-byte boundary; the 64-bit
layout moves it (GfxModelRigidSurface::placement went to offset 0x28), and `movdqa` then faults. GCC did exactly that
in R_GetWorldMatrixForModelSurf, crashing every map during the sun shadow pass.

  OVERALIGNED_CAST   a pointer or reference cast whose target needs 16 bytes or more while the source type
                     guarantees less (float *, a float[4] member, a struct with 4 or 8 byte alignment)

A cast from a base class to a class derived from it is not reported either (the object already has that type), nor
from a struct to one that begins with it.

Sources typed void * or char * are not reported: they are untyped storage (allocator results, byte cursors) whose
alignment the type system says nothing about.

The fix is to copy through an unaligned load (memcpy, _mm_loadu_ps) or to give the source the alignment it needs. A
cast whose source is known to be aligned for a reason the types do not show is marked `// audit:align-ok <reason>`.

  python3 tools/audit_overaligned_cast.py [--filter src/cgame] [--json out.json] [--config debug] [--file a.cpp]
Exit code 1 when anything is reported.
"""
import argparse
import ctypes
import json
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import audit_size_literals as base  # noqa: E402
from audit_size_literals import CHILD_CONTINUE, CHILD_RECURSE, T_POINTER, T_RECORD, T_VOID, VISITOR, ROOT, RESOURCE_DIR, posix_build  # noqa: E402

T_LVALUEREFERENCE = 103
T_RVALUEREFERENCE = 104
T_VECTOR = 113
CHAR_KINDS = (4, 5, 13, 14)  # Char_U, UChar, Char_S, SChar
K_CASTS = (base.K_CSTYLECAST, base.K_CXX_STATIC_CAST, base.K_CXX_REINTERPRET_CAST, base.K_CXX_FUNCTIONAL_CAST)
NEEDED = 16
K_BASE_SPECIFIER = 44
K_FIELD_DECL = 6


class AlignAuditor(base.Auditor):
    def derives_from(self, record, ancestor, depth=0):
        """True when `record` has `ancestor` as a direct or indirect C++ base class."""
        decl = self.c.clang_getTypeDeclaration(record)
        definition = self.c.clang_getCursorDefinition(decl)
        if not self.c.clang_Cursor_isNull(definition):
            decl = definition
        want = self.type_spelling(ancestor).replace("const ", "")
        for child in self.children(decl):
            if self.c.clang_getCursorKind(child) != K_BASE_SPECIFIER:
                continue
            parent = self.c.clang_getCanonicalType(self.c.clang_getCursorType(child))
            if self.type_spelling(parent) == want or (depth < 8 and self.derives_from(parent, ancestor, depth + 1)):
                return True
        return False

    def starts_with(self, record, head):
        """True when `record`'s first member is a `head`: C-style inheritance, so head * -> record * is a downcast."""
        decl = self.c.clang_getTypeDeclaration(record)
        definition = self.c.clang_getCursorDefinition(decl)
        if not self.c.clang_Cursor_isNull(definition):
            decl = definition
        for child in self.children(decl):
            if self.c.clang_getCursorKind(child) == K_FIELD_DECL:
                first = self.c.clang_getCanonicalType(self.c.clang_getCursorType(child))
                return self.type_spelling(first) == self.type_spelling(head).replace("const ", "")
        return False

    def operand(self, cast_cur):
        kids = self.children(cast_cur)
        if not kids:
            return None
        e = kids[-1]
        # parentheses and implicit conversions (array decay included) keep the source's type information underneath
        for _ in range(16):
            if self.c.clang_getCursorKind(e) not in (base.K_PAREN, base.K_UNEXPOSED_EXPR):
                break
            inner = self.children(e)
            if len(inner) != 1:
                break
            e = inner[0]
        return e

    def visit(self, cur):
        if self.c.clang_getCursorKind(cur) not in K_CASTS:
            return
        target = self.c.clang_getCanonicalType(self.c.clang_getCursorType(cur))
        if target.kind == T_POINTER:
            to = self.c.clang_getCanonicalType(self.c.clang_getPointeeType(target))
            by_reference = False
        else:
            # reinterpret_cast<float4 &>(x): the cursor's type is the referenced type, a glvalue
            if self.c.clang_getCursorKind(cur) != base.K_CXX_REINTERPRET_CAST or target.kind not in (T_RECORD, T_VECTOR):
                return
            to = target
            by_reference = True
        need = self.c.clang_Type_getAlignOf(to)
        if need < NEEDED:
            return
        e = self.operand(cur)
        if e is None:
            return
        source = self.c.clang_getCanonicalType(self.c.clang_getCursorType(e))
        if source.kind == T_POINTER:
            have_type = self.c.clang_getCanonicalType(self.c.clang_getPointeeType(source))
        elif source.kind in (base.T_CONSTARRAY, base.T_INCOMPLETEARRAY):
            have_type = self.c.clang_getCanonicalType(self.c.clang_getArrayElementType(source))
        elif by_reference:
            have_type = source
        else:
            return  # an integer being turned into an address: audit_int2ptr's business
        while have_type.kind in (base.T_CONSTARRAY, base.T_INCOMPLETEARRAY):
            have_type = self.c.clang_getCanonicalType(self.c.clang_getArrayElementType(have_type))
        if have_type.kind == T_VOID or have_type.kind in CHAR_KINDS:
            return
        have = self.c.clang_Type_getAlignOf(have_type)
        if have < 0 or have >= need:
            return
        # a downcast names the object's real type, whose alignment its allocation had to provide
        if have_type.kind == T_RECORD and to.kind == T_RECORD and (self.derives_from(to, have_type)
                                                                     or self.starts_with(to, have_type)):
            return
        path, line = self.location(cur)
        if path and "audit:align-ok" in self.source_line(path, line):
            return
        self.report("OVERALIGNED_CAST", cur, "cast", self.type_spelling(to), need, have,
                    "%s needs %d byte alignment, %s only has %d" % (self.type_spelling(to), need,
                                                                     self.type_spelling(have_type), have))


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
        aud = AlignAuditor(clang)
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
                seen.setdefault((f["file"], f["line"], f["type"], f["note"]), f)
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
