#!/usr/bin/env python3
"""AST audit for callbacks whose pointer parameter is retyped by a function-pointer cast and then indexed by slot (64-bit port).

Hex-Rays often types a callback's argument as an array of pointers or dwords when the caller really passes a structure:

    captureData = &scrollInfo;                                           // struct scrollInfo_s { int a[6]; itemDef_s *item; }
    captureFunc = (void (*)(int, UiContext *, void *))Scroll_Slider_ThumbFunc;
    void Scroll_Slider_ThumbFunc(int, UiContext *dc, itemDef_s **p) { Scroll_Slider_SetThumbPos(dc, p[6]); }

p[6] is byte 24 in the 32-bit executable (the item member) and byte 48 on 64-bit (past the structure). No diagnostic
fires: the cast hides the real argument type. This tool parses every unit, records each cast of a function name to a
function-pointer type whose pointer parameter has a different pointee, and every constant subscript (p[N], N >= 1) or
constant pointer offset (p + N) applied to that parameter inside the function's definition. The two are joined across
units by the function's USR.

  FNPTR_RETYPE   constant slot index on a parameter that a function-pointer cast retypes

Fix: give the callback the real parameter type (or void * plus a static_cast to the real structure) and use members.
A site that is deliberately an array index carries `// audit:size-ok <reason>` on its line.

  python3 tools/audit_fnptr_retype.py [--filter src/ui] [--json out.json] [--config debug] [--file a.cpp]
Exit code 1 when anything is reported.
"""
import argparse
import ctypes
import json
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import audit_size_literals as base  # noqa: E402
from audit_size_literals import (CHILD_CONTINUE, CHILD_RECURSE, K_ARRAY_SUBSCRIPT, K_BINARY, K_CSTYLECAST,  # noqa: E402
                                 K_CXX_REINTERPRET_CAST, K_CXX_STATIC_CAST, K_DECL_REF, K_FUNCTION_DECL, K_PAREN,
                                 K_UNEXPOSED_EXPR, T_POINTER, VISITOR, ROOT, RESOURCE_DIR, posix_build)

T_FUNCTIONPROTO = 111
K_PARM_DECL = 10
OP_ADD, OP_SUB = 6, 7


class RetypeAuditor(base.Auditor):
    def __init__(self, clang):
        super().__init__(clang)
        self.casts = []    # (usr, param index, function pointee, cast pointee, file, line)
        self.indexes = []  # (usr, param index, N, file, line, param name, function name)
        self.func_usr = None
        self.func_name = ""
        self.params = {}

    def usr(self, cur):
        s = self.c.clang_getCursorUSR(cur)
        try:
            return (self.c.clang_getCString(s) or b"").decode("utf-8", "replace")
        finally:
            self.c.clang_disposeString(s)

    def proto(self, t):
        t = self.c.clang_getCanonicalType(t)
        if t.kind == T_FUNCTIONPROTO:
            return t
        if t.kind != T_POINTER:
            return None
        f = self.c.clang_getCanonicalType(self.c.clang_getPointeeType(t))
        return f if f.kind == T_FUNCTIONPROTO else None

    def pointee(self, t):
        t = self.c.clang_getCanonicalType(t)
        if t.kind != T_POINTER:
            return None
        return self.c.clang_getCanonicalType(self.c.clang_getPointeeType(t))

    def peel(self, cur):
        for _ in range(8):
            if self.c.clang_getCursorKind(cur) in (K_PAREN, K_UNEXPOSED_EXPR):
                kids = self.children(cur)
                if not kids:
                    break
                cur = kids[-1]
            else:
                break
        return cur

    def check_cast(self, cur):
        target = self.proto(self.c.clang_getCursorType(cur))
        if target is None:
            return
        kids = self.children(cur)
        if not kids:
            return
        e = self.peel(kids[-1])
        if self.c.clang_getCursorKind(e) != K_DECL_REF:
            return
        fn = self.c.clang_getCursorReferenced(e)
        if self.c.clang_Cursor_isNull(fn) or self.c.clang_getCursorKind(fn) != K_FUNCTION_DECL:
            return
        source = self.proto(self.c.clang_getCursorType(fn))
        if source is None:
            return
        n = self.c.clang_getNumArgTypes(source)
        if n != self.c.clang_getNumArgTypes(target):
            return
        f, line = self.location(cur)
        for i in range(n):
            sp = self.pointee(self.c.clang_getArgType(source, i))
            tp = self.pointee(self.c.clang_getArgType(target, i))
            if sp is None or tp is None or self.c.clang_equalTypes(sp, tp):
                continue
            self.casts.append((self.usr(fn), i, self.type_spelling(sp), self.type_spelling(tp), f, line))

    def param_of(self, expr):
        e = self.peel(expr)
        if self.c.clang_getCursorKind(e) != K_DECL_REF:
            return None
        ref = self.c.clang_getCursorReferenced(e)
        if self.c.clang_getCursorKind(ref) != K_PARM_DECL:
            return None
        return self.params.get(self.usr(ref))

    def check_index(self, cur):
        k = self.c.clang_getCursorKind(cur)
        if k == K_ARRAY_SUBSCRIPT:
            kids = self.children(cur)
            if len(kids) != 2:
                return
            base_e, idx = kids
        elif k == K_BINARY and self.c.clang_getCursorBinaryOperatorKind(cur) in (OP_ADD, OP_SUB):
            kids = self.children(cur)
            if len(kids) != 2:
                return
            if self.pointee(self.c.clang_getCursorType(self.peel(kids[0]))) is None:
                return
            base_e, idx = kids
        else:
            return
        p = self.param_of(base_e)
        if p is None:
            return
        n = self.const_int(idx)
        if n is None or n == 0:
            return
        f, line = self.location(cur)
        if f and "audit:size-ok" in self.source_line(f, line):
            return
        self.indexes.append((self.func_usr, p[0], n, f, line, p[1], self.func_name))

    def enter_function(self, cur):
        self.func_usr = self.usr(cur)
        self.func_name = self.spelling(cur)
        self.params = {}
        for i in range(self.c.clang_Cursor_getNumArguments(cur)):
            a = self.c.clang_Cursor_getArgument(cur, i)
            if self.pointee(self.c.clang_getCursorType(a)) is not None:
                self.params[self.usr(a)] = (i, self.spelling(a))


