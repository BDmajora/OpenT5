#!/usr/bin/env python3
"""AST audit for raw offsets into a byte buffer that the same function also treats as a structure (64-bit port).

DObjCreateExt received `unsigned __int8 *buf`, cast it to `(DObj *)buf` for the calls it made, and set two fields of the
object by position: `buf[112] = localClientIndex; *((unsigned int *)buf + 29) = 0;`. Those are the byte offsets of
localClientIndex and ikState in the 32-bit DObj. In the native structure offset 112 is some other member and the real field
was never written, so every client DObj carried a garbage local client index (the first crash of the running client).
audit_raw_offsets only sees accesses made through a pointer that is typed as the structure; this one is typed as bytes.

  BYTE_BUFFER_OFFSET   buf[N], *((T *)buf + N), *(T *)(buf + N)   with N a non-zero literal, where buf is a pointer to a byte
                       type and the same function also casts buf to a structure pointer (S *)buf
  LITERAL_STRIDE       (char *)p + L * i,  p = Alloc(L * n)            with L a literal element size, where the same function
                       also casts p to a structure pointer (S *)p and sizeof(S) is not L (DynEnt_LoadDefs sized its
                       definitions as 84 bytes each and stepped through them by 84; the native DynEntityDef is larger)

The fix is to write the field by name through the structure: `((DObj *)buf)->localClientIndex = ...`. A deliberate access
(a header the byte buffer really begins with, at the same offset in both layouts) is marked `// audit:size-ok <reason>`.

  python3 tools/audit_byte_buffer.py [--filter src/cgame] [--json out.json] [--config debug] [--file a.cpp]
Exit code 1 when anything is reported.
"""
import argparse
import ctypes
import json
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import audit_size_literals as base  # noqa: E402
from audit_size_literals import CHILD_CONTINUE, CHILD_RECURSE, T_POINTER, T_RECORD, VISITOR, ROOT, RESOURCE_DIR, posix_build  # noqa: E402

K_VAR_DECL = 9
K_PARM_DECL = 10
BINOP_ADD = 6
# canonical integer kinds one byte wide: Char_U 4, UChar 5, Char_S 13, SChar 14
BYTE_KINDS = {4, 5, 13, 14}
FUNCTION_KINDS = (base.K_FUNCTION_DECL, base.K_CXXMETHOD, base.K_CONSTRUCTOR)


