#!/usr/bin/env python3
"""AST audit for subscripts that step past the structure a pointer was taken from (64-bit port).

The decompile reaches the fields that follow a structure in its parent as `p[1].field`, where p was set to the address of a
member (`asset = &pool[j].entry.asset; ... asset[1].type`). That arithmetic is only right while sizeof(*p) matches the
original's: in the 32-bit executable XAsset was 8 bytes, so asset[1] was the next four fields of the entry. Here XAsset is
16 bytes and asset[1].header lies outside the entry altogether (DB_FreeUnusedResources read the next pool entry's bytes).

  TAIL_SUBSCRIPT   v[k] (k a non-zero constant) where v is a pointer assigned from the address of a member, or &member[k]

A pointer into an array element (`p = &table[i]`, then p[1]) is not reported: only addresses of members of a structure,
and only when the element is itself a structure (a float / int stride is the same at both widths).
The fix is to name the fields through the enclosing structure. A use that is deliberate is marked
`// audit:size-ok <reason>` on its line.

  python3 tools/audit_tail_subscripts.py [--filter src/cgame] [--json out.json] [--config debug] [--file a.cpp]
Exit code 1 when anything is reported.
"""
import argparse
import ctypes
import json
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import audit_size_literals as base  # noqa: E402
from audit_size_literals import CHILD_CONTINUE, CHILD_RECURSE, VISITOR, ROOT, RESOURCE_DIR, posix_build  # noqa: E402

K_VAR_DECL = 9
K_MEMBER_REF = 102
BINOP_ASSIGN = 22
UNOP_ADDR_OF = 5
FUNCTION_KINDS = (base.K_FUNCTION_DECL, base.K_CXXMETHOD, base.K_CONSTRUCTOR)


class TailSubscriptAuditor(base.Auditor):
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

    def is_member_address(self, expr):
        """True for &a.b / &a->b: the address of a member, which is not an element of an array."""
        e = self.unparen(expr)
        if self.c.clang_getCursorKind(e) != base.K_UNARY or self.c.clang_getCursorUnaryOperatorKind(e) != UNOP_ADDR_OF:
            return False
        kids = self.children(e)
        return bool(kids) and self.c.clang_getCursorKind(self.unparen(kids[0])) == K_MEMBER_REF

    def var_key(self, ref):
        """A stable identity for the variable a DeclRefExpr names (its declaration's location)."""
        decl = self.c.clang_getCursorReferenced(ref)
        if self.c.clang_getCursorKind(decl) not in (K_VAR_DECL, 10):  # VarDecl, ParmDecl
            return None
        return self.location(decl) + (self.spelling(decl),)

    def descendants(self, cur):
        out = []

        def cb(child, parent, data):
            out.append(child)
            self.c.clang_visitChildren(child, VISITOR(cb), None)
            return CHILD_CONTINUE

        self.c.clang_visitChildren(cur, VISITOR(cb), None)
        return out

    def check_function(self, fn):
        nodes = self.descendants(fn)
        member_vars = set()
        for n in nodes:  # pass 1: variables that hold the address of a member
            k = self.c.clang_getCursorKind(n)
            if k == K_VAR_DECL:
                kids = self.children(n)
                if kids and self.is_member_address(kids[-1]):
                    member_vars.add(self.location(n) + (self.spelling(n),))
            elif k == base.K_BINARY and self.c.clang_getCursorBinaryOperatorKind(n) == BINOP_ASSIGN:
                kids = self.children(n)
                if len(kids) == 2 and self.is_member_address(kids[1]):
                    lhs = self.unparen(kids[0])
                    if self.c.clang_getCursorKind(lhs) == base.K_DECL_REF:
                        key = self.var_key(lhs)
                        if key:
                            member_vars.add(key)
        for n in nodes:  # pass 2: constant non-zero subscripts through them
            if self.c.clang_getCursorKind(n) != base.K_ARRAY_SUBSCRIPT:
                continue
            kids = self.children(n)
            if len(kids) != 2:
                continue
            index = self.const_int(kids[1])
            if not index:
                continue
            target = self.unparen(kids[0])
            hit = None
            if self.is_member_address(target):
                hit = "&member"
            elif self.c.clang_getCursorKind(target) == base.K_DECL_REF:
                key = self.var_key(target)
                if key and key in member_vars:
                    hit = self.spelling(target)
            if hit:
                t = self.c.clang_getCanonicalType(self.c.clang_getCursorType(n))
                if t.kind != base.T_RECORD:
                    continue  # scalars (float *p = &v.x; p[1]) keep their size: the stride is the same at both widths
                self.report("TAIL_SUBSCRIPT", n, hit + "[%d]" % index, self.type_spelling(t), self.c.clang_Type_getSizeOf(t), index,
                            "steps past the member the pointer was taken from")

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
        clang.clang_getCursorUnaryOperatorKind.restype = ctypes.c_int
        clang.clang_getCursorUnaryOperatorKind.argtypes = [base.CXCursor]
        aud = TailSubscriptAuditor(clang)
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
        print(f'{f["file"]}:{f["line"]}: {f["kind"]} {f["call"]} reads {f["type"]} ({f["sizeof"]} bytes): {f["note"]}')
    if args.json:
        with open(args.json, "w") as fh:
            json.dump(findings, fh, indent=1)
    print(f"{len(findings)} findings in {len(units)} units")
    return 1 if findings else 0


if __name__ == "__main__":
    sys.exit(main())