def audit_unit(unit):
    clang = base.load_clang()
    clang.clang_getNumArgTypes.restype = ctypes.c_int
    clang.clang_getNumArgTypes.argtypes = [base.CXType]
    clang.clang_getArgType.restype = base.CXType
    clang.clang_getArgType.argtypes = [base.CXType, ctypes.c_uint]
    clang.clang_getCursorUSR.restype = base.CXString
    clang.clang_getCursorUSR.argtypes = [base.CXCursor]
    clang.clang_getCursorBinaryOperatorKind.restype = ctypes.c_int
    clang.clang_getCursorBinaryOperatorKind.argtypes = [base.CXCursor]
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
    casts, indexes = [], []
    if tu:
        aud = RetypeAuditor(clang)
        root = clang.clang_getTranslationUnitCursor(tu)
        project = [os.path.join(ROOT, d) + os.sep for d in ("src", "tl", "DemonWare", "tests")]
        project.append(os.path.dirname(path) + os.sep)

        def walk(cur, parent, data):
            f, _ = aud.location(cur)
            if f and any(f.startswith(p) for p in project):
                k = clang.clang_getCursorKind(cur)
                try:
                    if k == K_FUNCTION_DECL and clang.clang_isCursorDefinition(cur):
                        saved = (aud.func_usr, aud.func_name, aud.params)
                        aud.enter_function(cur)
                        clang.clang_visitChildren(cur, VISITOR(walk), None)
                        aud.func_usr, aud.func_name, aud.params = saved
                        return CHILD_CONTINUE
                    if k in (K_CSTYLECAST, K_CXX_REINTERPRET_CAST, K_CXX_STATIC_CAST):
                        aud.check_cast(cur)
                    elif aud.params:
                        aud.check_index(cur)
                except Exception as e:  # keep scanning the rest of the unit
                    print(f"{unit}: {e!r}", file=sys.stderr)
                return CHILD_RECURSE
            if f == "":
                return CHILD_RECURSE
            return CHILD_CONTINUE

        clang.clang_visitChildren(root, VISITOR(walk), None)
        casts, indexes = aud.casts, aud.indexes
        clang.clang_disposeTranslationUnit(tu)
    clang.clang_disposeIndex(idx)
    return unit, casts, indexes


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--filter", action="append", default=[])
    ap.add_argument("--json", default="")
    ap.add_argument("-j", type=int, default=os.cpu_count())
    ap.add_argument("--file", action="append", default=[], help="audit this source file instead of the project's units")
    ap.add_argument("--config", choices=["release", "debug"], default="release")
    args = ap.parse_args()
    if args.config == "debug":
        os.environ["BO1_AUDIT_CONFIG"] = "debug"
        posix_build.DEFINES = [d for d in posix_build.DEFINES if d != "NDEBUG"] + ["_DEBUG"]
    units = [os.path.abspath(f) for f in args.file] if args.file else posix_build.read_units()
    if args.filter:
        units = [u for u in units if any(f in u for f in args.filter)]
    retyped = {}
    all_indexes = set()
    with base.audit_worker_pool(args.j) as ex:
        for unit, casts, indexes in ex.map(audit_unit, units):
            for usr, i, sp, tp, f, line in casts:
                retyped.setdefault((usr, i), (sp, tp, os.path.relpath(f, ROOT) if f else "", line))
            all_indexes.update(indexes)
    findings = []
    for usr, i, n, f, line, pname, fname in sorted(all_indexes, key=lambda x: (x[3], x[4])):
        hit = retyped.get((usr, i))
        if not hit:
            continue
        sp, tp, cf, cl = hit
        note = (f"{fname}: {pname}[{n}] indexes parameter {i + 1} ({sp} *), which the cast at {cf}:{cl} passes as {tp} *")
        findings.append({"kind": "FNPTR_RETYPE", "file": os.path.relpath(f, ROOT) if f else "", "line": line,
                         "call": fname, "type": sp, "sizeof": 0, "literal": n, "note": note})
    for f in findings:
        print(f'{f["file"]}:{f["line"]}: {f["kind"]} {f["note"]}')
    if args.json:
        with open(args.json, "w") as fh:
            json.dump(findings, fh, indent=1)
    print(f"{len(findings)} findings in {len(units)} units")
    return 1 if findings else 0


if __name__ == "__main__":
    sys.exit(main())
