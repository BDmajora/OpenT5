#!/usr/bin/env python3
"""AST audit for raw byte-offset accesses into structures (64-bit port).

The decompiled sources reach into structures with offsets taken from the original 32-bit x86 (MSVC) layout:

    if ( ((*((unsigned int *)cent + 201) >> 1) & 1) != 0 )     // centity_s byte 804: a bitfield word in the exe
    entityNum = *((unsigned __int16 *)model + 3) - 1;           // DObj byte 6
    v = *(float *)((char *)ent + 226);

They compile on every target and silently read the wrong member as soon as an earlier pointer makes the layout differ
(64-bit). This tool parses every translation unit twice, once natively and once with the 32-bit MSVC-compatible
layout the offsets came from (-m32 -malign-double -mms-bitfields, the same recipe as tools/layout32.py), finds
accesses of the form `*(T *)((char *)p + N)`, `*((T *)p + N)` and `((T *)p)[N]` where p points to a structure, and
compares which members the access covers in each layout. A mismatch is a defect: it reports the member the original
meant and the member that is read now, plus the offsetof() expression to use instead.

  python3 tools/audit_raw_offsets.py                        # whole project
  python3 tools/audit_raw_offsets.py --filter src/cgame     # some units
  python3 tools/audit_raw_offsets.py --json out.json

Exit code 1 while findings remain.
"""
import argparse
import ctypes
import json
import os
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.path.join(ROOT, "tools"))
import audit_size_literals as base  # noqa: E402  (libclang bindings, project flags, auditor helpers)
import layout32  # noqa: E402  (32-bit MSVC-compatible flag recipe)
import posix_build  # noqa: E402

CXCursor, CXType, VISITOR = base.CXCursor, base.CXType, base.VISITOR
T_POINTER, T_RECORD = base.T_POINTER, base.T_RECORD
T_CONSTARRAY, T_INCOMPLETEARRAY = base.T_CONSTARRAY, base.T_INCOMPLETEARRAY
CHILD_RECURSE, CHILD_CONTINUE = base.CHILD_RECURSE, base.CHILD_CONTINUE
K_FIELD = 6
K_STRUCT, K_UNION = 2, 3


def setup(lib):
    lib.clang_getCursorBinaryOperatorKind.restype = ctypes.c_int
    lib.clang_getCursorBinaryOperatorKind.argtypes = [CXCursor]
    lib.clang_getBinaryOperatorKindSpelling.restype = base.CXString
    lib.clang_getBinaryOperatorKindSpelling.argtypes = [ctypes.c_int]
    lib.clang_getCursorUnaryOperatorKind.restype = ctypes.c_int
    lib.clang_getCursorUnaryOperatorKind.argtypes = [CXCursor]
    lib.clang_getUnaryOperatorKindSpelling.restype = base.CXString
    lib.clang_getUnaryOperatorKindSpelling.argtypes = [ctypes.c_int]
    lib.clang_Cursor_getOffsetOfField.restype = ctypes.c_longlong
    lib.clang_Cursor_getOffsetOfField.argtypes = [CXCursor]
    lib.clang_Cursor_isBitField.restype = ctypes.c_uint
    lib.clang_Cursor_isBitField.argtypes = [CXCursor]
    lib.clang_getFieldDeclBitWidth.restype = ctypes.c_int
    lib.clang_getFieldDeclBitWidth.argtypes = [CXCursor]
    lib.clang_getArraySize.restype = ctypes.c_longlong
    lib.clang_getArraySize.argtypes = [CXType]
    lib.clang_Cursor_isAnonymous.restype = ctypes.c_uint
    lib.clang_Cursor_isAnonymous.argtypes = [CXCursor]
    lib.clang_isCursorDefinition.restype = ctypes.c_uint
    lib.clang_isCursorDefinition.argtypes = [CXCursor]


