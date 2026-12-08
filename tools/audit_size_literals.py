#!/usr/bin/env python3
"""AST audit for hard-coded allocation / copy lengths (64-bit port).

The decompiled sources are full of byte counts taken from the original 32-bit x86 build:

    memset(dst, 0, 0x1DD8u);                         // sizeof(vehicle_t) in the 32-bit exe
    p = (T *)Hunk_UserAlloc(hunk, 10112 * n, 4, 0);  // 10112 == sizeof(cachedClient_s) there

On a 64-bit build any struct that contains a pointer is larger, so these under-allocate or leave the tail of a
structure uninitialised, and they compile without a single diagnostic. This tool parses every translation unit with
libclang (via ctypes, no Python bindings needed), finds calls whose size argument is an integer constant (or a constant
factor times a count), and compares it with the native sizeof of the destination type:

  OVERFLOW  literal > sizeof(destination): writes past the object
  PARTIAL   literal < sizeof(destination) and the type holds pointers or is not trivially a prefix clear
  ALLOC     allocation literal that is not a whole number of elements of the cast-to type, or smaller than it

  python3 tools/audit_size_literals.py                   # whole project (cmake_files.cmake list)
  python3 tools/audit_size_literals.py --filter src/cgame
  python3 tools/audit_size_literals.py --json out.json   # machine readable

Destinations whose pointee is a byte / void type carry no type information and are skipped. A call that is a
deliberate prefix clear/copy (for example the first 16 bytes of a trace result) is marked with a trailing comment
`// audit:size-ok <reason>` and is not reported.
Exit code 1 when any finding is reported (use it as a regression check once the project is clean).
"""
import argparse
import concurrent.futures
import ctypes
import json
import multiprocessing
import os
import subprocess
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.path.join(ROOT, "tools"))
import posix_build  # noqa: E402  (reuses the project's include paths, defines and unit list)


def audit_worker_pool(max_workers):
    # Each worker loads libclang on its own. Spawn also works on hosts where
    # Python's forkserver cannot bind a local socket.
    return concurrent.futures.ProcessPoolExecutor(
        max_workers=max_workers, mp_context=multiprocessing.get_context("spawn")
    )

# The Debug configuration compiles the assertion bodies too (they are empty under NDEBUG). Worker processes read the
# switch from the environment because they may be spawned rather than forked.
if os.environ.get("BO1_AUDIT_CONFIG") == "debug":
    posix_build.DEFINES = [d for d in posix_build.DEFINES if d != "NDEBUG"] + ["_DEBUG"]

# ---------------------------------------------------------------------------------------------------------------
# libclang C API through ctypes
# ---------------------------------------------------------------------------------------------------------------


class CXString(ctypes.Structure):
    _fields_ = [("data", ctypes.c_void_p), ("flags", ctypes.c_uint)]


class CXCursor(ctypes.Structure):
    _fields_ = [("kind", ctypes.c_int), ("xdata", ctypes.c_int), ("data", ctypes.c_void_p * 3)]


class CXType(ctypes.Structure):
    _fields_ = [("kind", ctypes.c_int), ("data", ctypes.c_void_p * 2)]


class CXSourceLocation(ctypes.Structure):
    _fields_ = [("ptr", ctypes.c_void_p * 2), ("int_data", ctypes.c_uint)]


class CXUnsavedFile(ctypes.Structure):
    _fields_ = [("Filename", ctypes.c_char_p), ("Contents", ctypes.c_char_p), ("Length", ctypes.c_ulong)]


VISITOR = ctypes.CFUNCTYPE(ctypes.c_int, CXCursor, CXCursor, ctypes.c_void_p)

