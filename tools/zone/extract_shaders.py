#!/usr/bin/env python3
"""Extract the Direct3D 9 shader bytecode stored in Black Ops fastfiles (a test corpus for src/gfx_rhi/shader).

A PC fastfile is 'IWffu100', a little-endian version (473 for Black Ops), then one zlib stream holding the zone.
Shaders sit in the zone as raw SM2/SM3 token streams: a version token (0xFFFE0xxx vertex, 0xFFFF0xxx pixel),
instructions and comments, and the end token 0x0000FFFF. This finds them by walking the token stream from each
version token and keeps the ones that parse, deduplicated by content.

  python3 tools/zone/extract_shaders.py <zone.ff>... -o build/shaders
"""
import argparse
import hashlib
import os
import re
import struct
import sys
import zlib

VERSIONS = {0x0200, 0x0201, 0x0300}  # 2_0, 2_x/2_a, 3_0


def load_zone(path):
    data = open(path, "rb").read()
    if data[:8] not in (b"IWffu100", b"IWff0100"):
        raise ValueError(f"{path}: not a fastfile ({data[:8]!r})")
    version = struct.unpack_from("<I", data, 8)[0]
    return version, zlib.decompress(data[12:])


def walk(buf, start):
    """Return the end offset (exclusive) of a token stream starting at start, or None if it is not one."""
    n = len(buf)
    pos = start + 4
    while pos + 4 <= n:
        tok = struct.unpack_from("<I", buf, pos)[0]
        if tok == 0x0000FFFF:
            return pos + 4
        op = tok & 0xFFFF
        if op == 0xFFFE:  # comment: length in dwords in bits 16..30
            length = (tok >> 16) & 0x7FFF
            pos += 4 + 4 * length
            continue
        if op == 0xFFFD:  # phase
            pos += 4
            continue
        if op > 0x60 and op not in (0x51,):  # SM3 opcodes stay below 0x60 (texldl 0x5F, def 0x51)
            return None
        length = (tok >> 24) & 0x0F  # SM2+: instruction length in dwords excluding the opcode token
        if length > 8:
            return None
        pos += 4 + 4 * length
    return None


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("zones", nargs="+")
    ap.add_argument("-o", "--out", default="build/shaders")
    args = ap.parse_args()
    os.makedirs(args.out, exist_ok=True)
    seen = set()
    total = {"vs": 0, "ps": 0}
    for z in args.zones:
        version, zone = load_zone(z)
        found = 0
        for m in re.finditer(rb"[\x00\x01][\x02\x03][\xfe\xff]\xff", zone):
            start = m.start()
            tok = struct.unpack_from("<I", zone, start)[0]
            if (tok & 0xFFFF) not in VERSIONS:
                continue
            end = walk(zone, start)
            if end is None or end - start < 16:
                continue
            blob = zone[start:end]
            h = hashlib.sha1(blob).hexdigest()[:16]
            if h in seen:
                continue
            seen.add(h)
            kind = "vs" if (tok >> 16) == 0xFFFE else "ps"
            total[kind] += 1
            found += 1
            open(os.path.join(args.out, f"{kind}_{(tok & 0xFF00) >> 8}{tok & 0xFF}_{h}.bin"), "wb").write(blob)
        print(f"{os.path.basename(z)}: version {version}, zone {len(zone) / 1e6:.1f} MB, {found} new shaders")
    print(f"total unique: {total['vs']} vertex, {total['ps']} pixel -> {args.out}")


if __name__ == "__main__":
    sys.exit(main())
