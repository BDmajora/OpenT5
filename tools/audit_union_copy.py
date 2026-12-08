#!/usr/bin/env python3
"""AST audit for assignments that copy one member of a union that also holds a pointer (64-bit port).

A decompiled value type such as the script parser's sval_u or the dvar DvarValue is a union of an int, a float and a
pointer. Copying `a.stringValue = b.stringValue` between two of them moves 32 bits: harmless when the union was 4 bytes, but
with an 8-byte pointer member the upper half of a node pointer is dropped (the bison default action in cscr_yacc.cpp did
this, so every script that used a pass-through grammar rule crashed in ScriptCompile).

  UNION_NARROW_CONVERSION   (int)u, int i = u  where u is a pointer-sized value union with a pointer member and the conversion is the
                       union's own `operator int()` (it returns the int member: the pointer is lost). AddOperandToStack
                       copied every operand through (int)data->internals, so a string operand arrived as half a pointer.
  UNION_PARTIAL_COPY   a.m = b.n   where a.m and b.n are narrow (under 8 bytes) members of pointer-sized (8 byte) unions that hold
                       a pointer, whether the unions are the same type (to.stringValue = from.stringValue) or two different
                       ones (entry->u.next = value->u.intValue)

The fix is to copy the whole union (a = b). Only pointer-sized unions are examined: they were 4 bytes in the 32-bit executable, so a copy through one 32-bit member
was a whole-value copy there. (Unions made larger by a vector member, like DvarValue, were never copied that way.)
A copy of the narrow member that is deliberate (the value is known to be an integer
there) is marked `// audit:size-ok <reason>` on its line.

  python3 tools/audit_union_copy.py [--filter src/cgame] [--json out.json] [--config debug] [--file a.cpp]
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

K_MEMBER_REF = 102
K_UNION_DECL = 3
K_FIELD_DECL = 6
BINOP_ASSIGN = 22


class UnionCopyAuditor(base.Auditor):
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

    def union_member(self, expr):
        """(field cursor, union type) when expr is a member access of a union field, else None."""
        e = self.unparen(expr)
        if self.c.clang_getCursorKind(e) != K_MEMBER_REF:
            return None
        field = self.c.clang_getCursorReferenced(e)
        if self.c.clang_getCursorKind(field) != K_FIELD_DECL:
            return None
        owner = self.c.clang_getCursorSemanticParent(field)
        if self.c.clang_getCursorKind(owner) != K_UNION_DECL:
            return None
        return field, owner

    def has_pointer_member(self, decl, depth=0):
        """True when the union (or struct) holds a pointer, directly or in a nested record member."""
        found = []

        def cb(child, parent, data):
            if self.c.clang_getCursorKind(child) == K_FIELD_DECL:
                t = self.c.clang_getCanonicalType(self.c.clang_getCursorType(child))
                if t.kind == T_POINTER:
                    found.append(child)
                elif t.kind == base.T_RECORD and depth < 4:
                    inner = self.c.clang_getTypeDeclaration(t)
                    if self.has_pointer_member(inner, depth + 1):
                        found.append(child)
            return CHILD_CONTINUE

        self.c.clang_visitChildren(decl, VISITOR(cb), None)
        return bool(found)

    def visit(self, cur):
        if self.c.clang_getCursorKind(cur) == base.K_CALL:
            name = self.spelling(cur)
            if name.startswith("operator ") and name[9:] in ("int", "float", "unsigned int", "bool", "char", "short"):
                ref = self.c.clang_getCursorReferenced(cur)
                owner = self.c.clang_getCursorSemanticParent(ref)
                if self.c.clang_getCursorKind(owner) == K_UNION_DECL:
                    ut = self.c.clang_getCanonicalType(self.c.clang_getCursorType(owner))
                    if self.c.clang_Type_getSizeOf(ut) == 8 and self.has_pointer_member(owner):
                        self.report("UNION_NARROW_CONVERSION", cur, name, self.type_spelling(ut), 4, 8,
                                    "%s of a %s keeps 4 of its 8 bytes" % (name, self.type_spelling(ut)))
            return
        if self.c.clang_getCursorKind(cur) != base.K_BINARY or self.c.clang_getCursorBinaryOperatorKind(cur) != BINOP_ASSIGN:
            return
        kids = self.children(cur)
        if len(kids) != 2:
            return
        lhs = self.union_member(kids[0])
        rhs = self.union_member(kids[1])
        if lhs is None or rhs is None:
            return
        (lf, lu), (rf, ru) = lhs, rhs
        if self.c.clang_equalCursors(lu, ru) and self.spelling(lf) != self.spelling(rf):
            return  # a conversion between two views of one value (to.v.intValue = from.v.stringValue), not a same-member copy
        # the right-hand side must be a stored value: the int pulled out of a call's result (GetSourceInt(&x).intVal) is not
        e = self.unparen(kids[1])
        base_expr = self.children(e)
        if base_expr and self.c.clang_getCursorKind(self.unparen(base_expr[0])) == base.K_CALL:
            return
        for side, field, owner in (("left", lf, lu), ("right", rf, ru)):
            union_type = self.c.clang_getCanonicalType(self.c.clang_getCursorType(owner))
            member_type = self.c.clang_getCanonicalType(self.c.clang_getCursorType(field))
            size_union = self.c.clang_Type_getSizeOf(union_type)
            size_member = self.c.clang_Type_getSizeOf(member_type)
            if size_union != 8 or size_member <= 0 or size_member >= size_union or not self.has_pointer_member(owner):
                return
        lt = self.c.clang_getCanonicalType(self.c.clang_getCursorType(lu))
        self.report("UNION_PARTIAL_COPY", cur, self.spelling(lf), self.type_spelling(lt), 4, 8,
                    "copies %s.%s from %s.%s: 4 of the 8 bytes" % (self.type_spelling(lt), self.spelling(lf),
                                                                     self.type_spelling(self.c.clang_getCursorType(ru)), self.spelling(rf)))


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
        clang.clang_getCursorSemanticParent.restype = base.CXCursor
        clang.clang_getCursorSemanticParent.argtypes = [base.CXCursor]
        clang.clang_equalCursors.restype = ctypes.c_uint
        clang.clang_equalCursors.argtypes = [base.CXCursor, base.CXCursor]
        clang.clang_getCursorReferenced.restype = base.CXCursor
        clang.clang_getCursorReferenced.argtypes = [base.CXCursor]
        clang.clang_getCursorBinaryOperatorKind.restype = ctypes.c_int
        clang.clang_getCursorBinaryOperatorKind.argtypes = [base.CXCursor]
        aud = UnionCopyAuditor(clang)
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
