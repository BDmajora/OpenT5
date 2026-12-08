#!/usr/bin/env python3
"""AST audit for pointer-sized slots viewed through a narrower integer, or the reverse (64-bit port).

The decompile reads an element of a pointer array by byte position: `*((unsigned int *)weapDef->worldModel + 1)` is the
second XModel pointer of the array in the 32-bit executable, because pointers and unsigned ints were both 4 bytes. Here
the same expression is the *upper half of the first pointer*, which is non-zero for any heap address above 4 GiB, so the
code believes an empty slot is filled and passes null to the next call (G_RegisterWeapon asserted in XModelGetName).

  INT_VIEW_OF_PTR   (integer narrower than a pointer *)expr   where expr points to pointers (T **, or an array of pointers)
  PTR_VIEW_OF_INT   (T **)expr                                where expr points to integers narrower than a pointer
  WIDER_VIEW        (T *)&variable                            where T is larger than the variable (a stack slot typed int
                                                              that the callee fills with two pointers: UI_GetServerFilter)
                    (T *)array                                where T is larger than the whole array (objBuf[3072][31] holds
                                                              0x7C-byte slots, the 32-bit sizeof(DObj); the native DObj is bigger)

The fix is to index the array with its own element type: weapDef->worldModel[1]. WIDER_VIEW only reports a target type whose size differs between the 32-bit and 64-bit builds (it holds a pointer or a long);
a mismatch against a plain float or integer structure was already there in the 32-bit build. Over-aligned types (alignof above 16)
count: playerState_s holds one and is 256 bytes larger here than the 9892 bytes the decompile sized its buffers by. A cast that is deliberate (hashing the
low bits of an address) is marked `// audit:size-ok <reason>` on its line.

  python3 tools/audit_ptr_slots.py [--filter src/cgame] [--json out.json] [--config debug] [--file a.cpp]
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
                                 K_UNEXPOSED_EXPR, T_CONSTARRAY, T_INCOMPLETEARRAY, T_POINTER, T_VOID, VISITOR, ROOT,
                                 RESOURCE_DIR, posix_build)

# CXTypeKind values of the integer types (libclang 22): Bool 3, Char_U 4 .. UInt128 12, Char_S 13 .. Int128 20
INTEGER_KINDS = set(range(3, 13)) | set(range(13, 21))


class PtrSlotAuditor(base.Auditor):
    parent = None  # the cursor above the one being visited, set by the walker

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

    def pointee(self, t):
        """What a pointer, or an array (which decays to one), points at; None for anything else."""
        t = self.c.clang_getCanonicalType(t)
        if t.kind == T_POINTER:
            return self.c.clang_getCanonicalType(self.c.clang_getPointeeType(t))
        if t.kind in (T_CONSTARRAY, T_INCOMPLETEARRAY):
            return self.c.clang_getCanonicalType(self.c.clang_getArrayElementType(t))
        return None

    def unparen(self, cur):
        for _ in range(8):
            if self.c.clang_getCursorKind(cur) in (K_PAREN, K_UNEXPOSED_EXPR):
                kids = self.children(cur)
                if not kids:
                    break
                cur = kids[-1]
            else:
                break
        return cur

    def layout_dependent(self, t, depth=0):
        """True when the type's size can differ between the 32-bit and 64-bit builds: it holds a pointer or a long, directly,
        in an array or in a nested record. A mismatch against a type without any (phys_vec3, cplane_s, name wrappers) was
        present in the 32-bit build as well and is outside this audit."""
        t = self.c.clang_getCanonicalType(t)
        if t.kind in (T_CONSTARRAY, T_INCOMPLETEARRAY):
            return self.layout_dependent(self.c.clang_getArrayElementType(t), depth)
        if self.c.clang_Type_getAlignOf(t) > 16:  # a member aligned beyond a SIMD vector (align(64)) pads the structure differently
            return True
        if t.kind == T_POINTER or t.kind in (10, 18):  # pointer, unsigned long, long
            return True
        if t.kind == base.T_RECORD and depth < 6:
            found = []

            def cb(child, parent, data):
                if self.c.clang_getCursorKind(child) == 6 and self.layout_dependent(self.c.clang_getCursorType(child), depth + 1):
                    found.append(child)
                return CHILD_CONTINUE

            self.c.clang_visitChildren(self.c.clang_getTypeDeclaration(t), VISITOR(cb), None)
            return bool(found)
        return False

    def narrow_integer(self, t):
        if t.kind not in INTEGER_KINDS:
            return False
        size = self.c.clang_Type_getSizeOf(t)
        return 1 < size < 8  # a byte pointer is raw address arithmetic (audit_raw_offsets), not an integer view of the slot

    def visit(self, cur):
        if self.c.clang_getCursorKind(cur) not in (K_CSTYLECAST, K_CXX_REINTERPRET_CAST):
            return
        target = self.c.clang_getCanonicalType(self.c.clang_getCursorType(cur))
        if target.kind != T_POINTER:
            return
        e = self.operand(cur)
        if e is None:
            return
        dst = self.pointee(target)
        src = self.pointee(self.c.clang_getCursorType(e))
        if dst is None or src is None:
            return
        # (T **)Z_Malloc(...): a cast of an allocation's result gives a fresh block its element type, it views no existing slot
        if self.c.clang_getCursorKind(self.strip(e)) == base.K_CALL:
            return
        # (unsigned int *)&slot passed on as void *: the narrow type is erased on the spot (DB_ConvertOffsetToPointer(void *))
        up = self.c.clang_getCanonicalType(self.c.clang_getCursorType(self.parent)) if self.parent is not None else None
        if up is not None and up.kind == T_POINTER and self.c.clang_getCanonicalType(self.c.clang_getPointeeType(up)).kind == T_VOID:
            return
        # (T *)array: a fixed-size array row cast to a structure that does not fit in it
        if self.c.clang_getCanonicalType(self.c.clang_getCursorType(self.strip(e))).kind == T_CONSTARRAY:
            arr_type = self.c.clang_getCanonicalType(self.c.clang_getCursorType(self.strip(e)))
            have = self.c.clang_Type_getSizeOf(arr_type)
            want = self.c.clang_Type_getSizeOf(dst)
            if dst.kind != T_VOID and have > 0 and want > have and want != 1 and self.layout_dependent(dst):
                self.report("WIDER_VIEW", cur, "cast", self.type_spelling(arr_type), have, want,
                            "%s (%d bytes) viewed as %s (%d bytes)" % (self.type_spelling(arr_type), have, self.type_spelling(dst), want))
                return
        # (T *)&local: the object is a whole variable, so its size is known and a larger T means the callee writes past it
        inner = self.strip(e)
        if (self.c.clang_getCursorKind(inner) == base.K_UNARY and self.c.clang_getCursorUnaryOperatorKind(inner) == 5):
            kids = self.children(inner)
            obj = self.unparen(kids[0]) if kids else None
            if obj is not None and self.c.clang_getCursorKind(obj) == base.K_DECL_REF:
                obj_type = self.c.clang_getCanonicalType(self.c.clang_getCursorType(obj))
                have = self.c.clang_Type_getSizeOf(obj_type)
                want = self.c.clang_Type_getSizeOf(dst)
                if dst.kind != T_VOID and have > 0 and want > have and not (want == 1) and self.layout_dependent(dst):
                    self.report("WIDER_VIEW", cur, "cast", self.type_spelling(obj_type), have, want,
                                "%s (%d bytes) viewed as %s (%d bytes)" % (self.type_spelling(obj_type), have, self.type_spelling(dst), want))
                    return
        if self.narrow_integer(dst) and src.kind == T_POINTER:
            self.report("INT_VIEW_OF_PTR", cur, "cast", self.type_spelling(src), 8, self.c.clang_Type_getSizeOf(dst),
                        "reads %s through %s" % (self.type_spelling(src), self.type_spelling(dst)))
        elif dst.kind == T_POINTER and self.narrow_integer(src):
            self.report("PTR_VIEW_OF_INT", cur, "cast", self.type_spelling(src), self.c.clang_Type_getSizeOf(src), 8,
                        "reads %s through %s" % (self.type_spelling(src), self.type_spelling(dst)))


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
        aud = PtrSlotAuditor(clang)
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
