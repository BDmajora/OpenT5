#!/usr/bin/env python3
"""32-bit struct layouts of the decompiled engine, for turning hardcoded byte offsets into offsetof() (64-bit port).

The decompile is full of byte offsets taken from the original 32-bit x86 (MSVC) build: field tables such as
weaponDefFields ({ "gunModel", 2284, 10 }), and raw accesses like *(float *)((char *)p + 52). Those offsets are
wrong in any build whose layout differs (64-bit: pointers are 8 bytes). This tool compiles a unit as 32-bit x86
with MSVC-compatible struct layout (-m32 -malign-double -mms-bitfields -mlong-double-64), reads clang's record
layout dump, and maps "struct S, byte offset N" back to a member designator, so the code can say
offsetof(S, member.path[3]) and be right on every target.

  python3 tools/layout32.py dump  <unit.cpp> <Struct>            # print the flattened 32-bit layout
  python3 tools/layout32.py where <unit.cpp> <Struct> <offset>... # member designator for each offset
  python3 tools/layout32.py table <unit.cpp> <Struct> <file> <tableName> [--apply]
        # rewrite a cspField_t-style table { "name", OFFSET, type } to use offsetof(Struct, ...)

C++ classes with base classes can differ from MSVC (Itanium reuses base tail padding); plain data structs match.
"""
import os
import re
import subprocess
import sys
import functools

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
SCRATCH = os.environ.get("LAYOUT32_SCRATCH", os.path.join(ROOT, "build", "layout32"))

SCALAR_SIZES = {
    "char": 1, "signed char": 1, "unsigned char": 1, "_Bool": 1, "bool": 1, "char8_t": 1,
    "short": 2, "unsigned short": 2, "wchar_t": 2, "char16_t": 2,
    "int": 4, "unsigned int": 4, "long": 4, "unsigned long": 4, "float": 4, "char32_t": 4,
    "long long": 8, "unsigned long long": 8, "double": 8, "long double": 8,
    "__int128": 16,
}


def flags():
    inc = os.path.join(SCRATCH, "m32inc")
    os.makedirs(os.path.join(inc, "gnu"), exist_ok=True)
    stub = os.path.join(inc, "gnu", "stubs-32.h")
    if not os.path.exists(stub):
        open(stub, "w").close()
    return ["-m32", "-malign-double", "-mms-bitfields", "-mlong-double-64", "-std=gnu++20", "-fsyntax-only",
            "-nostdinc++", "-isystem", "/usr/include/c++/15", "-isystem", "/usr/include/x86_64-linux-gnu/c++/15",
            "-isystem", inc, "-isystem", "/usr/include/x86_64-linux-gnu", "-include", "src/platform/pcompat.h",
            "-Wno-everything", "-Wno-c++11-narrowing", "-DBO1_MP", "-DBO1_POSIX", "-DNDEBUG",
            "-Isrc/platform/posix/include", "-I.", "-Isrc", "-Isrc/libs", "-Isrc/libs/libtomcrypt-1.17/src/headers",
            "-Isrc/libs/libtommath-1.0", "-Xclang", "-fdump-record-layouts", "-Xclang", "-fdump-record-layouts-complete"]


@functools.lru_cache(maxsize=None)
def layouts(unit):
    p = subprocess.run(["clang++"] + flags() + [unit], cwd=ROOT, capture_output=True, text=True, errors="replace")
    recs = {}
    cur = None
    for line in p.stdout.splitlines():
        if line.startswith("*** Dumping AST Record Layout"):
            cur = None
            continue
        m = re.match(r"^\s*(\d+)(?::(\d+)-(\d+))? \|( *)(.*)$", line)
        if m:
            off = int(m.group(1))
            depth = len(m.group(4))
            decl = m.group(5).strip()
            if cur is None:
                name = re.sub(r"^(struct|union|class) ", "", decl)
                cur = {"name": name, "kind": decl.split(" ")[0], "fields": []}
                recs.setdefault(name, cur)
                continue
            cur["fields"].append((off, depth, decl, m.group(2) is not None))
            continue
        m = re.match(r"^\s*\| \[sizeof=(\d+), (?:dsize=\d+, )?align=(\d+)", line)
        if m and cur is not None:
            cur["size"] = int(m.group(1))
            cur["align"] = int(m.group(2))
    return recs


def split_decl(decl):
    """'const char * szName' -> ('const char *', 'szName'); 'float[2] v' -> ('float[2]', 'v')."""
    m = re.match(r"^(.*?)\s*([A-Za-z_]\w*)$", decl)
    if not m:
        return decl, ""
    return m.group(1).strip(), m.group(2)


def type_size(recs, t):
    t = t.strip()
    m = re.match(r"^(.*)\[(\d+)\]$", t)
    if m:
        e = type_size(recs, m.group(1))
        return e * int(m.group(2)) if e else None
    if t.endswith("*") or t.endswith("&"):
        return 4
    base = re.sub(r"\b(const|volatile|struct|union|enum|class)\b", "", t).strip()
    base = re.sub(r"\s+", " ", base)
    if base in SCALAR_SIZES:
        return SCALAR_SIZES[base]
    if base in recs and "size" in recs[base]:
        return recs[base]["size"]
    if t.startswith("enum "):
        return 4
    if base.startswith("__m128") or base == "hybrid_vector":
        return 16
    if base == "__m64":
        return 8
    return None  # enums and typedefs the dump spells out are resolved by the caller


def _norm(x):
    return re.sub(r"[^a-z0-9]", "", x.lower())


