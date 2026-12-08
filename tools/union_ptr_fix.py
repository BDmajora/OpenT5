#!/usr/bin/env python3
"""Move pointers the decompile stored in a union's int member onto the union's pointer member (64-bit port).

Hex-Rays often writes a union's pointer through its int member: `u.intValue = (int)ptr;`, read back as
`(T *)u.intValue`. On 64-bit only the pointer member is wide enough. Given the flagged lines from a sweep
(tools/posix_build.py --syntax --show --limit 0 > sweep.txt), this rewrites, on those lines only:

    E.INT = (int)RHS;          ->  E.PTR = (PTRTYPE)(RHS);
    (T *)E.INT                 ->  (T *)E.PTR
    *(T *)E.INT                ->  *(T *)E.PTR
    (T *)(E.INT + N)           ->  (T *)(E.PTR + N)      (PTR must be a char pointer for this to keep byte math)

  python3 tools/union_ptr_fix.py sweep.txt INT PTR PTRTYPE [path-filter]
  e.g. python3 tools/union_ptr_fix.py s.txt intValue codePosValue "const char *" src/clientscript
"""
import re
import sys
import os
import collections

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
DIAG = re.compile(r"^(?:\./)?([^:\s]+):(\d+):\d+: error: (cast from pointer to smaller type|cast to .* from smaller integer type)")
CHAIN = r"((?:[A-Za-z_]\w*|\))(?:(?:\.|->)[A-Za-z_]\w*|\[[^\[\]]*\])*)"


def main():
    sweep, intm, ptrm, ptrtype = sys.argv[1:5]
    filt = sys.argv[5] if len(sys.argv) > 5 else ""
    lines_by_file = collections.defaultdict(set)
    for line in open(sweep, encoding="latin-1"):
        m = DIAG.match(line)
        if m and filt in m.group(1):
            lines_by_file[m.group(1).replace("//", "/")].add(int(m.group(2)))
    total = 0
    for f, lns in lines_by_file.items():
        path = os.path.join(ROOT, f)
        text = open(path, encoding="latin-1").read().split("\n")
        changed = False
        for ln in lns:
            l = text[ln - 1]
            o = l
            # E.INT = (int)RHS;  (also unsigned int / _DWORD casts)
            l = re.sub(CHAIN + r"(\.|->)" + intm + r"\s*=\s*\((?:unsigned int|int|_DWORD|DWORD|unsigned __int32)\)\s*(.+?);",
                       lambda m: f"{m.group(1)}{m.group(2)}{ptrm} = ({ptrtype})({m.group(3)});", l)
            # casts of E.INT to a pointer type
            l = re.sub(r"(\(\s*(?:const\s+)?[\w\s]+?\s*\*+\s*\)\s*\(?\s*)" + CHAIN + r"(\.|->)" + intm + r"\b",
                       lambda m: f"{m.group(1)}{m.group(2)}{m.group(3)}{ptrm}", l)
            if l != o:
                text[ln - 1] = l
                changed = True
                total += 1
        if changed:
            open(path, "w", encoding="latin-1").write("\n".join(text))
    print(f"{total} lines rewritten ({intm} -> {ptrm})")


if __name__ == "__main__":
    main()