# CXCursorKind values used here
K_CALL = 103
K_PAREN = 111
K_UNARY = 112
K_BINARY = 114
K_CSTYLECAST = 117
K_UNEXPOSED_EXPR = 100
K_INTEGER_LITERAL = 106
K_ARRAY_SUBSCRIPT = 113
K_MEMBER_REF = 102
K_DECL_REF = 101
K_FUNCTION_DECL = 8
K_CXXMETHOD = 21
K_CONSTRUCTOR = 24
K_FUNCTION_TEMPLATE = 30
K_CXX_STATIC_CAST = 124
K_CXX_REINTERPRET_CAST = 126
K_CXX_FUNCTIONAL_CAST = 128
# CXTypeKind
T_POINTER = 101
T_RECORD = 105
T_ENUM = 106
T_TYPEDEF = 107
T_CONSTARRAY = 112
T_INCOMPLETEARRAY = 114
T_ELABORATED = 119
T_VOID = 2
CHILD_RECURSE = 2
CHILD_CONTINUE = 1


def load_clang():
    for name in ("libclang-22.so.1", "libclang-21.so.1", "libclang.so.1", "libclang.so"):
        try:
            lib = ctypes.CDLL(name)
            break
        except OSError:
            lib = None
    if lib is None:
        sys.exit("libclang shared library not found")
    f = lib
    f.clang_createIndex.restype = ctypes.c_void_p
    f.clang_createIndex.argtypes = [ctypes.c_int, ctypes.c_int]
    f.clang_parseTranslationUnit.restype = ctypes.c_void_p
    f.clang_parseTranslationUnit.argtypes = [ctypes.c_void_p, ctypes.c_char_p, ctypes.POINTER(ctypes.c_char_p), ctypes.c_int,
                                             ctypes.c_void_p, ctypes.c_uint, ctypes.c_uint]
    f.clang_getTranslationUnitCursor.restype = CXCursor
    f.clang_getTranslationUnitCursor.argtypes = [ctypes.c_void_p]
    f.clang_visitChildren.restype = ctypes.c_uint
    f.clang_visitChildren.argtypes = [CXCursor, VISITOR, ctypes.c_void_p]
    f.clang_getCursorKind.restype = ctypes.c_int
    f.clang_getCursorKind.argtypes = [CXCursor]
    f.clang_getCursorSpelling.restype = CXString
    f.clang_getCursorSpelling.argtypes = [CXCursor]
    f.clang_getCString.restype = ctypes.c_char_p
    f.clang_getCString.argtypes = [CXString]
    f.clang_disposeString.argtypes = [CXString]
    f.clang_getCursorType.restype = CXType
    f.clang_getCursorType.argtypes = [CXCursor]
    f.clang_getPointeeType.restype = CXType
    f.clang_getPointeeType.argtypes = [CXType]
    f.clang_getCanonicalType.restype = CXType
    f.clang_getCanonicalType.argtypes = [CXType]
    f.clang_Type_getSizeOf.restype = ctypes.c_longlong
    f.clang_Type_getSizeOf.argtypes = [CXType]
    f.clang_Type_getAlignOf.restype = ctypes.c_longlong
    f.clang_Type_getAlignOf.argtypes = [CXType]
    f.clang_getTypeSpelling.restype = CXString
    f.clang_getTypeSpelling.argtypes = [CXType]
    f.clang_getArrayElementType.restype = CXType
    f.clang_getArrayElementType.argtypes = [CXType]
    f.clang_getTypeDeclaration.restype = CXCursor
    f.clang_getTypeDeclaration.argtypes = [CXType]
    f.clang_equalTypes.restype = ctypes.c_uint
    f.clang_equalTypes.argtypes = [CXType, CXType]
    f.clang_getCursorDefinition.restype = CXCursor
    f.clang_getCursorDefinition.argtypes = [CXCursor]
    f.clang_Cursor_getNumArguments.restype = ctypes.c_int
    f.clang_Cursor_getNumArguments.argtypes = [CXCursor]
    f.clang_Cursor_getArgument.restype = CXCursor
    f.clang_Cursor_getArgument.argtypes = [CXCursor, ctypes.c_uint]
    f.clang_Cursor_Evaluate.restype = ctypes.c_void_p
    f.clang_Cursor_Evaluate.argtypes = [CXCursor]
    f.clang_EvalResult_getKind.restype = ctypes.c_int
    f.clang_EvalResult_getKind.argtypes = [ctypes.c_void_p]
    f.clang_EvalResult_getAsLongLong.restype = ctypes.c_longlong
    f.clang_EvalResult_getAsLongLong.argtypes = [ctypes.c_void_p]
    f.clang_EvalResult_dispose.argtypes = [ctypes.c_void_p]
    f.clang_getCursorLocation.restype = CXSourceLocation
    f.clang_getCursorLocation.argtypes = [CXCursor]
    f.clang_getSpellingLocation.argtypes = [CXSourceLocation, ctypes.POINTER(ctypes.c_void_p), ctypes.POINTER(ctypes.c_uint),
                                            ctypes.POINTER(ctypes.c_uint), ctypes.POINTER(ctypes.c_uint)]
    f.clang_getFileName.restype = CXString
    f.clang_getFileName.argtypes = [ctypes.c_void_p]
    f.clang_disposeTranslationUnit.argtypes = [ctypes.c_void_p]
    f.clang_disposeIndex.argtypes = [ctypes.c_void_p]
    f.clang_getCursorReferenced.restype = CXCursor
    f.clang_getCursorReferenced.argtypes = [CXCursor]
    f.clang_Cursor_isNull.restype = ctypes.c_int
    f.clang_Cursor_isNull.argtypes = [CXCursor]
    f.clang_getNullCursor.restype = CXCursor
    f.clang_Cursor_getBinaryOpcode = getattr(f, "clang_Cursor_getBinaryOpcode", None)
    f.clang_Type_getNumTemplateArguments = getattr(f, "clang_Type_getNumTemplateArguments", None)
    f.clang_Cursor_getNumArguments  # noqa: B018  (assert present)
    f.clang_getEnumConstantDeclValue = getattr(f, "clang_getEnumConstantDeclValue", None)
    f.clang_isCursorDefinition = getattr(f, "clang_isCursorDefinition", None)
    f.clang_getTokenSpelling = getattr(f, "clang_getTokenSpelling", None)
    return f


