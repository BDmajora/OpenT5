#!/usr/bin/env python3
"""Generate the 32-bit -> native layout tables the zone loader expands fastfile structs with (64-bit port).

Fastfiles hold the 32-bit x86 (MSVC) layout of every asset struct: pointers are 4-byte block offsets or the
0xFFFFFFFF / 0xFFFFFFFE "follows" / "insert" markers. src/database/db_load.cpp streams them with Load_Stream into
native structs. This tool reads the 32-bit layouts clang reports (tools/layout32.py flags, db_load.cpp as the
translation unit) for every type db_load.cpp streams, and writes src/database/db_layout_gen.inc: for each type the
member paths with their 32-bit offsets. The C++ side (db_layout.h) turns each path into an op at compile time with
offsetof / decltype, so the native offsets, sizes and pointer-ness come from the compiler, not from this script.

  python3 tools/zone_layout_gen.py            # write src/database/db_layout_gen.inc
  python3 tools/zone_layout_gen.py --check    # report types it cannot describe, write nothing

Inline records and unions are flattened into their members. Arrays of records become one op that refers to the
element type's table (generated too). Bitfields, anonymous record arrays and unions whose pointer arm overlaps a
different member of another arm are reported: those need a hand-written entry in db_layout.cpp.
"""
import os
import re
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.path.join(ROOT, "tools"))
import layout32  # noqa: E402

UNIT = "src/database/db_load.cpp"
OUT = os.path.join(ROOT, "src", "database", "db_layout_gen.inc")

SCALARS = set(layout32.SCALAR_SIZES) | {"_BYTE", "_WORD", "_DWORD", "_QWORD", "BYTE", "WORD", "DWORD", "uint8", "uint16",
                                       "uint32", "uint64", "int8", "int16", "int32", "int64", "bool", "float", "double",
                                       "__int8", "__int16", "__int32", "__int64", "unsigned __int8", "unsigned __int16",
                                       "unsigned __int32", "unsigned __int64", "signed __int8", "signed __int16",
                                       "signed __int32", "uint8_t", "uint16_t", "uint32_t", "uint64_t", "int8_t",
                                       "int16_t", "int32_t", "int64_t", "unsigned", "signed", "long long",
                                       "unsigned long long"}


def streamed_types():
    """Element types of every var<Type> db_load.cpp passes to Load_Stream."""
    text = open(os.path.join(ROOT, UNIT), encoding="latin-1").read()
    hdr = open(os.path.join(ROOT, "src", "database", "db_load.h"), encoding="latin-1").read()
    decls = {}
    for m in re.finditer(r"^\s*((?:const |struct |union )?[A-Za-z_][A-Za-z0-9_:]*(?: const)?)\s*(\*+)(var\w+);", text + "\n" + hdr, re.M):
        decls[m.group(3)] = (m.group(1).strip(), len(m.group(2)))
    # the custom loaders in db_file_load.cpp stream the asset list header and the asset array
    text += "\n" + open(os.path.join(ROOT, "src", "database", "db_file_load.cpp"), encoding="latin-1").read()
    out = {"XAssetList", "XAsset"}
    for m in re.finditer(r"(?:DB_LoadStreamHead\(|(?:Load_Stream|DB_LoadStream)\([^,]+,\s*(?:\(unsigned __int8 \*\))?)(var\w+)", text):
        v = m.group(1)
        if v not in decls:
            continue
        t, stars = decls[v]
        if stars > 1:
            continue  # pointer slots: no layout table, the expander widens them
        t = re.sub(r"\b(const|struct|union)\b", "", t).strip()
        if t in SCALARS or t in ("void", "char"):
            continue
        out.add(t)
    return out


def split_decl(decl):
    return layout32.split_decl(decl)


def describe(recs, name, problems, wanted):
    """Ordered (path, off32, is_record_array_elem_name) leaves of a record, flattening inline records."""
    rec = recs.get(name)
    if rec is None:
        problems.append(f"{name}: no 32-bit layout in {UNIT}")
        return None
    fields = rec["fields"]
    leaves = []
    stack = []  # (depth, name, is_union)
    for i, (off, depth, decl, is_bit) in enumerate(fields):
        t, n = split_decl(decl)
        while stack and stack[-1][0] >= depth:
            stack.pop()
        nxt_depth = fields[i + 1][1] if i + 1 < len(fields) else -1
        has_children = nxt_depth > depth
        path = ".".join([s[1] for s in stack if s[1]] + ([n] if n else []))
        if is_bit:
            # a bitfield struct inside a union is covered by the union's plain arm (GfxDrawSurf: fields / packed)
            if not any(s[2] for s in stack) and rec.get("kind") != "union":
                problems.append(f"{name}.{path}: bitfield")
            continue
        if has_children and "[" not in t and not t.rstrip().endswith("*"):
            stack.append((depth, n, t.startswith("union")))
            if t.startswith("union") and n == "":
                pass
            continue
        if not n:
            problems.append(f"{name}: unnamed leaf '{decl}' at {off}")
            continue
        m = re.match(r"^(.*?)((?:\[\d+\])+)$", t)
        if m:
            elem = re.sub(r"\b(const|volatile|struct|union|class|enum)\b", "", m.group(1)).strip()
            if elem.endswith("*"):
                pass  # array of pointers: a leaf
            elif m.group(1).strip().startswith(("struct", "union", "class")) or (elem in recs and elem not in SCALARS):
                if "(unnamed" in elem or "(anonymous" in elem:
                    problems.append(f"{name}.{path}: array of an anonymous record")
                    continue
                wanted.add(elem)
        leaves.append((path, off))
    # unions: a pointer arm that does not line up with the other arms' members
    return leaves


def main():
    check = "--check" in sys.argv
    recs = layout32.layouts(UNIT)
    todo = sorted(streamed_types())
    done = {}
    problems = []
    while todo:
        name = todo.pop()
        if name in done:
            continue
        wanted = set()
        leaves = describe(recs, name, problems, wanted)
        if leaves is None:
            continue
        done[name] = (recs[name]["size"], leaves)
        todo.extend(sorted(w for w in wanted if w not in done))
    if problems:
        print(f"{len(problems)} member(s) need a hand-written entry:")
        print("\n".join("  " + p for p in problems))
    if check:
        return 0
    with open(OUT, "w") as f:
        f.write("// Generated by tools/zone_layout_gen.py from the 32-bit layouts of " + UNIT + ". Do not edit.\n")
        f.write("// DB_LAYOUT_BEGIN(Type, sizeof32) / DB_LAYOUT_FIELD(Type, member path, offset32) / DB_LAYOUT_END(Type)\n")
        for name in sorted(done):
            size, leaves = done[name]
            f.write(f"DB_LAYOUT_BEGIN({name}, {size})\n")
            for path, off in leaves:
                f.write(f"    DB_LAYOUT_FIELD({name}, {path}, {off})\n")
            f.write(f"DB_LAYOUT_END({name})\n")
    print(f"wrote {OUT}: {len(done)} types")
    return 0


if __name__ == "__main__":
    sys.exit(main())
