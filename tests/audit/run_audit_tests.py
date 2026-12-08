#!/usr/bin/env python3
"""Tests for the 64-bit port's AST audits: audit_size_literals, audit_raw_offsets, audit_ptrdiff_scale, audit_int2ptr,
audit_width_macros, audit_tail_subscripts, audit_ptr_slots, audit_union_copy, audit_byte_buffer, audit_worker_cmds, audit_fnptr_abi, audit_fnptr_retype and audit_overaligned_cast (all under tools/).

1. Detector tests: each tool runs on a synthetic fixture whose defective lines are marked `// EXPECT: <KIND>`. The set of
   reported lines (and kinds, for the size audit) must equal the marked set exactly, so a detector that stops finding
   things, or starts flagging correct code, fails here before it is trusted on the project.
2. Project gate (--project): every tool runs over every translation unit and must report nothing. A new hard-coded
   32-bit size, raw structure offset, literal element size in index arithmetic, integer-to-pointer cast, size-derived
   HIBYTE/HIWORD/HIDWORD on a widened type, past-the-end structure subscript or pointer slot read through a 4-byte
   integer (or a variable viewed as a larger type) anywhere in the source fails this check.

  python3 tests/audit/run_audit_tests.py             # detector tests only (a few seconds)
  python3 tests/audit/run_audit_tests.py --project   # also the project-wide gate, Release and Debug (about 1 min)
"""
import argparse
import json
import os
import re
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(HERE))
TOOLS = os.path.join(ROOT, "tools")


def expected(path):
    out = {}
    for i, line in enumerate(open(path, encoding="utf-8"), 1):
        m = re.search(r"//\s*EXPECT:\s*([A-Z]+)", line)
        if m:
            out[i] = m.group(1)
    return out


def run_tool(script, args):
    with tempfile.NamedTemporaryFile(suffix=".json", delete=False) as fh:
        out = fh.name
    p = subprocess.run([sys.executable, os.path.join(TOOLS, script), "--json", out] + args, cwd=ROOT, capture_output=True, text=True)
    try:
        with open(out) as result:
            findings = json.load(result)
    except (OSError, ValueError):
        findings = None
    finally:
        os.unlink(out)
    if p.returncode not in (0, 1) or not isinstance(findings, list):
        print(p.stdout + p.stderr)
        raise SystemExit("%s did not produce a valid audit result (exit %d)" % (script, p.returncode))
    return findings


