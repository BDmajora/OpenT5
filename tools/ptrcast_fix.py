#!/usr/bin/env python3
"""64-bit pointer-cast triage for the decompiled engine (docs/PORTING_ROADMAP.md, phase 3).

Reads clang's diagnostics from a sweep (tools/posix_build.py --syntax --show --limit 0 > sweep.txt) and, for every
"cast from pointer to smaller type" / "cast to pointer from smaller integer type" site, classifies the cast by the
expression around it:

  arith   the cast's value only feeds arithmetic, a mask, a shift or a comparison with another such value
          (alignment checks, pointer differences, ordering). Safe to widen: (int)p -> (intptr_t)p,
          (unsigned int)p -> (uintptr_t)p. With --apply these are rewritten.
  narrow  a cast to an 8/16-bit type ((_BYTE)p, (unsigned __int8)p): only the low bits are wanted (alignment);
          rewritten to (T)(uintptr_t)p.
  store   the value is stored (assignment, initialiser, argument, return): the destination holds a pointer in a
          32-bit slot. NOT rewritten: the slot has to become pointer-sized (or a handle) by hand.

  python3 tools/ptrcast_fix.py sweep.txt              # report counts per class and per file
  python3 tools/ptrcast_fix.py sweep.txt --apply      # rewrite arith + narrow sites in place
  python3 tools/ptrcast_fix.py sweep.txt --list store # print every store site (file:line: text)
"""
import collections
import os
import re
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))

DIAG = re.compile(r"^(?:\./)?([^:\s]+):(\d+):(\d+): error: (cast from pointer to smaller type|cast to (?:pointer|.*) from smaller integer type)")

INT_TYPES_SIGNED = {"int", "signed int", "__int32", "_BOOL4", "LONG", "INT", "long", "signed __int32"}
INT_TYPES_UNSIGNED = {"unsigned int", "_DWORD", "DWORD", "unsigned __int32", "UINT", "ULONG", "unsigned", "uint32_t", "unsigned long"}
NARROW = {"char", "unsigned char", "_BYTE", "unsigned __int8", "__int8", "signed __int8", "bool", "_WORD", "unsigned __int16",
          "__int16", "short", "unsigned short", "uint8_t", "uint16_t", "BYTE", "WORD", "signed char", "char8_t"}


def read(path):
    with open(os.path.join(ROOT, path), encoding="latin-1") as f:
        return f.read()


def write(path, text):
    with open(os.path.join(ROOT, path), "w", encoding="latin-1") as f:
        f.write(text)


def parse_cast(line, col):
    """col (0-based) points at '(' of '(type)expr'. Returns (type, typeEnd, exprEnd) or None."""
    if col >= len(line) or line[col] != "(":
        return None
    depth = 0
    i = col
    while i < len(line):
        if line[i] == "(":
            depth += 1
        elif line[i] == ")":
            depth -= 1
            if depth == 0:
                break
        i += 1
    if i >= len(line):
        return None
    ctype = " ".join(line[col + 1:i].split())
    # operand: unary prefix ops, then a primary with postfix chains
    j = i + 1
    while j < len(line) and line[j] == " ":
        j += 1
    k = j
    while k < len(line) and line[k] in "&*!~-+":
        k += 1
    if k < len(line) and line[k] == "(":
        d = 0
        while k < len(line):
            if line[k] == "(":
                d += 1
            elif line[k] == ")":
                d -= 1
                if d == 0:
                    k += 1
                    break
            k += 1
    elif k < len(line) and line[k] == '"':
        k += 1
        while k < len(line) and line[k] != '"':
            k += 2 if line[k] == "\\" else 1
        k += 1
    else:
        m = re.match(r"[A-Za-z_][A-Za-z0-9_:]*|[0-9]+[A-Za-z0-9]*", line[k:])
        if not m:
            return None
        k += m.end()
    # postfix: -> . [] ()
    while True:
        m = re.match(r"\s*(->|\.)\s*[A-Za-z_][A-Za-z0-9_]*", line[k:])
        if m:
            k += m.end()
            continue
        m = re.match(r"\s*[\[(]", line[k:])
        if m:
            open_ch = line[k + m.end() - 1]
            close_ch = "]" if open_ch == "[" else ")"
            d = 0
            p = k + m.end() - 1
            while p < len(line):
                if line[p] == open_ch:
                    d += 1
                elif line[p] == close_ch:
                    d -= 1
                    if d == 0:
                        break
                p += 1
            if p >= len(line):
                return None
            k = p + 1
            continue
        break
    return ctype, i + 1, k