# allocators that store the block through an out-parameter: call -> (out-parameter index, size index); the out-parameter is
# (void **)&pointer, and the element type is what `pointer` points to (R_DebugAlloc((void **)&dg->lines, 44 * n, ...))
OUT_ALLOC_CALLS = {"R_DebugAlloc": (0, 1)}
# allocators that take an alignment: call -> alignment argument index. A literal alignment below alignof(T) of the type the block
# is cast to is a defect (MatchState is align(64) and was allocated with alignment 4: the compiler's aligned vector stores faulted)
# allocators whose argument is the size of ONE element (the count is the other argument): call -> element-size argument index
ELEMSIZE_ARG = {"DynEnt_Alloc": 1}
ALIGN_ARG = {"Hunk_UserAlloc": 2, "Hunk_AllocAlign": 1, "Hunk_AllocLowAlign": 1, "_PMem_Alloc": 1}
# call -> (size argument index, destination argument index or None when the result is cast to the pointee type)
COPY_CALLS = {
    "memset": (2, 0), "memcpy": (2, 0), "memmove": (2, 0),
    "Com_Memset": (2, 0), "Com_Memcpy": (2, 0), "Com_MemsetDword": (2, 0),
}
# call -> (base argument index, element size argument index): the element size must be sizeof of what the base points to
SORT_CALLS = {"qsort": (0, 2), "bsearch": (1, 3)}
ALLOC_CALLS = {
    "Hunk_UserAlloc": 1, "Hunk_Alloc": 0, "Hunk_AllocAlign": 0, "Hunk_AllocLow": 0, "Hunk_AllocLowAlign": 0,
    "Hunk_AllocateTempMemory": 0, "Hunk_AllocateTempMemoryHigh": 0, "Z_Malloc": 0, "Z_TryMalloc": 0,
    "malloc": 0, "calloc": None, "Alloc": 0, "MT_Alloc": 0, "Material_Alloc": 0, "FX_AllocMem": 0, "DynEnt_Alloc": None,
    "_PMem_Alloc": 0, "_PMem_AllocNamed": 0, "Hunk_AllocXModelPrecache": 0, "Hunk_AllocPhysPresetPrecache": 0,
    "CM_Hunk_Alloc": 0, "UI_Alloc": 0, "TempMallocAlignStrict": 0, "Z_VirtualAlloc": 0, "Z_TryVirtualAlloc": 0,
    "XAnimTempAlloc": 0, "Com_LiveAllocate": 0, "CinematicHunk_Alloc": 1, "StringTable_Alloc": 0,
    "R_AllocGlobalVariable": 0, "Scr_AllocDebugMem": 1, "DynEnt_Alloc": 0, "allocate": 0, "mt_allocate": 0, "Allocate": 0,
}