def check(name, want, got, with_kinds):
    ok = True
    for line in sorted(set(want) | set(got)):
        if line not in got:
            print("FAIL %s: line %d expected %s but nothing was reported" % (name, line, want[line]))
            ok = False
        elif line not in want:
            print("FAIL %s: line %d reported (%s) but is not marked EXPECT" % (name, line, got[line]))
            ok = False
        elif with_kinds and want[line] != got[line]:
            print("FAIL %s: line %d expected %s, reported %s" % (name, line, want[line], got[line]))
            ok = False
    if ok:
        print("PASS %s: %d defective lines found, no false positives" % (name, len(want)))
    return ok


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--project", action="store_true", help="also run both audits over the whole project")
    args = ap.parse_args()
    ok = True

    fx = os.path.join(HERE, "fixtures", "size_defects.cpp")
    got = {f["line"]: f["kind"] for f in run_tool("audit_size_literals.py", ["--file", fx])}
    ok &= check("audit_size_literals fixture", expected(fx), got, True)

    fx = os.path.join(HERE, "fixtures", "raw_offsets.cpp")
    want = {line: "RAW" for line in expected(fx)}
    got = {f["line"]: "RAW" for f in run_tool("audit_raw_offsets.py", ["--file", fx])}
    ok &= check("audit_raw_offsets fixture", want, got, False)

    fx = os.path.join(HERE, "fixtures", "ptrdiff_scale.cpp")
    want = {line: "PTRDIFF" for line in expected(fx)}
    got = {f["line"]: "PTRDIFF" for f in run_tool("audit_ptrdiff_scale.py", ["--file", fx])}
    ok &= check("audit_ptrdiff_scale fixture", want, got, False)

    fx = os.path.join(HERE, "fixtures", "int2ptr.cpp")
    want = {line: "INT2PTR" for line in expected(fx)}
    got = {f["line"]: "INT2PTR" for f in run_tool("audit_int2ptr.py", ["--file", fx])}
    ok &= check("audit_int2ptr fixture", want, got, False)

    fx = os.path.join(HERE, "fixtures", "width_macros.cpp")
    want = {line: "HIGH_PART" for line in expected(fx)}
    got = {f["line"]: "HIGH_PART" for f in run_tool("audit_width_macros.py", ["--file", fx])}
    ok &= check("audit_width_macros fixture", want, got, False)

    fx = os.path.join(HERE, "fixtures", "tail_subscripts.cpp")
    want = {line: "TAIL_SUBSCRIPT" for line in expected(fx)}
    got = {f["line"]: "TAIL_SUBSCRIPT" for f in run_tool("audit_tail_subscripts.py", ["--file", fx])}
    ok &= check("audit_tail_subscripts fixture", want, got, False)

    fx = os.path.join(HERE, "fixtures", "union_copy.cpp")
    want = {line: "PARTIAL" for line in expected(fx)}
    got = {f["line"]: "PARTIAL" for f in run_tool("audit_union_copy.py", ["--file", fx])}
    ok &= check("audit_union_copy fixture", want, got, False)

    fx = os.path.join(HERE, "fixtures", "byte_buffer.cpp")
    want = {line: "BUFFER" for line in expected(fx)}
    got = {f["line"]: "BUFFER" for f in run_tool("audit_byte_buffer.py", ["--file", fx])}
    ok &= check("audit_byte_buffer fixture", want, got, False)

    fx = os.path.join(HERE, "fixtures", "worker_cmds.cpp")
    want = {line: "WORKER" for line in expected(fx)}
    got = {f["line"]: "WORKER" for f in run_tool("audit_worker_cmds.py", ["--file", fx])}
    ok &= check("audit_worker_cmds fixture", want, got, False)

    fx = os.path.join(HERE, "fixtures", "fnptr_abi.cpp")
    want = {line: "FNPTR" for line in expected(fx)}
    got = {f["line"]: "FNPTR" for f in run_tool("audit_fnptr_abi.py", ["--file", fx])}
    ok &= check("audit_fnptr_abi fixture", want, got, False)

    fx = os.path.join(HERE, "fixtures", "fnptr_retype.cpp")
    want = {line: "RETYPE" for line in expected(fx)}
    got = {f["line"]: "RETYPE" for f in run_tool("audit_fnptr_retype.py", ["--file", fx])}
    ok &= check("audit_fnptr_retype fixture", want, got, False)

    fx = os.path.join(HERE, "fixtures", "ptr_slots.cpp")
    want = {line: "SLOT" for line in expected(fx)}  # kinds contain an underscore, which the EXPECT marker pattern does not take
    got = {f["line"]: "SLOT" for f in run_tool("audit_ptr_slots.py", ["--file", fx])}
    ok &= check("audit_ptr_slots fixture", want, got, False)

    fx = os.path.join(HERE, "fixtures", "overaligned_cast.cpp")
    want = {line: "OVERALIGNED" for line in expected(fx)}
    got = {f["line"]: "OVERALIGNED" for f in run_tool("audit_overaligned_cast.py", ["--file", fx])}
    ok &= check("audit_overaligned_cast fixture", want, got, False)

    if args.project:
        for script, label in (("audit_size_literals.py", "size literals"), ("audit_raw_offsets.py", "raw offsets"),
                              ("audit_ptrdiff_scale.py", "pointer-difference scales"),
                              ("audit_int2ptr.py", "integer-to-pointer casts"),
                              ("audit_width_macros.py", "size-derived high-part macros"),
                              ("audit_tail_subscripts.py", "past-the-end structure subscripts"),
                              ("audit_ptr_slots.py", "pointer slots viewed through other widths"),
                              ("audit_union_copy.py", "partial copies of pointer-sized value unions"),
                              ("audit_byte_buffer.py", "raw offsets and strides into byte buffers viewed as structures"),
                              ("audit_worker_cmds.py", "job-queue command data sizes"),
                              ("audit_fnptr_abi.py", "function-pointer casts that change argument registers"),
                              ("audit_fnptr_retype.py", "slot indexes on callback parameters retyped by casts"),
                              ("audit_overaligned_cast.py", "casts that raise alignment to 16 bytes")):
            for config in ("release", "debug"):  # debug compiles the assertion bodies, which NDEBUG removes
                findings = run_tool(script, ["--config", config])
                if findings:
                    ok = False
                    print("FAIL project %s (%s): %d findings, first: %s:%s" % (label, config, len(findings), findings[0]["file"], findings[0]["line"]))
                else:
                    print("PASS project %s (%s): 0 findings in every translation unit" % (label, config))
        # dvar value-union reads through a member of another type (source scan, no compile configuration)
        import subprocess
        dvar = subprocess.run([sys.executable, os.path.join(ROOT, "tools", "audit_dvar_types.py")],
                              capture_output=True, text=True)
        if dvar.returncode:
            ok = False
            print("FAIL project dvar union reads: %s" % (dvar.stdout.strip().splitlines() or ["?"])[0])
        else:
            print("PASS project dvar union reads: 0 findings")
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