ARITH_AFTER = re.compile(r"^\s*(\+|-(?!>)|\*(?!=)|/|%|&(?!&)|\||\^|<<|>>|<=|>=|<(?!<)|>(?!>)|==|!=)")
ARITH_BEFORE = re.compile(r"(\+|-|\*|/|%|&|\||\^|<<|>>|<=|>=|<|>|==|!=)\s*$")


def classify(line, col, kind):
    pc = parse_cast(line, col)
    if not pc:
        return "unknown", None
    ctype, tend, eend = pc
    before = line[:col]
    after = line[eend:]
    if kind == "p2i":
        if ctype in NARROW:
            return "narrow", pc
        # ARITH_BEFORE has no plain '=' or compound assignment, so "x = (int)p;" and "x += (int)p" stay stores
        arith = bool(ARITH_AFTER.match(after)) or bool(ARITH_BEFORE.search(before.rstrip("( ")))
        if arith and (ctype in INT_TYPES_SIGNED or ctype in INT_TYPES_UNSIGNED):
            return "arith", pc
        return "store", pc
    else:
        return "i2p", pc


def main():
    if len(sys.argv) < 2:
        print(__doc__)
        return 2
    sweep = sys.argv[1]
    apply = "--apply" in sys.argv
    want = sys.argv[sys.argv.index("--list") + 1] if "--list" in sys.argv else None

    sites = {}
    for line in open(sweep, encoding="latin-1"):
        m = DIAG.match(line)
        if not m:
            continue
        f, ln, col, msg = m.group(1), int(m.group(2)), int(m.group(3)), m.group(4)
        f = f.replace("//", "/")
        kind = "p2i" if msg.startswith("cast from pointer") else "i2p"
        sites[(f, ln, col)] = kind

    by_class = collections.Counter()
    by_file = collections.defaultdict(collections.Counter)
    edits = collections.defaultdict(list)
    listing = []
    cache = {}
    for (f, ln, col), kind in sorted(sites.items()):
        if f not in cache:
            try:
                cache[f] = read(f).split("\n")
            except FileNotFoundError:
                continue
        lines = cache[f]
        if ln - 1 >= len(lines):
            continue
        text = lines[ln - 1]
        # clang columns count tabs as one column, like Python indices
        cls, pc = classify(text, col - 1, kind)
        by_class[cls] += 1
        by_file[f][cls] += 1
        if want and cls == want:
            listing.append(f"{f}:{ln}: {text.strip()[:200]}")
        if apply and pc and cls in ("arith", "narrow"):
            edits[(f, ln)].append((col - 1, cls, pc))

    if apply:
        changed = 0
        for (f, ln), es in edits.items():
            lines = cache[f]
            text = lines[ln - 1]
            for col, cls, (ctype, tend, eend) in sorted(es, reverse=True):
                if cls == "arith":
                    wide = "intptr_t" if ctype in INT_TYPES_SIGNED else "uintptr_t"
                    text = text[:col] + f"({wide})" + text[tend:]
                else:
                    text = text[:tend] + "(uintptr_t)" + text[tend:]
                changed += 1
            lines[ln - 1] = text
        for f in {f for f, _ in edits}:
            write(f, "\n".join(cache[f]))
        print(f"rewrote {changed} casts in {len({f for f, _ in edits})} files")

    if listing:
        print("\n".join(listing))
    else:
        print("classes:", dict(by_class))
        for f, c in sorted(by_file.items(), key=lambda kv: -sum(kv[1].values()))[:40]:
            print(f"  {sum(c.values()):5} {f} {dict(c)}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