class Auditor:
    def __init__(self, clang):
        self.c = clang
        self.findings = []
        self.cur_file = ""

    # -- cursor helpers ------------------------------------------------------------------------------------------
    def spelling(self, cur):
        s = self.c.clang_getCursorSpelling(cur)
        try:
            return (self.c.clang_getCString(s) or b"").decode("utf-8", "replace")
        finally:
            self.c.clang_disposeString(s)

    def type_spelling(self, t):
        s = self.c.clang_getTypeSpelling(t)
        try:
            return (self.c.clang_getCString(s) or b"").decode("utf-8", "replace")
        finally:
            self.c.clang_disposeString(s)

    def children(self, cur):
        out = []

        def cb(child, parent, data):
            out.append(child)
            return CHILD_CONTINUE

        self.c.clang_visitChildren(cur, VISITOR(cb), None)
        return out

    def location(self, cur):
        loc = self.c.clang_getCursorLocation(cur)
        f = ctypes.c_void_p()
        line = ctypes.c_uint()
        col = ctypes.c_uint()
        off = ctypes.c_uint()
        self.c.clang_getSpellingLocation(loc, ctypes.byref(f), ctypes.byref(line), ctypes.byref(col), ctypes.byref(off))
        name = ""
        if f.value:
            s = self.c.clang_getFileName(f.value)
            name = (self.c.clang_getCString(s) or b"").decode("utf-8", "replace")
            self.c.clang_disposeString(s)
        return name, line.value

    def const_int(self, cur):
        res = self.c.clang_Cursor_Evaluate(cur)
        if not res:
            return None
        try:
            if self.c.clang_EvalResult_getKind(res) == 1:  # CXEval_Int
                return self.c.clang_EvalResult_getAsLongLong(res)
            return None
        finally:
            self.c.clang_EvalResult_dispose(res)

    def strip(self, cur):
        """Strip parens, implicit/explicit casts and unexposed wrappers to reach the underlying expression."""
        for _ in range(16):
            k = self.c.clang_getCursorKind(cur)
            if k in (K_PAREN, K_UNEXPOSED_EXPR, K_CSTYLECAST, K_CXX_STATIC_CAST, K_CXX_REINTERPRET_CAST, K_CXX_FUNCTIONAL_CAST):
                kids = self.children(cur)
                if not kids:
                    return cur
                cur = kids[-1]
                continue
            return cur
        return cur

    def pointee_of_dest(self, arg):
        """(type, single) for the object a memset/memcpy destination designates, or (None, False) when untyped.

        single is True when the destination is exactly one object (&obj, or an array object), so a length above its
        size is a definite overflow; a plain pointer may address an array of any number of elements."""
        e = self.strip(arg)
        k = self.c.clang_getCursorKind(e)
        if k == K_UNARY:  # &obj, or *ptr (the C API does not expose the operator, so compare the types)
            kids = self.children(e)
            if len(kids) == 1:
                inner = self.strip(kids[0])
                inner_t = self.c.clang_getCursorType(inner)
                result_t = self.c.clang_getCanonicalType(self.c.clang_getCursorType(e))
                is_address_of = (result_t.kind == T_POINTER and self.c.clang_equalTypes(
                    self.c.clang_getCanonicalType(self.c.clang_getPointeeType(result_t)),
                    self.c.clang_getCanonicalType(inner_t)))
                if is_address_of:
                    # &array[i] designates the tail of an array, not one object: the length may cover many elements
                    return inner_t, self.c.clang_getCursorKind(inner) != K_ARRAY_SUBSCRIPT
                # *ptr yields the value; fall through and treat it as an ordinary expression
        t = self.c.clang_getCursorType(e)
        t = self.c.clang_getCanonicalType(t)
        if t.kind == T_POINTER:
            return self.c.clang_getPointeeType(t), False
        if t.kind in (T_CONSTARRAY, T_INCOMPLETEARRAY):
            return t, True
        return None, False

    def is_untyped(self, t):
        t = self.c.clang_getCanonicalType(t)
        if t.kind == T_POINTER:
            return False
        if t.kind in (T_CONSTARRAY, T_INCOMPLETEARRAY):
            t = self.c.clang_getCanonicalType(self.c.clang_getArrayElementType(t))
        if t.kind == T_RECORD:
            return False
        sp = self.type_spelling(t)
        return t.kind != T_RECORD  # scalars (char, int, float, ...) carry no struct layout to check

    def has_pointer(self, t, depth=0):
        """True when the type (or any member / array element) holds a pointer, i.e. its size differs between 32/64 bit."""
        t = self.c.clang_getCanonicalType(t)
        if depth > 8:
            return False
        if t.kind == T_POINTER:
            return True
        if t.kind in (T_CONSTARRAY, T_INCOMPLETEARRAY):
            return self.has_pointer(self.c.clang_getArrayElementType(t), depth + 1)
        if t.kind == T_RECORD:
            decl = self.c.clang_getTypeDeclaration(t)
            # the first declaration may be a forward declaration: look at the definition that has the fields
            definition = self.c.clang_getCursorDefinition(decl)
            if not self.c.clang_Cursor_isNull(definition):
                decl = definition
            for f in self.children(decl):
                kind = self.c.clang_getCursorKind(f)
                if kind == 6:  # FieldDecl
                    if self.has_pointer(self.c.clang_getCursorType(f), depth + 1):
                        return True
                elif kind in (2, 3):  # anonymous nested struct / union: its members belong to this record
                    if self.has_pointer(self.c.clang_getCursorType(f), depth + 1):
                        return True
                elif kind == 5:  # C++ base class specifier
                    if self.has_pointer(self.c.clang_getCursorType(f), depth + 1):
                        return True
        return False

    _line_cache = {}

    def source_line(self, path, line):
        lines = self._line_cache.get(path)
        if lines is None:
            try:
                with open(path, encoding="utf-8", errors="replace") as fh:
                    lines = fh.read().split("\n")
            except OSError:
                lines = []
            self._line_cache[path] = lines
        return lines[line - 1] if 0 < line <= len(lines) else ""

    def report(self, kind, cur, callee, tname, native, literal, extra=""):
        f, line = self.location(cur)
        # A call that is deliberately a partial / prefix operation carries `audit:size-ok <reason>` on its line.
        if f and "audit:size-ok" in self.source_line(f, line):
            return
        # A file whose raw offsets are pinned by static_asserts to a layout that is the same in both builds says so in its first
        # lines with `audit:size-ok-file <reason>`; every audit that reports through here honours it.
        if f and any("audit:size-ok-file" in self.source_line(f, n) for n in range(1, 41)):
            return
        rel = os.path.relpath(f, ROOT) if f else ""
        self.findings.append({"kind": kind, "file": rel, "line": line, "call": callee, "type": tname, "sizeof": native,
                              "literal": literal, "note": extra})

    # -- checks ---------------------------------------------------------------------------------------------------
    def is_sizeof_expr(self, cur):
        return not self.is_plain_literal(cur)

    def is_plain_literal(self, cur):
        """True for a bare integer literal (possibly wrapped in implicit casts), false for sizeof()/arithmetic."""
        e = self.strip(cur)
        return self.c.clang_getCursorKind(e) == K_INTEGER_LITERAL

    def literal_factors(self, expr, depth=0):
        """Plain integer literals that multiply a non-constant operand anywhere inside an Add/Sub/Mul tree."""
        out = []
        e = self.strip(expr)
        if depth > 6 or self.c.clang_getCursorKind(e) != K_BINARY:
            return out
        op = self.c.clang_getCursorBinaryOperatorKind(e)
        kids = self.children(e)
        if len(kids) != 2:
            return out
        if op == 3:  # '*'
            for lit_side, other in ((kids[0], kids[1]), (kids[1], kids[0])):
                a = self.const_int(lit_side)
                if a is not None and self.is_plain_literal(lit_side) and self.const_int(other) is None:
                    out.append(a)
                    break
            else:
                for k in kids:
                    out += self.literal_factors(k, depth + 1)
        elif op in (6, 7):  # '+' '-'
            for k in kids:
                out += self.literal_factors(k, depth + 1)
        return out

    def size_expr(self, arg):
        """(constant, factor) of a size expression: constant when fully evaluable, otherwise the first plain integer
        literal that multiplies a count (only a literal can be a stale 32-bit element size; sizeof(T) * n is right)."""
        v = self.const_int(arg)
        if v is not None:
            return v, None
        factors = self.literal_factors(arg)
        return (None, factors[0]) if factors else (None, None)

    def check_copy(self, call, name, size_idx, dst_idx):
        if self.c.clang_Cursor_getNumArguments(call) <= size_idx:
            return
        dst = self.c.clang_Cursor_getArgument(call, dst_idx)
        size = self.c.clang_Cursor_getArgument(call, size_idx)
        const, factor = self.size_expr(size)
        lit = const if const is not None else factor
        if lit is None or lit <= 0:
            return
        t, single = self.pointee_of_dest(dst)
        if t is None:
            return
        ct = self.c.clang_getCanonicalType(t)
        elem = ct
        if ct.kind in (T_CONSTARRAY, T_INCOMPLETEARRAY):
            elem = self.c.clang_getCanonicalType(self.c.clang_getArrayElementType(ct))
        if elem.kind not in (T_RECORD, T_POINTER):
            return
        esz = self.c.clang_Type_getSizeOf(elem)
        native = self.c.clang_Type_getSizeOf(ct) if single else esz
        if native <= 0 or esz <= 0:
            return
        tname = self.type_spelling(t)
        if const is not None:
            if single:
                if lit > native:
                    self.report("OVERFLOW", call, name, tname, native, lit)
                elif lit < native and (elem.kind == T_POINTER or self.has_pointer(ct)):
                    self.report("PARTIAL", call, name, tname, native, lit)
            else:
                # plain pointer: any whole number of elements is plausible, anything else cannot be the native layout
                if lit % esz != 0:
                    self.report("MISMATCH", call, name, tname, esz, lit, "not a whole number of elements")
                elif lit < esz and (elem.kind == T_POINTER or self.has_pointer(elem)):
                    self.report("PARTIAL", call, name, tname, esz, lit)
        else:
            # lit * count: the literal is a per-element size
            if lit != esz and (elem.kind == T_POINTER or self.has_pointer(elem)):
                self.report("ELEMSIZE", call, name, tname, esz, lit, "literal element size in count-scaled length")

    def check_sort(self, call, name, base_idx, size_idx):
        if self.c.clang_Cursor_getNumArguments(call) <= size_idx:
            return
        size = self.c.clang_Cursor_getArgument(call, size_idx)
        lit = self.const_int(size)
        if lit is None or lit <= 0:
            return
        base = self.strip(self.c.clang_Cursor_getArgument(call, base_idx))
        t = self.c.clang_getCanonicalType(self.c.clang_getCursorType(base))
        if t.kind == T_POINTER:
            elem = self.c.clang_getCanonicalType(self.c.clang_getPointeeType(t))
        elif t.kind in (T_CONSTARRAY, T_INCOMPLETEARRAY):
            elem = self.c.clang_getCanonicalType(self.c.clang_getArrayElementType(t))
        else:
            return
        esz = self.c.clang_Type_getSizeOf(elem)
        if esz <= 1 or esz == lit:  # byte buffers carry no element type; equal sizes are right
            return
        self.report("SORTSIZE", call, name, self.type_spelling(elem), esz, lit, "element size passed to %s" % name)

    def check_alloc(self, cast_cur, call, name, size_idx):
        if size_idx is None or self.c.clang_Cursor_getNumArguments(call) <= size_idx:
            return
        t = self.c.clang_getCanonicalType(self.c.clang_getCursorType(cast_cur))
        if t.kind == T_POINTER:
            t = self.c.clang_getPointeeType(t)
        elem_idx = ELEMSIZE_ARG.get(name)
        if elem_idx is not None and self.c.clang_Cursor_getNumArguments(call) > elem_idx:
            lit = self.const_int(self.c.clang_Cursor_getArgument(call, elem_idx))
            tt = self.c.clang_getCanonicalType(t)
            if lit and tt.kind == T_RECORD and self.has_pointer(tt):
                native = self.c.clang_Type_getSizeOf(tt)
                if lit != native and not self.is_sizeof_expr(self.c.clang_Cursor_getArgument(call, elem_idx)):
                    self.report("ELEMSIZE", call, name, self.type_spelling(tt), native, lit, "literal element size passed to %s" % name)
            return
        align_idx = ALIGN_ARG.get(name)
        if align_idx is not None and self.c.clang_Cursor_getNumArguments(call) > align_idx:
            given = self.const_int(self.c.clang_Cursor_getArgument(call, align_idx))
            need = self.c.clang_Type_getAlignOf(self.c.clang_getCanonicalType(t))
            if given is not None and given > 0 and need > given:
                self.report("ALIGN", call, name, self.type_spelling(t), need, given, "block aligned to %d holds a type that needs %d" % (given, need))
        self.check_alloc_type(call, name, t, self.c.clang_Cursor_getArgument(call, size_idx))

    def check_out_alloc(self, call, name, out_idx, size_idx):
        if self.c.clang_Cursor_getNumArguments(call) <= max(out_idx, size_idx):
            return
        out = self.strip(self.c.clang_Cursor_getArgument(call, out_idx))
        if self.c.clang_getCursorKind(out) != K_UNARY:
            return
        kids = self.children(out)
        if len(kids) != 1:
            return
        ptr_t = self.c.clang_getCanonicalType(self.c.clang_getCursorType(self.strip(kids[0])))  # the variable that receives the block
        if ptr_t.kind != T_POINTER:
            return
        self.check_alloc_type(call, name, self.c.clang_getPointeeType(ptr_t), self.c.clang_Cursor_getArgument(call, size_idx))

    def check_alloc_type(self, call, name, t, size):
        const, factor = self.size_expr(size)
        lit = const if const is not None else factor
        if lit is None or lit <= 0:
            return
        t = self.c.clang_getCanonicalType(t)
        if t.kind != T_RECORD and t.kind != T_POINTER:
            return
        native = self.c.clang_Type_getSizeOf(t)
        # a pointer element (an allocation cast to T **) is 4 bytes in the exe and 8 here, like a record that holds pointers
        if native <= 0 or (t.kind == T_RECORD and not self.has_pointer(t)):
            return
        tname = self.type_spelling(t)
        if const is not None:
            if lit % native != 0 or lit < native:
                self.report("ALLOC", call, name, tname, native, lit, "not a whole number of elements")
        else:
            if lit != native:
                self.report("ELEMSIZE", call, name, tname, native, lit, "literal element size in count-scaled allocation")

    def visit(self, cur):
        k = self.c.clang_getCursorKind(cur)
        if k == K_CALL:
            name = self.spelling(cur)
            if name in COPY_CALLS:
                self.check_copy(cur, name, *COPY_CALLS[name])
            elif name in SORT_CALLS:
                self.check_sort(cur, name, *SORT_CALLS[name])
            elif name in OUT_ALLOC_CALLS:
                self.check_out_alloc(cur, name, *OUT_ALLOC_CALLS[name])
        elif k in (K_CSTYLECAST, K_CXX_STATIC_CAST, K_CXX_REINTERPRET_CAST):
            kids = self.children(cur)
            if kids:
                inner = self.strip(kids[-1])
                if self.c.clang_getCursorKind(inner) == K_CALL:
                    name = self.spelling(inner)
                    if name in ALLOC_CALLS:
                        self.check_alloc(cur, inner, name, ALLOC_CALLS[name])


