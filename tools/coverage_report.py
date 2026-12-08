#!/usr/bin/env python3
"""Line, function and branch coverage of chosen sources from a gcc --coverage build (gcov JSON).

  python3 tools/coverage_report.py <build dir> <source substring>... [--show] [--functions] [--min-lines N]

Runs gcov on every .gcda below the build dir, merges the results per source file and prints one row per file
whose path contains any of the substrings. --show lists the uncovered lines (and functions never entered), so a test
can be written for each. Exit status 1 when a file's line coverage is below --min-lines (default 0).
"""
import argparse
import re
import gzip
import json
import os
import subprocess
import sys
from collections import defaultdict


GCOV = "gcov"


def gcov_json(gcda, build_dir):
    out = subprocess.run([GCOV, "--json-format", "--stdout", "--branch-probabilities", os.path.abspath(gcda)],
                         cwd=build_dir, capture_output=True)
    for chunk in out.stdout.split(b"\n"):
        chunk = chunk.strip()
        if not chunk:
            continue
        try:
            yield json.loads(chunk)
        except json.JSONDecodeError:
            try:
                yield json.loads(gzip.decompress(chunk))
            except Exception:
                pass


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("build_dir")
    ap.add_argument("sources", nargs="+")
    ap.add_argument("--show", action="store_true")
    ap.add_argument("--functions", action="store_true", help="list every function with its call count")
    ap.add_argument("--min-lines", type=float, default=0.0)
    ap.add_argument("--gcov", default="gcov", help="the gcov matching the compiler (MinGW builds: x86_64-w64-mingw32-gcov-posix)")
    ap.add_argument("--only", metavar="REGEX", help="count only lines inside functions whose demangled name matches")
    args = ap.parse_args()
    only = re.compile(args.only) if args.only else None
    global GCOV
    GCOV = args.gcov

    lines = defaultdict(dict)       # file -> line -> count (max over objects: headers are seen by many)
    branches = defaultdict(dict)    # file -> (line, index) -> count
    functions = defaultdict(dict)   # file -> demangled name -> (line, count)
    ranges = defaultdict(set)       # file -> (start, end) of functions --only selects
    for root, _, files in os.walk(args.build_dir):
        for name in files:
            if not name.endswith(".gcda"):
                continue
            for doc in gcov_json(os.path.join(root, name), root):
                for f in doc.get("files", []):
                    path = os.path.normpath(os.path.join(doc.get("current_working_directory", root), f["file"]))
                    if not any(s in path for s in args.sources):
                        continue
                    for fn in f.get("functions", []):
                        if only and only.search(fn.get("demangled_name", fn["name"])):
                            ranges[path].add((fn["start_line"], fn["end_line"]))
                    for ln in f.get("lines", []):
                        n = ln["line_number"]
                        lines[path][n] = max(lines[path].get(n, 0), ln["count"])
                        for i, br in enumerate(ln.get("branches", [])):
                            if br.get("throw"):
                                continue  # exception edges of library calls: not this code's decisions
                            key = (n, i)
                            branches[path][key] = max(branches[path].get(key, 0), br["count"])
                    for fn in f.get("functions", []):
                        nm = fn.get("demangled_name", fn["name"])
                        if only and not only.search(nm):
                            continue
                        prev = functions[path].get(nm, (fn["start_line"], 0))
                        functions[path][nm] = (fn["start_line"], max(prev[1], fn["execution_count"]))

    if only:  # keep only lines and branches inside the selected functions
        for path in list(lines):
            inside = lambda n: any(a <= n <= b for a, b in ranges[path])
            lines[path] = {n: c for n, c in lines[path].items() if inside(n)}
            branches[path] = {k: c for k, c in branches[path].items() if inside(k[0])}
            if not lines[path]:
                del lines[path]
    failed = False
    print(f"{'file':60} {'lines':>16} {'functions':>14} {'branches':>16}")
    for path in sorted(lines):
        lc = lines[path]
        lhit = sum(1 for c in lc.values() if c)
        fc = functions[path]
        fhit = sum(1 for _, c in fc.values() if c)
        bc = branches[path]
        bhit = sum(1 for c in bc.values() if c)
        pct = 100.0 * lhit / len(lc) if lc else 100.0
        rel = os.path.relpath(path)
        print(f"{rel[-60:]:60} {lhit:6}/{len(lc):<5} {pct:5.1f}% {fhit:5}/{len(fc):<5}"
              f" {bhit:6}/{len(bc):<5} {100.0 * bhit / len(bc) if bc else 100.0:5.1f}%")
        if pct < args.min_lines:
            failed = True
        if args.show:
            missing = sorted(n for n, c in lc.items() if not c)
            if missing:
                ranges, start, prev = [], missing[0], missing[0]
                for n in missing[1:] + [None]:
                    if n is not None and n == prev + 1:
                        prev = n
                        continue
                    ranges.append(f"{start}" if start == prev else f"{start}-{prev}")
                    if n is not None:
                        start = prev = n
                print("    uncovered lines:", ", ".join(ranges))
            for nm, (ln, c) in sorted(fc.items(), key=lambda kv: kv[1][0]):
                if not c:
                    print(f"    never called: {nm} (line {ln})")
            partial = sorted({n for (n, _), c in bc.items() if not c})
            if partial:
                print("    lines with a branch never taken:", ", ".join(map(str, partial)))
        if args.functions:
            for nm, (ln, c) in sorted(fc.items(), key=lambda kv: kv[1][0]):
                print(f"    {c:10}  {nm} (line {ln})")
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
