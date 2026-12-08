#!/usr/bin/env python3
"""Summarize a BO1_PROFILE sample file (src/platform/posix/sampling_profiler.cpp).

Usage: tools/profile_report.py <samples> <executable> [--thread TID|main] [--top N] [--skip-seconds-not-supported]
Prints, per thread, the sample count, then the functions with the most self samples and the most inclusive samples.
--thread main picks the thread with the most samples (the main loop on a CPU-bound run).
"""
import argparse
import collections
import subprocess
import sys


def symbolize(executable, offsets):
    offsets = sorted(offsets)
    names = {}
    for i in range(0, len(offsets), 4000):
        chunk = offsets[i:i + 4000]
        out = subprocess.run(["addr2line", "-f", "-C", "-e", executable] + [hex(o) for o in chunk],
                             capture_output=True, text=True).stdout.splitlines()
        for o, k in zip(chunk, range(0, len(out), 2)):
            name = out[k]
            names[o] = name if name != "??" else f"?{o:x}"
    return names


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("samples")
    ap.add_argument("executable")
    ap.add_argument("--thread")
    ap.add_argument("--top", type=int, default=40)
    args = ap.parse_args()

    stacks = collections.defaultdict(list)
    for line in open(args.samples):
        parts = line.split()
        if not parts:
            continue
        stacks[int(parts[0])].append(parts[1:])
    threads = sorted(stacks, key=lambda t: -len(stacks[t]))
    total = sum(len(v) for v in stacks.values())
    print(f"{total} samples, threads: " + ", ".join(f"{t}:{len(stacks[t])}" for t in threads[:8]))
    if args.thread == "main":
        threads = threads[:1]
    elif args.thread:
        threads = [int(args.thread)]

    offsets = set()
    for t in threads:
        for st in stacks[t]:
            for f in st:
                if not f.startswith("x"):
                    offsets.add(int(f, 16) - 1)  # return address -> call instruction
    names = symbolize(args.executable, offsets)

    def name(frame):
        return "<external>" if frame.startswith("x") else names.get(int(frame, 16) - 1, frame)

    for t in threads:
        samples = stacks[t]
        self_counts = collections.Counter()
        incl = collections.Counter()
        for st in samples:
            if not st:
                continue
            self_counts[name(st[0])] += 1
            seen = set()
            for f in st:
                n = name(f)
                if n not in seen:
                    seen.add(n)
                    incl[n] += 1
        n = len(samples)
        print(f"\n== thread {t}: {n} samples")
        print("-- self")
        for fn, c in self_counts.most_common(args.top):
            print(f"{100.0 * c / n:6.2f}% {c:7d}  {fn}")
        print("-- inclusive")
        for fn, c in incl.most_common(args.top):
            print(f"{100.0 * c / n:6.2f}% {c:7d}  {fn}")


if __name__ == "__main__":
    sys.exit(main())