def audit_unit(unit):
    clang = load_clang()
    idx = clang.clang_createIndex(0, 0)
    args = ["-std=gnu++20", "-include", "src/platform/pcompat.h", "-fno-strict-aliasing", "-fwrapv", "-Wno-everything",
            "-Wno-c++11-narrowing", "-fno-ms-extensions", "-resource-dir", RESOURCE_DIR]
    args += ["-D" + d for d in posix_build.DEFINES]
    args += ["-I" + i for i in posix_build.INCLUDES]
    args += posix_build.SDL_CFLAGS
    arr = (ctypes.c_char_p * len(args))(*[a.encode() for a in args])
    path = os.path.join(ROOT, unit)
    # CXTranslationUnit_Incomplete (0x2) | SkipFunctionBodies would hide the calls; keep bodies.
    os.chdir(ROOT)
    tu = clang.clang_parseTranslationUnit(idx, path.encode(), arr, len(args), None, 0, 0x2)
    out = []
    if tu:
        aud = Auditor(clang)
        root = clang.clang_getTranslationUnitCursor(tu)
        project = [os.path.join(ROOT, d) + os.sep for d in ("src", "tl", "DemonWare")]
        project.append(os.path.dirname(path) + os.sep)  # an explicitly named file (--file) outside the project tree

        def walk(cur, parent, data):
            f, _ = aud.location(cur)
            # only cursors written in this unit or the project's own headers (system headers are skipped)
            if f and any(f.startswith(p) for p in project):
                try:
                    aud.visit(cur)
                except Exception as e:  # keep scanning the rest of the unit
                    out_err.append(f"{unit}: {e!r}")
                return CHILD_RECURSE
            if f == "":
                return CHILD_RECURSE
            return CHILD_CONTINUE

        out_err = []
        clang.clang_visitChildren(root, VISITOR(walk), None)
        out = aud.findings
        clang.clang_disposeTranslationUnit(tu)
    clang.clang_disposeIndex(idx)
    return unit, out


RESOURCE_DIR = subprocess.run(["clang", "-print-resource-dir"], capture_output=True, text=True).stdout.strip()


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--filter", action="append", default=[])
    ap.add_argument("--json", default="")
    ap.add_argument("-j", type=int, default=os.cpu_count())
    ap.add_argument("--kind", action="append", default=[], help="only report these kinds")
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
    with audit_worker_pool(args.j) as ex:
        for unit, found in ex.map(audit_unit, units):
            for f in found:
                key = (f["file"], f["line"], f["call"])
                seen.setdefault(key, f)  # headers are visited from many units: report each site once
    findings = sorted(seen.values(), key=lambda f: (f["file"], f["line"]))
    if args.kind:
        findings = [f for f in findings if f["kind"] in args.kind]
    for f in findings:
        print(f'{f["file"]}:{f["line"]}: {f["kind"]} {f["call"]} dest {f["type"]!r} sizeof={f["sizeof"]} literal={f["literal"]}'
              + (f' ({f["note"]})' if f["note"] else ""))
    if args.json:
        with open(args.json, "w") as fh:
            json.dump(findings, fh, indent=1)
    print(f"{len(findings)} findings in {len(units)} units")
    return 1 if findings else 0


if __name__ == "__main__":
    sys.exit(main())
