#!/usr/bin/env python3
"""AST audit for hard-coded element sizes in pointer-difference index arithmetic (64-bit port).

Hex-Rays writes "index of an element inside an array" as a byte difference scaled by the element size it saw in the
32-bit executable:

    index = ((char *)block - (char *)leafs) / 8;      // sizeof(element) was 8 there
    hint  = ((char *)prim->tree - (char *)cm.brushes) / 96;   // sizeof(cbrush_t) was 96 there, 104 on 64-bit

On a 64-bit build an element that contains a pointer is larger, so the quotient is a wrong index (or not an integer
at all). Nothing about it is a compile diagnostic. This tool parses every translation unit with libclang (the same
ctypes bindings as audit_size_literals.py) and reports a division or right shift whose dividend is a difference of
two pointers and whose divisor (or 1 << shift) is a plain literal different from the native sizeof of the element
the pointers address.

  PTRDIFF   literal scale != sizeof(element)

  python3 tools/audit_ptrdiff_scale.py [--filter src/cgame] [--json out.json] [--config debug] [--file a.cpp]

A site that is deliberately a granularity (a handle stored as offset/4, a 2-byte offset unit) carries
`// audit:size-ok <reason>` on its line and is not reported. Exit code 1 when anything is reported.
"""
import argparse
import ctypes
import json
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import audit_size_literals as base  # noqa: E402  (libclang bindings, Auditor helpers, project include paths)
from audit_size_literals import (CHILD_CONTINUE, CHILD_RECURSE, K_BINARY, K_PAREN, K_UNEXPOSED_EXPR, T_CONSTARRAY,  # noqa: E402
                                 T_INCOMPLETEARRAY, T_POINTER, T_RECORD, T_VOID, VISITOR, ROOT, RESOURCE_DIR, posix_build)

# CXBinaryOperatorKind (the sibling tools verified Mul = 3 and Add = 6 against libclang 22)
OP_DIV, OP_SUB, OP_SHR = 4, 7, 9


class PtrdiffAuditor(base.Auditor):
    def is_byte_pointer(self, expr):
        """True when the expression, as written (casts to char * kept), is a pointer to a one-byte type or void."""
        e = expr
        for _ in range(8):  # only look through parentheses and implicit wrappers: an explicit (char *) cast is what we want
            if self.c.clang_getCursorKind(e) in (K_PAREN, K_UNEXPOSED_EXPR):
                kids = self.children(e)
                if not kids:
                    break
                e = kids[-1]
            else:
                break
        t = self.c.clang_getCanonicalType(self.c.clang_getCursorType(e))
        if t.kind != T_POINTER:
            return False
        pointee = self.c.clang_getCanonicalType(self.c.clang_getPointeeType(t))
        return pointee.kind == T_VOID or self.c.clang_Type_getSizeOf(pointee) == 1

    def element_of(self, expr):
        """Canonical element type addressed by a pointer or array expression, looking through the (char *) casts."""
        e = self.strip(expr)
        t = self.c.clang_getCanonicalType(self.c.clang_getCursorType(e))
        if t.kind == T_POINTER:
            return self.c.clang_getCanonicalType(self.c.clang_getPointeeType(t))
        if t.kind in (T_CONSTARRAY, T_INCOMPLETEARRAY):
            return self.c.clang_getCanonicalType(self.c.clang_getArrayElementType(t))
        return None

    def visit(self, cur):
        if self.c.clang_getCursorKind(cur) != K_BINARY:
            return
        op = self.c.clang_getCursorBinaryOperatorKind(cur)
        if op not in (OP_DIV, OP_SHR):
            return
        kids = self.children(cur)
        if len(kids) != 2 or not self.is_plain_literal(kids[1]):
            return
        lit = self.const_int(kids[1])
        if lit is None or lit <= 0 or (op == OP_SHR and lit > 16):
            return
        scale = lit if op == OP_DIV else 1 << lit
        diff = self.strip(kids[0])
        if self.c.clang_getCursorKind(diff) != K_BINARY or self.c.clang_getCursorBinaryOperatorKind(diff) != OP_SUB:
            return
        operands = self.children(diff)
        if len(operands) != 2 or not all(self.is_byte_pointer(o) for o in operands):
            return  # a typed pointer difference is already scaled by the compiler
        for operand in operands:
            elem = self.element_of(operand)
            if elem is None or elem.kind != T_RECORD:
                continue
            native = self.c.clang_Type_getSizeOf(elem)
            # only a type holding pointers changes size between the 32-bit exe and this build
            if native <= 1 or native == scale or not self.has_pointer(elem):
                continue
            self.report("PTRDIFF", cur, "/ %d" % scale if op == OP_DIV else ">> %d (= / %d)" % (lit, scale),
                        self.type_spelling(elem), native, scale, "type holds pointers: its 32-bit size differs")
            return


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
        aud = PtrdiffAuditor(clang)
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
                seen.setdefault((f["file"], f["line"], f["call"]), f)  # headers are visited from many units
    findings = sorted(seen.values(), key=lambda f: (f["file"], f["line"]))
    for f in findings:
        print(f'{f["file"]}:{f["line"]}: {f["kind"]} {f["call"]}, element {f["type"]!r} '
              f'sizeof={f["sizeof"]} ({f["note"]})')
    if args.json:
        with open(args.json, "w") as fh:
            json.dump(findings, fh, indent=1)
    print(f"{len(findings)} findings in {len(units)} units")
    return 1 if findings else 0


if __name__ == "__main__":
    sys.exit(main())