class ByteBufferAuditor(base.Auditor):
    def unparen(self, cur):
        for _ in range(8):
            if self.c.clang_getCursorKind(cur) in (base.K_PAREN, base.K_UNEXPOSED_EXPR):
                kids = self.children(cur)
                if not kids:
                    break
                cur = kids[-1]
            else:
                break
        return cur

    def var_of(self, expr, any_pointer=False):
        """The pointer variable an expression names (looking through casts and parentheses), else None. By default only a pointer
        to a byte type counts; any_pointer accepts any pointer (the result of an allocator is often an int pointer)."""
        e = self.strip(expr)
        if self.c.clang_getCursorKind(e) != base.K_DECL_REF:
            return None
        decl = self.c.clang_getCursorReferenced(e)
        if self.c.clang_getCursorKind(decl) not in (K_VAR_DECL, K_PARM_DECL):
            return None
        t = self.c.clang_getCanonicalType(self.c.clang_getCursorType(decl))
        if t.kind != T_POINTER:
            return None
        if not any_pointer and self.c.clang_getCanonicalType(self.c.clang_getPointeeType(t)).kind not in BYTE_KINDS:
            return None
        return self.location(decl) + (self.spelling(decl),)

    def layout_dependent(self, t, depth=0):
        """True when the type's size or member offsets can differ between the 32-bit and 64-bit builds: it holds a pointer or a
        long, directly, in an array or in a nested record, or is over-aligned. Offsets into a type without any of those
        (FxCurve, Eval, MaterialStateMapRule) are the same in both layouts and are not a port defect."""
        t = self.c.clang_getCanonicalType(t)
        if t.kind in (base.T_CONSTARRAY, base.T_INCOMPLETEARRAY):
            return self.layout_dependent(self.c.clang_getArrayElementType(t), depth)
        if self.c.clang_Type_getAlignOf(t) > 16 or t.kind == T_POINTER or t.kind in (10, 18):
            return True
        if t.kind == T_RECORD and depth < 6:
            found = []

            def cb(child, parent, data):
                if self.c.clang_getCursorKind(child) == 6 and self.layout_dependent(self.c.clang_getCursorType(child), depth + 1):
                    found.append(child)
                return CHILD_CONTINUE

            self.c.clang_visitChildren(self.c.clang_getTypeDeclaration(t), VISITOR(cb), None)
            return bool(found)
        return False

    def literal_factor(self, expr):
        """L when expr is `L * something` (L a plain integer literal, something not constant), else None."""
        e = self.strip(expr)
        if self.c.clang_getCursorKind(e) != base.K_BINARY or self.c.clang_getCursorBinaryOperatorKind(e) != 3:
            return None
        kids = self.children(e)
        if len(kids) != 2:
            return None
        for lit, other in ((kids[0], kids[1]), (kids[1], kids[0])):
            if self.is_plain_literal(lit) and self.const_int(other) is None:
                return self.const_int(lit)
        return None

    def descendants(self, cur):
        out = []

        def cb(child, parent, data):
            out.append(child)
            self.c.clang_visitChildren(child, VISITOR(cb), None)
            return CHILD_CONTINUE

        self.c.clang_visitChildren(cur, VISITOR(cb), None)
        return out

    def check_cast_stride(self, n):
        """(char *)expr + L * i, where expr points to a structure that is not L bytes (the cast hides which structure)."""
        kids = self.children(n)
        if len(kids) != 2:
            return
        stride = self.literal_factor(kids[1])
        if not stride or stride < 8:  # 2 and 4 scale an index to bytes (a dword offset), they are not an element size
            return
        lhs = self.unparen(kids[0])
        if self.c.clang_getCursorKind(lhs) not in (base.K_CSTYLECAST, base.K_CXX_REINTERPRET_CAST, base.K_CXX_STATIC_CAST):
            return
        target = self.c.clang_getCanonicalType(self.c.clang_getCursorType(lhs))
        if target.kind != T_POINTER or self.c.clang_getCanonicalType(self.c.clang_getPointeeType(target)).kind not in BYTE_KINDS:
            return
        inner = self.children(lhs)
        if not inner:
            return
        src = self.c.clang_getCanonicalType(self.c.clang_getCursorType(self.unparen(inner[-1])))
        if src.kind != T_POINTER:
            return
        rec = self.c.clang_getCanonicalType(self.c.clang_getPointeeType(src))
        if rec.kind == T_RECORD and self.layout_dependent(rec):
            native = self.c.clang_Type_getSizeOf(rec)
            if native != stride:
                self.report("LITERAL_STRIDE", n, self.type_spelling(rec), self.type_spelling(rec), native, stride,
                            "steps by %d bytes through a %s of %d bytes" % (stride, self.type_spelling(rec), native))

    def check_function(self, fn):
        nodes = self.descendants(fn)
        for n in nodes:
            if self.c.clang_getCursorKind(n) == base.K_BINARY and self.c.clang_getCursorBinaryOperatorKind(n) == BINOP_ADD:
                self.check_cast_stride(n)
        as_record = {}  # byte-pointer variable -> the structure it is cast to
        for n in nodes:
            if self.c.clang_getCursorKind(n) in (base.K_CSTYLECAST, base.K_CXX_STATIC_CAST, base.K_CXX_REINTERPRET_CAST):
                t = self.c.clang_getCanonicalType(self.c.clang_getCursorType(n))
                if t.kind != T_POINTER:
                    continue
                target = self.c.clang_getCanonicalType(self.c.clang_getPointeeType(t))
                if target.kind != T_RECORD or not self.layout_dependent(target):
                    continue
                kids = self.children(n)
                key = self.var_of(kids[-1], True) if kids else None
                if key:
                    as_record[key] = target
        if not as_record:
            return
        for n in nodes:
            k = self.c.clang_getCursorKind(n)
            if k == base.K_BINARY and self.c.clang_getCursorBinaryOperatorKind(n) == BINOP_ADD:  # (char *)p + L * i
                kids = self.children(n)
                stride = self.literal_factor(kids[1]) if len(kids) == 2 else None
                key = self.var_of(kids[0], True) if stride else None
                if key in as_record and stride > 1:
                    native = self.c.clang_Type_getSizeOf(as_record[key])
                    if native != stride:
                        self.report("LITERAL_STRIDE", n, self.type_spelling(as_record[key]), self.type_spelling(as_record[key]), native, stride,
                                    "steps by %d bytes through a %s of %d bytes" % (stride, self.type_spelling(as_record[key]), native))
            if k == K_VAR_DECL or (k == base.K_BINARY and self.c.clang_getCursorBinaryOperatorKind(n) == 22):  # p = Alloc(L * n)
                kids = self.children(n)
                if k == K_VAR_DECL:
                    var_key = self.location(n) + (self.spelling(n),)
                    rhs = kids[-1] if kids else None
                else:
                    var_key = self.var_of(kids[0], True) if len(kids) == 2 else None
                    rhs = kids[1] if len(kids) == 2 else None
                if rhs is not None and var_key in as_record:
                    call = self.strip(rhs)
                    if self.c.clang_getCursorKind(call) == base.K_CALL and self.spelling(call) in base.ALLOC_CALLS:
                        size_idx = base.ALLOC_CALLS[self.spelling(call)]
                        if size_idx is not None and self.c.clang_Cursor_getNumArguments(call) > size_idx:
                            stride = self.literal_factor(self.c.clang_Cursor_getArgument(call, size_idx))
                            native = self.c.clang_Type_getSizeOf(as_record[var_key])
                            if stride and stride > 1 and native != stride:
                                self.report("LITERAL_STRIDE", call, self.spelling(call), self.type_spelling(as_record[var_key]), native, stride,
                                            "allocates %d bytes an element for a %s of %d bytes" % (stride, self.type_spelling(as_record[var_key]), native))
            key = index = None
            if k == base.K_ARRAY_SUBSCRIPT:  # buf[N]
                kids = self.children(n)
                if len(kids) == 2 and self.is_plain_literal(kids[1]):
                    key, index = self.var_of(kids[0]), self.const_int(kids[1])
            elif k == base.K_BINARY and self.c.clang_getCursorBinaryOperatorKind(n) == BINOP_ADD:  # (T *)buf + N, buf + N
                kids = self.children(n)
                if len(kids) == 2 and self.is_plain_literal(kids[1]):  # sizeof(S) is the native size, not a stale offset
                    key, index = self.var_of(kids[0]), self.const_int(kids[1])
            if key in as_record and index:
                self.report("BYTE_BUFFER_OFFSET", n, self.type_spelling(as_record[key]), self.type_spelling(as_record[key]),
                            self.c.clang_Type_getSizeOf(as_record[key]), index,
                            "offset %d into a byte buffer that is also used as a %s" % (index, self.type_spelling(as_record[key])))

    def visit(self, cur):
        if self.c.clang_getCursorKind(cur) in FUNCTION_KINDS and self.c.clang_isCursorDefinition(cur):
            self.check_function(cur)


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
        clang.clang_getCursorBinaryOperatorKind.restype = ctypes.c_int
        clang.clang_getCursorBinaryOperatorKind.argtypes = [base.CXCursor]
        aud = ByteBufferAuditor(clang)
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
        print(f'{f["file"]}:{f["line"]}: {f["kind"]} {f["note"]}')
    if args.json:
        with open(args.json, "w") as fh:
            json.dump(findings, fh, indent=1)
    print(f"{len(findings)} findings in {len(units)} units")
    return 1 if findings else 0


if __name__ == "__main__":
    sys.exit(main())
