#!/usr/bin/env python3
"""AST audit for job-queue commands whose declared data size is a literal that no longer matches the data (64-bit port).

A jqWorkerCmd carries the size of the data block the queue copies for each submitted command:

    jqWorkerCmd r_add_sceneentWorkerCmd = { &r_add_sceneentModule, 4u, ... };     // a GfxViewInfo *: 4 bytes in the exe
    Sys_AddWorkerCmdInternal(&r_add_sceneentWorkerCmd, (unsigned __int8 *)&viewInfo, 0);

The queue copies `dataSize` bytes from the address passed. With an 8-byte pointer the block was cut in half and the worker
read a pointer whose upper half was stale (the first rendering frame faulted in R_AddAllSceneEntSurfacesCamera).

  WORKER_DATA_SIZE   the literal dataSize of a jqWorkerCmd differs from sizeof of the variable passed to it at a submit call

The fix is `sizeof(DataType)` in the command definition. A deliberate difference is marked `// audit:size-ok <reason>` on the
submit call.

  python3 tools/audit_worker_cmds.py [--filter src/gfx_d3d] [--json out.json] [--config debug] [--file a.cpp]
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
K_INIT_LIST = 119
UNOP_ADDR_OF = 5
SUBMIT_CALLS = {"Sys_AddWorkerCmdInternal"}


class WorkerCmdAuditor(base.Auditor):
    def unparen(self, cur):
        for _ in range(8):
            if self.c.clang_getCursorKind(cur) in (base.K_PAREN, base.K_UNEXPOSED_EXPR, base.K_CSTYLECAST, base.K_CXX_REINTERPRET_CAST):
                kids = self.children(cur)
                if not kids:
                    break
                cur = kids[-1]
            else:
                break
        return cur

    def descendants(self, cur):
        out = []

        def cb(child, parent, data):
            out.append(child)
            self.c.clang_visitChildren(child, VISITOR(cb), None)
            return CHILD_CONTINUE

        self.c.clang_visitChildren(cur, VISITOR(cb), None)
        return out

    def addr_of_operand(self, expr):
        e = self.unparen(expr)
        if self.c.clang_getCursorKind(e) == base.K_UNARY and self.c.clang_getCursorUnaryOperatorKind(e) == UNOP_ADDR_OF:
            kids = self.children(e)
            return self.unparen(kids[0]) if kids else None
        return None

    def scan(self, tu_cursor):
        decls, calls = {}, []
        for n in [tu_cursor] + self.descendants(tu_cursor):
            k = self.c.clang_getCursorKind(n)
            if k == K_VAR_DECL and "jqWorkerCmd" in self.type_spelling(self.c.clang_getCursorType(n)):
                init = [c for c in self.children(n) if self.c.clang_getCursorKind(c) == K_INIT_LIST]
                if init:
                    items = self.children(init[0])
                    if len(items) > 1 and self.is_plain_literal(items[1]):
                        decls[self.spelling(n)] = self.const_int(items[1])
            elif k == base.K_CALL and self.spelling(n) in SUBMIT_CALLS and self.c.clang_Cursor_getNumArguments(n) >= 2:
                cmd = self.addr_of_operand(self.c.clang_Cursor_getArgument(n, 0))
                data = self.addr_of_operand(self.c.clang_Cursor_getArgument(n, 1))
                if cmd is not None and data is not None and self.c.clang_getCursorKind(cmd) == base.K_DECL_REF:
                    size = self.c.clang_Type_getSizeOf(self.c.clang_getCanonicalType(self.c.clang_getCursorType(data)))
                    f, line = self.location(n)
                    calls.append((self.spelling(cmd), size, self.type_spelling(self.c.clang_getCursorType(data)), f, line))
        return decls, calls


def audit_unit(unit):
    clang = base.load_clang()
    idx = clang.clang_createIndex(0, 0)
    args = ["-std=gnu++20", "-include", "src/platform/pcompat.h", "-fno-strict-aliasing", "-fwrapv", "-Wno-everything",
            "-Wno-c++11-narrowing", "-fno-ms-extensions", "-resource-dir", RESOURCE_DIR]
    args += ["-D" + d for d in posix_build.DEFINES]
    args += ["-I" + i for i in posix_build.INCLUDES]
    args += posix_build.SDL_CFLAGS
    arr = (ctypes.c_char_p * len(args))(*[a.encode() for a in args])
    path = os.path.join(ROOT, unit) if not os.path.isabs(unit) else unit
    os.chdir(ROOT)
    tu = clang.clang_parseTranslationUnit(idx, path.encode(), arr, len(args), None, 0, 0x2)
    decls, calls = {}, []
    if tu:
        clang.clang_getCursorBinaryOperatorKind.restype = ctypes.c_int
        clang.clang_getCursorBinaryOperatorKind.argtypes = [base.CXCursor]
        clang.clang_getCursorUnaryOperatorKind.restype = ctypes.c_int
        clang.clang_getCursorUnaryOperatorKind.argtypes = [base.CXCursor]
        aud = WorkerCmdAuditor(clang)
        root = clang.clang_getTranslationUnitCursor(tu)
        project = [os.path.join(ROOT, d) + os.sep for d in ("src", "tl", "DemonWare")] + [os.path.dirname(path) + os.sep]
        # only the project's own declarations and calls: collect them from the cursors whose file is a project file
        def walk(cur, parent, data):
            f, _ = aud.location(cur)
            if f and any(os.path.abspath(f).startswith(p) for p in project):
                d, c = aud.scan(cur)
                decls.update(d)
                calls.extend(c)
                return CHILD_CONTINUE  # scan() already descended
            return CHILD_RECURSE if f == "" else CHILD_CONTINUE

        clang.clang_visitChildren(root, VISITOR(walk), None)
        clang.clang_disposeTranslationUnit(tu)
    clang.clang_disposeIndex(idx)
    return decls, calls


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
    decls, calls = {}, set()
    with base.audit_worker_pool(args.j) as ex:
        for d, c in ex.map(audit_unit, units):
            decls.update(d)
            calls.update(c)
    findings = []
    for name, size, tname, f, line in sorted(calls, key=lambda x: (x[3], x[4])):
        literal = decls.get(name)
        if literal is None or literal == size:
            continue
        rel = os.path.relpath(f, ROOT)
        text = ""
        try:
            with open(f, encoding="utf-8", errors="replace") as fh:
                text = fh.read().split("\n")[line - 1]
        except OSError:
            pass
        if "audit:size-ok" in text:
            continue
        findings.append({"kind": "WORKER_DATA_SIZE", "file": rel, "line": line, "call": name, "type": tname, "sizeof": size,
                         "literal": literal, "note": "%s declares %d bytes, the data passed (%s) is %d" % (name, literal, tname, size)})
    for f in findings:
        print(f'{f["file"]}:{f["line"]}: {f["kind"]} {f["note"]}')
    if args.json:
        with open(args.json, "w") as fh:
            json.dump(findings, fh, indent=1)
    print(f"{len(findings)} findings in {len(units)} units")
    return 1 if findings else 0


if __name__ == "__main__":
    sys.exit(main())