class Layouts:
    """Leaf members (offset, size, path) of record types for one translation unit."""

    def __init__(self, aud):
        self.aud = aud
        self.c = aud.c
        self.cache = {}

    def leaves_of(self, rtype, depth=0):
        key = self.aud.type_spelling(rtype)
        if key in self.cache:
            return self.cache[key]
        out = []
        self.cache[key] = out
        decl = self.c.clang_getTypeDeclaration(rtype)
        definition = self.c.clang_getCursorDefinition(decl)
        if not self.c.clang_Cursor_isNull(definition):
            decl = definition
        self._collect(decl, 0, "", out, depth)
        return out

    def _collect(self, decl, base_off, prefix, out, depth):
        if depth > 6:
            return
        for f in self.aud.children(decl):
            kind = self.c.clang_getCursorKind(f)
            if kind == 5:  # base class
                bt = self.c.clang_getCanonicalType(self.c.clang_getCursorType(f))
                if bt.kind == T_RECORD:
                    self._collect(self._definition(bt), base_off, prefix, out, depth + 1)
                continue
            if kind != K_FIELD:
                continue
            name = self.aud.spelling(f)
            ft = self.c.clang_getCanonicalType(self.c.clang_getCursorType(f))
            bit = self.c.clang_Cursor_getOffsetOfField(f)
            if bit < 0:
                continue
            off = base_off + bit // 8
            if self.c.clang_Cursor_isBitField(f):
                width = max(1, self.c.clang_getFieldDeclBitWidth(f))
                out.append((off, max(1, (bit % 8 + width + 7) // 8), prefix + name))
                continue
            size = self.c.clang_Type_getSizeOf(ft)
            if size < 0:
                continue
            elem = ft
            if ft.kind in (T_CONSTARRAY, T_INCOMPLETEARRAY):
                elem = self.c.clang_getCanonicalType(self.c.clang_getArrayElementType(ft))
            path = prefix + name if name else prefix
            if elem.kind == T_RECORD and ft.kind == T_RECORD and depth < 6:
                # descend into nested structs/unions (also anonymous ones, whose members belong to this record)
                sub_prefix = (path + ".") if name else prefix
                self._collect(self._definition(ft), off, sub_prefix, out, depth + 1)
            else:
                out.append((off, max(1, size), path))

    def _definition(self, t):
        decl = self.c.clang_getTypeDeclaration(t)
        d = self.c.clang_getCursorDefinition(decl)
        return decl if self.c.clang_Cursor_isNull(d) else d

    def covering(self, rtype, off, size):
        """Paths of the leaf members overlapping [off, off+size)."""
        paths = []
        for lo, sz, path in self.leaves_of(rtype):
            if lo < off + size and off < lo + sz:
                paths.append(path)
        return sorted(set(paths))

    def offset_of(self, rtype, path):
        for lo, sz, p in self.leaves_of(rtype):
            if p == path:
                return lo
        return None


class RawFinder:
    # CXBinaryOperator_Add / CXUnaryOperator_Deref (libclang Index.h); verified against the spelling functions below
    ADD = 6
    DEREF = 6

    def __init__(self, aud):
        self.aud = aud
        self.c = aud.c
        self.accesses = []  # (file, line, record type, offset, size, access type spelling)
        add = (self.c.clang_getCString(self.c.clang_getBinaryOperatorKindSpelling(RawFinder.ADD)) or b"").decode()
        deref = (self.c.clang_getCString(self.c.clang_getUnaryOperatorKindSpelling(RawFinder.DEREF)) or b"").decode()
        if add != "+" or deref != "*":
            raise RuntimeError("unexpected libclang operator enumeration: %r %r" % (add, deref))

    def strip_parens(self, cur):
        for _ in range(16):
            k = self.c.clang_getCursorKind(cur)
            if k in (base.K_PAREN, base.K_UNEXPOSED_EXPR):
                kids = self.aud.children(cur)
                if not kids:
                    return cur
                cur = kids[-1]
                continue
            return cur
        return cur

    def pointer_base(self, expr):
        """Peel casts: the underlying expression and its type when it points to a structure."""
        e = self.strip_parens(expr)
        for _ in range(8):
            k = self.c.clang_getCursorKind(e)
            if k in (base.K_CSTYLECAST, base.K_CXX_STATIC_CAST, base.K_CXX_REINTERPRET_CAST):
                kids = self.aud.children(e)
                e = self.strip_parens(kids[-1]) if kids else e
                continue
            break
        t = self.c.clang_getCanonicalType(self.c.clang_getCursorType(e))
        if t.kind == T_POINTER:
            pt = self.c.clang_getCanonicalType(self.c.clang_getPointeeType(t))
            if pt.kind == T_RECORD:
                return e, pt
        return e, None

    def add_site(self, cur, rec, byte_off, size, access_t):
        f, line = self.aud.location(cur)
        if not f or byte_off < 0:
            return
        self.accesses.append((f, line, rec, byte_off, size, self.aud.type_spelling(access_t)))

    def visit(self, cur):
        k = self.c.clang_getCursorKind(cur)
        if k == base.K_UNARY and self.c.clang_getCursorUnaryOperatorKind(cur) == RawFinder.DEREF:
            kids = self.aud.children(cur)
            if len(kids) == 1:
                self.deref(cur, kids[0])
        elif k == base.K_ARRAY_SUBSCRIPT:
            kids = self.aud.children(cur)
            if len(kids) == 2:
                self.subscript(cur, kids[0], kids[1])

    def deref(self, cur, operand):
        e = self.strip_parens(operand)
        # peel one explicit cast: *(T *)( ... + N )
        k = self.c.clang_getCursorKind(e)
        if k in (base.K_CSTYLECAST, base.K_CXX_STATIC_CAST, base.K_CXX_REINTERPRET_CAST):
            kids = self.aud.children(e)
            if kids:
                e = self.strip_parens(kids[-1])
        if self.c.clang_getCursorKind(e) != base.K_BINARY or self.c.clang_getCursorBinaryOperatorKind(e) != RawFinder.ADD:
            return
        kids = self.aud.children(e)
        if len(kids) != 2:
            return
        lhs, rhs = kids
        n = self.aud.const_int(rhs)
        if n is None:
            return
        lhs_t = self.c.clang_getCanonicalType(self.c.clang_getCursorType(lhs))
        if lhs_t.kind != T_POINTER:
            return
        scale = self.c.clang_Type_getSizeOf(self.c.clang_getPointeeType(lhs_t))
        if scale <= 0:
            return
        _, rec = self.pointer_base(lhs)
        if rec is None:
            return
        access_t = self.c.clang_getCursorType(cur)
        size = self.c.clang_Type_getSizeOf(self.c.clang_getCanonicalType(access_t))
        if size <= 0:
            return
        self.add_site(cur, rec, n * scale, size, access_t)

    def subscript(self, cur, base_expr, index):
        n = self.aud.const_int(index)
        if n is None:
            return
        b = self.strip_parens(base_expr)
        if self.c.clang_getCursorKind(b) not in (base.K_CSTYLECAST, base.K_CXX_REINTERPRET_CAST):
            return  # only explicit retyping of a structure pointer is a raw access
        t = self.c.clang_getCanonicalType(self.c.clang_getCursorType(b))
        if t.kind != T_POINTER:
            return
        scale = self.c.clang_Type_getSizeOf(self.c.clang_getPointeeType(t))
        _, rec = self.pointer_base(b)
        if rec is None or scale <= 0:
            return
        access_t = self.c.clang_getCursorType(cur)
        size = self.c.clang_Type_getSizeOf(self.c.clang_getCanonicalType(access_t))
        if size <= 0:
            return
        self.add_site(cur, rec, n * scale, size, access_t)


def parse_args(is32):
    if is32:
        args = [a for a in layout32.flags() if a not in ("-fsyntax-only", "-Xclang", "-fdump-record-layouts", "-fdump-record-layouts-complete")]
        args = [a for a in args]
        args += ["-resource-dir", base.RESOURCE_DIR]
    else:
        args = ["-std=gnu++20", "-include", "src/platform/pcompat.h", "-fno-strict-aliasing", "-fwrapv", "-Wno-everything",
                "-Wno-c++11-narrowing", "-fno-ms-extensions", "-resource-dir", base.RESOURCE_DIR]
        args += ["-D" + d for d in posix_build.DEFINES]
        args += ["-I" + i for i in posix_build.INCLUDES]
        args += posix_build.SDL_CFLAGS
    return args


def parse(lib, idx, unit, is32):
    args = parse_args(is32)
    arr = (ctypes.c_char_p * len(args))(*[a.encode() for a in args])
    return lib.clang_parseTranslationUnit(idx, os.path.join(ROOT, unit).encode(), arr, len(args), None, 0, 0x2)


def audit_unit(unit):
    lib = base.load_clang()
    setup(lib)
    os.chdir(ROOT)
    idx = lib.clang_createIndex(0, 0)
    tu = parse(lib, idx, unit, False)
    if not tu:
        return unit, []
    aud = base.Auditor(lib)
    finder = RawFinder(aud)
    project = [os.path.join(ROOT, d) + os.sep for d in ("src", "tl", "DemonWare")]
    project.append(os.path.dirname(os.path.join(ROOT, unit)) + os.sep)  # an explicitly named file (--file)
    root_cursor = lib.clang_getTranslationUnitCursor(tu)

    def walk(cur, parent, data):
        f, _ = aud.location(cur)
        if f and any(f.startswith(p) for p in project):
            try:
                finder.visit(cur)
            except Exception:
                pass
            return CHILD_RECURSE
        return CHILD_RECURSE if f == "" else CHILD_CONTINUE

    lib.clang_visitChildren(root_cursor, VISITOR(walk), None)
    native_layouts = Layouts(aud)
    sites = list(finder.accesses)
    findings = []
    if sites:
        # native leaf sets
        native = {}
        for (f, line, rec, off, size, tname) in sites:
            native[(f, line, off)] = (native_layouts.covering(rec, off, size), aud.type_spelling(rec))
        # 32-bit layout of the same records, from a second parse of this unit
        idx32 = lib.clang_createIndex(0, 0)
        tu32 = parse(lib, idx32, unit, True)
        recs32 = {}
        if tu32:
            aud32 = base.Auditor(lib)
            layouts32 = Layouts(aud32)

            def collect(cur, parent, data):
                k = lib.clang_getCursorKind(cur)
                if k in (K_STRUCT, K_UNION) and lib.clang_isCursorDefinition(cur):
                    name = aud32.type_spelling(lib.clang_getCursorType(cur))
                    if name and name not in recs32:
                        recs32[name] = lib.clang_getCursorType(cur)
                f, _ = aud32.location(cur)
                if f == "" or any(f.startswith(p) for p in project):
                    return CHILD_RECURSE
                return CHILD_CONTINUE

            lib.clang_visitChildren(lib.clang_getTranslationUnitCursor(tu32), VISITOR(collect), None)
            for (f, line, rec, off, size, tname) in sites:
                rname = aud.type_spelling(rec)
                if rname not in recs32:
                    continue
                old = layouts32.covering(recs32[rname], off, size)
                new, _ = native[(f, line, off)]
                if not old:
                    continue  # the offset names nothing in the original layout: not a structure access
                if old != new:
                    primary = old[0]
                    findings.append({
                        "file": os.path.relpath(f, ROOT), "line": line, "record": rname, "offset": off, "size": size,
                        "access": tname, "meant": old, "reads": new,
                        "fix": "offsetof(%s, %s)" % (rname.replace("struct ", ""), primary),
                        "native_offset": native_layouts.offset_of(rec, primary),
                    })
            lib.clang_disposeTranslationUnit(tu32)
        lib.clang_disposeIndex(idx32)
    lib.clang_disposeTranslationUnit(tu)
    lib.clang_disposeIndex(idx)
    return unit, findings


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
                seen.setdefault((f["file"], f["line"], f["offset"]), f)
    findings = sorted(seen.values(), key=lambda f: (f["file"], f["line"]))
    for f in findings:
        print("%s:%d: %s +%d (%d bytes as %s): meant %s, reads %s -> %s%s" % (
            f["file"], f["line"], f["record"], f["offset"], f["size"], f["access"], ",".join(f["meant"]) or "?",
            ",".join(f["reads"]) or "(padding/none)", f["fix"],
            " (native byte %d)" % f["native_offset"] if f["native_offset"] is not None else ""))
    if args.json:
        with open(args.json, "w") as fh:
            json.dump(findings, fh, indent=1)
    print("%d findings in %d units" % (len(findings), len(units)))
    return 1 if findings else 0


if __name__ == "__main__":
    sys.exit(main())
