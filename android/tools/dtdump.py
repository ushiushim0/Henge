#!/usr/bin/env python3
"""Prints an Apple device tree (the flattened form iBoot and XNU use: per node,
u32 property count and u32 child count; per property, a 32-byte name, a u32
length whose top bit is a flag, and the value padded to 4 bytes).
   dtdump.py FILE [WORD ...]   -- only nodes whose path or properties mention a WORD"""
import struct
import sys


def show(v):
    if v and all(32 <= c < 127 or c == 0 for c in v) and v[0] != 0:
        return repr(v.rstrip(b"\0").replace(b"\0", b"|").decode())
    if len(v) in (4, 8):
        return hex(int.from_bytes(v, "little"))
    return v[:32].hex() + ("..." if len(v) > 32 else "")


def node(b, at, path, words, out):
    nprops, nkids = struct.unpack_from("<II", b, at)
    at += 8
    props = []
    for _ in range(nprops):
        name = b[at:at + 32].split(b"\0")[0].decode(errors="replace")
        (length,) = struct.unpack_from("<I", b, at + 32)
        length &= 0x7FFFFFFF
        props.append((name, b[at + 36:at + 36 + length]))
        at += 36 + ((length + 3) & ~3)
    name = next((v.rstrip(b"\0").decode(errors="replace") for k, v in props if k == "name"), "?")
    here = path + "/" + name
    text = here + " " + " ".join(k + " " + show(v) for k, v in props)
    if not words or any(w in text for w in words):
        out.append(here)
        for k, v in props:
            out.append("    %-32s %s" % (k, show(v)))
    for _ in range(nkids):
        at = node(b, at, here, words, out)
    return at


if __name__ == "__main__":
    data = open(sys.argv[1], "rb").read()
    lines = []
    node(data, 0, "", sys.argv[2:], lines)
    print("\n".join(lines))
