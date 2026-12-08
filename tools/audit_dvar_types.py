#!/usr/bin/env python3
"""Dvar reads through the wrong member of the dvar value union.

A dvar's value is a union (integer / unsignedInt / value / enabled / vector / string). Reading a float dvar's
`current.integer` gives the float's BITS: the decompile does that on purpose when it copies bits
(`LODWORD(f) = d->current.integer`, `integer = d->current.integer; x = *(float *)&integer`), but converting those bits
as a number is a silent bug. The one that made FX lights a billion units wide:

    clampedRadius = (float)r_dlightMaxFullScreenRadius->current.integer;   // 200.0f -> 1128792064.0

and `string` dvars read through `.integer` keep half of a 64-bit pointer. This script maps every dvar variable to its
_Dvar_Register* type and reports reads through a member of another type, minus the bit-copy idioms above and vector
dvars read through `.value` (= vector[0]). Each report needs a human look; mark a deliberate one with
`// audit:dvar-ok <reason>` on the same line.

usage: python3 tools/audit_dvar_types.py [--all]   (exit 1 when anything is reported)
"""
import os
import re
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
FIELD_TYPES = {
    'integer': {'Int', 'Enum'}, 'unsignedInt': {'Int', 'Enum'}, 'value': {'Float'}, 'enabled': {'Bool'},
    'vector': {'Vec2', 'Vec3', 'Vec4', 'Color', 'LinearRGB'}, 'string': {'String', 'Enum'}, 'integer64': {'Int64'},
}
REGISTER = re.compile(r'\b([A-Za-z_]\w*)\s*=\s*(?:\([^)]*\)\s*)?_?Dvar_Register(Float|Int|Bool|Enum|Vec2|Vec3|Vec4|Color|String|Int64|LinearRGB)\s*\(')
READ = re.compile(r'\b([A-Za-z_]\w*)->(current|latched|reset)\.(integer|unsignedInt|value|enabled|vector|string|integer64)\b')
BIT_COPY = re.compile(r'LODWORD\s*\(|^\s*(?:integer|v\d+|\w+)\s*=\s*\w+->(?:current|latched|reset)\.integer\s*;|\*\s*\(\s*unsigned int\s*\*\s*\)')


def sources():
    for root, _, files in os.walk(os.path.join(ROOT, 'src')):
        if '/libs' in root or 'tracy' in root:
            continue
        for name in files:
            if name.endswith('.cpp'):
                path = os.path.join(root, name)
                with open(path, encoding='latin-1') as f:
                    yield path, f.read()


def main():
    show_all = '--all' in sys.argv
    files = dict(sources())
    types = {}
    for text in files.values():
        for m in REGISTER.finditer(text):
            types.setdefault(m.group(1), set()).add(m.group(2))
    findings = []
    for path, text in sorted(files.items()):
        for number, line in enumerate(text.split('\n'), 1):
            stripped = line.strip()
            if stripped.startswith('//') or 'audit:dvar-ok' in line:
                continue
            for m in READ.finditer(line):
                name, field = m.group(1), m.group(3)
                registered = types.get(name)
                if not registered or len(registered) != 1:
                    continue
                kind = next(iter(registered))
                if kind in FIELD_TYPES[field]:
                    continue
                if not show_all:
                    if field == 'value' and kind in FIELD_TYPES['vector']:
                        continue  # value aliases vector[0]
                    if field == 'integer' and kind in ('Float', 'Vec2', 'Vec3', 'Vec4', 'Color') and BIT_COPY.search(stripped):
                        continue  # a bit copy, reinterpreted later
                findings.append(f'{os.path.relpath(path, ROOT)}:{number}: {name} is {kind}, read as .{field}: {stripped[:120]}')
    for line in findings:
        print(line)
    print(f'{len(findings)} findings', file=sys.stderr)
    return 1 if findings else 0


if __name__ == '__main__':
    sys.exit(main())
