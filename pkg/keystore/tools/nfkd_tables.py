#!/usr/bin/env python3
"""Writes nfkd_tables.blood from the tables of eth-cl-rattle, and checks them.

    tools/nfkd_tables.py ETH_CL_RATTLE/crates/keystore/src/nfkd_tables.rs > nfkd_tables.blood

That client makes them from UnicodeData.txt of Unicode 17.0.0. Unicode never changes how an
assigned character decomposes. So Python's own tables, of whatever version, have to say the same
about every character that they know, and this doesn't write anything unless they do.
"""

import re
import sys
import unicodedata

CODE_BITS = 18


def main():
    source = open(sys.argv[1]).read()
    rows = numbers(source, "ROWS")
    parts = numbers(source, "PARTS")
    flat = numbers(source, "MARKS")
    marks = list(zip(flat[::3], flat[1::3], flat[2::3]))
    known = check(rows, parts, marks)
    print(f"{known} characters are as in Unicode {unicodedata.unidata_version}", file=sys.stderr)

    print("/// How characters decompose (NFKD), and which marks come first after a letter. Written by")
    print("/// `tools/nfkd_tables.py` from data of Unicode 17.0.0.")
    print("///")
    print("/// Copyright 1991-2025 Unicode, Inc. Unicode License v3, see `LICENSE-UNICODE`.")
    print("namespace keystore")
    print()
    print(f"/// The lower {CODE_BITS} bits are a character that decomposes, in ascending order. The upper ones")
    print("/// are where its parts start in `NFKD_PARTS`, which end where the next one's start.")
    put("NFKD_ROWS", "u32", [f"{row:#x}" for row in rows])
    print()
    put("NFKD_PARTS", "u32", [f"{part:#x}" for part in parts])
    print()
    print("/// The first and the last of some marks, and their combining class.")
    put("NFKD_MARKS", "(u32, u32, u8)", [f"({a:#x}, {b:#x}, {c})" for a, b, c in marks])


def numbers(source, name):
    body = re.search(rf"pub const {name}: [^=]*= &\[(.*?)\n\];", source, re.S).group(1)
    return [int(number, 0) for number in re.findall(r"0x[0-9a-f]+|\d+", body)]


def check(rows, parts, marks):
    """How many characters are the same for Python, which has to be all that it knows."""
    mask = (1 << CODE_BITS) - 1
    found = {}
    for row, after in zip(rows, rows[1:]):
        found[row & mask] = parts[row >> CODE_BITS:after >> CODE_BITS]
    classes = {code: c for a, b, c in marks for code in range(a, b + 1)}
    known = 0
    for code in range(0x110000):
        is_surrogate = 0xD800 <= code < 0xE000
        is_syllable = 0xAC00 <= code < 0xD7A4
        if is_surrogate or is_syllable or unicodedata.category(chr(code)) == "Cn":
            continue
        known += 1
        theirs = [ord(part) for part in unicodedata.normalize("NFKD", chr(code))]
        ours = found.get(code, [code])
        # Python has also put the marks in order.
        assert sorted(ours) == sorted(theirs), hex(code)
        assert classes.get(code, 0) == unicodedata.combining(chr(code)), hex(code)
    return known


def put(name, kind, items):
    print(f"priv const {name}: [{kind}; {len(items)}] = [")
    line = "   "
    for item in items:
        if len(line) + len(item) + 2 > 100:
            print(line)
            line = "   "
        line += f" {item},"
    print(line)
    print("]")


main()
