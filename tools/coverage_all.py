#!/usr/bin/env python3
"""Line coverage of every Make test suite, per source file.

  python3 tools/coverage_all.py [--suite NAME]... [--filter SUBSTRING]... [--min PERCENT] [--show]

Rebuilds each suite under tests/ with gcc --coverage, runs its check target, merges gcov results for the
repository sources the suite compiled and prints one row per file plus a total. The suites are cleaned before and
after, so a normal build is not left instrumented. --min fails when any listed file is below the percentage.
"""
import argparse
import json
import os
import subprocess
import sys
from collections import defaultdict

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
# Suites whose Makefile takes CXX and SAN and builds into tests/<suite>/build.
SUITES = ["layout", "physics", "zone", "snd_out", "platform", "sound", "memfile", "demonware", "universal"]


def run(cmd, cwd):
    return subprocess.run(cmd, cwd=cwd, capture_output=True, text=True)


def gcov_lines(build_dir):
    """Returns {source path: {line: count}} for every .gcda below build_dir."""
    merged = defaultdict(dict)
    for dirpath, _, files in os.walk(build_dir):
        for name in files:
            if not name.endswith(".gcda"):
                continue
            out = subprocess.run(["gcov", "--json-format", "--stdout", os.path.join(dirpath, name)],
                                 cwd=dirpath, capture_output=True)
            for chunk in out.stdout.split(b"\n"):
                chunk = chunk.strip()
                if not chunk:
                    continue
                try:
                    data = json.loads(chunk)
                except json.JSONDecodeError:
                    continue
                for f in data.get("files", []):
                    path = os.path.normpath(os.path.join(data.get("current_working_directory", dirpath), f["file"]))
                    if not path.startswith(ROOT) or "/tests/" in path or "/src/libs/" in path:
                        continue
                    lines = merged[os.path.relpath(path, ROOT)]
                    for line in f.get("lines", []):
                        n = line["line_number"]
                        lines[n] = max(lines.get(n, 0), line["count"])
    return merged


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--suite", action="append", help="suites to measure (default: all)")
    ap.add_argument("--filter", action="append", default=[], help="only report sources containing this substring")
    ap.add_argument("--min", type=float, default=0.0, help="fail when a reported file is below this line percentage")
    ap.add_argument("--show", action="store_true", help="list the uncovered lines of each reported file")
    args = ap.parse_args()
    total = defaultdict(dict)
    failed_suites = []
    for suite in args.suite or SUITES:
        suite_dir = os.path.join(ROOT, "tests", suite)
        if not os.path.isfile(os.path.join(suite_dir, "Makefile")):
            continue
        run(["make", "clean"], suite_dir)
        result = run(["make", "CXX=g++", "CC=gcc", "SAN=--coverage -O0 -ffunction-sections -fdata-sections -Wl,--gc-sections", "check"], suite_dir)
        if result.returncode:
            failed_suites.append(suite)
            sys.stderr.write(result.stdout[-2000:] + result.stderr[-2000:])
        for path, lines in gcov_lines(os.path.join(suite_dir, "build")).items():
            target = total[path]
            for n, count in lines.items():
                target[n] = max(target.get(n, 0), count)
        run(["make", "clean"], suite_dir)
    covered_all = lines_all = 0
    below = []
    print(f"{'file':70} {'lines':>7} {'covered':>8} {'percent':>8}")
    for path in sorted(total):
        if args.filter and not any(f in path for f in args.filter):
            continue
        lines = total[path]
        covered = sum(1 for c in lines.values() if c > 0)
        percent = 100.0 * covered / len(lines) if lines else 100.0
        covered_all += covered
        lines_all += len(lines)
        print(f"{path:70} {len(lines):7} {covered:8} {percent:7.1f}%")
        if args.show and covered < len(lines):
            print("    uncovered: " + " ".join(str(n) for n in sorted(n for n, c in lines.items() if c == 0)))
        if percent < args.min:
            below.append(path)
    percent_all = 100.0 * covered_all / lines_all if lines_all else 100.0
    print(f"{'total':70} {lines_all:7} {covered_all:8} {percent_all:7.1f}%")
    if failed_suites:
        print("suites that failed: " + ", ".join(failed_suites))
    if below:
        print(f"{len(below)} files below {args.min}%")
    return 1 if failed_suites or below else 0


if __name__ == "__main__":
    sys.exit(main())
