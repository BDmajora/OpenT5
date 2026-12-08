#!/usr/bin/env python3
"""Run zone_file_test on retail fastfiles: run_zones.py <zone_file_test> <zone dir> [name filter...]"""
import os, subprocess, sys, tempfile, zlib
exe, root, filters = sys.argv[1], sys.argv[2], sys.argv[3:]
paths = sorted(os.path.join(d, f) for d, _, fs in os.walk(root) for f in fs if f.endswith(".ff"))
if filters:
    paths = [p for p in paths if any(x in os.path.basename(p) for x in filters)]
if not paths:
    sys.exit(f"no fastfiles under {root}")
bad = 0
for p in paths:
    raw = open(p, "rb").read()
    if raw[:8] != b"IWffu100":
        print("skip", p); continue
    data = zlib.decompressobj().decompress(raw[12:])
    size = int.from_bytes(data[:4], "little")
    with tempfile.NamedTemporaryFile() as t:
        t.write(data[:36 + size]); t.flush()
        try:
            r = subprocess.run([exe, t.name], capture_output=True, text=True, errors="replace", timeout=600)
            rc, out, err = r.returncode, r.stdout, r.stderr
        except subprocess.TimeoutExpired:
            rc, out, err = -1, "", "timeout"
    bad += rc != 0
    print(f"{os.path.basename(p)}: rc={rc}\n{out}" + (err[-2500:] if rc or os.environ.get('ZONE_VERBOSE') else ""), end="", flush=True)
print(f"{len(paths) - bad}/{len(paths)} zones")
sys.exit(1 if bad else 0)