def _score(path, key):
    """Higher when the member path looks like the table key (picks the right arm of a union)."""
    if not key:
        return 0
    k = _norm(key)
    leaf = _norm(re.sub(r"\[\d+\]", "", path.split(".")[-1]))
    for pre in ("sz", "b", "i", "f", "v", "p", "n", "e", "fl"):
        if leaf.startswith(pre) and k == leaf[len(pre):]:
            return 3
    if k == leaf:
        return 3
    if k in _norm(path) or (leaf and leaf in k):
        return 2
    return 0


def resolve(recs, struct, offset, key=None):
    """Member designator for a byte offset inside struct (32-bit layout), or None."""
    cands = _resolve_all(recs, struct, offset)
    if not cands:
        return None
    cands.sort(key=lambda c: (_score(c[1], key), c[0]), reverse=True)
    return cands[0][1]


def _resolve_all(recs, struct, offset):
    rec = recs.get(struct)
    if not rec:
        return None
    fields = rec["fields"]
    cands = []
    # walk flattened fields keeping a path stack by depth
    stack = []
    for k, (off, depth, decl, is_bit) in enumerate(fields):
        t, n = split_decl(decl)
        while stack and stack[-1][0] >= depth:
            stack.pop()
        stack.append((depth, n, t, off))
        size = type_size(recs, t)
        if size is None:
            nxt = next((f[0] for f in fields[k + 1:] if f[1] <= depth), rec.get("size", off))
            size = nxt - off if nxt > off else None
        is_record = t.split(" ")[0] in ("struct", "union", "class") and "[" not in t and not t.endswith("*")
        if off == offset and not is_record and not is_bit:
            cands.append((depth, ".".join(x[1] for x in stack if x[1])))
        if size and off < offset < off + size and "[" in t:
            m = re.match(r"^(.*)\[(\d+)\]$", t)
            elem_t = m.group(1)
            # multi-dimensional arrays: peel one dimension at a time
            elem_size = type_size(recs, elem_t)
            if elem_size:
                idx = (offset - off) // elem_size
                rem = (offset - off) - idx * elem_size
                names = [s[1] for s in stack]
                inner = ""
                et = elem_t
                while rem and re.match(r"^(.*)\[(\d+)\]$", et):
                    mm = re.match(r"^(.*)\[(\d+)\]$", et)
                    sub_t = mm.group(1)
                    sub_size = type_size(recs, sub_t)
                    if not sub_size:
                        break
                    j = rem // sub_size
                    rem -= j * sub_size
                    inner += f"[{j}]"
                    et = sub_t
                names = [x for x in names if x]
                if rem == 0:
                    cands.append((depth + 0.5, ".".join(names) + f"[{idx}]" + inner))
                else:
                    base = re.sub(r"\b(const|volatile|struct|union|class)\b", "", et).strip()
                    for d2, sub in _resolve_all(recs, base, rem):
                        cands.append((depth + 0.5 + d2, ".".join(names) + f"[{idx}]" + inner + "." + sub))
    return cands


def main():
    if len(sys.argv) < 4:
        print(__doc__)
        return 2
    cmd, unit, struct = sys.argv[1], sys.argv[2], sys.argv[3]
    recs = layouts(unit)
    if struct not in recs:
        print(f"no layout for {struct} in {unit} (is the struct complete/used there?)")
        return 1
    if cmd == "dump":
        print(f"{struct}: sizeof={recs[struct].get('size')}")
        for off, depth, decl, _ in recs[struct]["fields"]:
            print(f"{off:6} {'  ' * depth}{decl}")
    elif cmd == "where":
        for o in sys.argv[4:]:
            print(o, resolve(recs, struct, int(o, 0)))
    elif cmd == "table":
        path, table = sys.argv[4], sys.argv[5]
        apply = "--apply" in sys.argv
        text = open(os.path.join(ROOT, path), encoding="latin-1").read()
        start = re.search(r"\b" + re.escape(table) + r"\s*\[\s*\d*\s*\]\s*=\s*\{", text)
        if not start:
            print("table not found")
            return 1
        depth = 0
        i = start.end() - 1
        while i < len(text):
            if text[i] == "{":
                depth += 1
            elif text[i] == "}":
                depth -= 1
                if depth == 0:
                    break
            i += 1
        body = text[start.end():i]
        missing = []

        def rep(m):
            off = int(m.group(2), 0)
            if off == 0:
                return m.group(0)  # offset 0 is the same on every target (and often a placeholder)
            d = resolve(recs, struct, off, m.group(1).strip('"'))
            if d is None:
                missing.append((m.group(1), off))
                return m.group(0)
            return f'{{ {m.group(1)}, offsetof({struct}, {d}),'

        new_body = re.sub(r'\{\s*("[^"]*")\s*,\s*(0x[0-9A-Fa-f]+|\d+)\s*,', rep, body)
        n = len(re.findall(r"offsetof\(", new_body)) - len(re.findall(r"offsetof\(", body))
        print(f"{n} entries resolved, {len(missing)} unresolved")
        for name, off in missing[:40]:
            print(f"  unresolved {name} @ {off}")
        if apply:
            text = text[:start.end()] + new_body + text[i:]
            if "<cstddef>" not in text and "<stddef.h>" not in text:
                text = "#include <cstddef>\n" + text
            open(os.path.join(ROOT, path), "w", encoding="latin-1").write(text)
    return 0


if __name__ == "__main__":
    sys.exit(main())
