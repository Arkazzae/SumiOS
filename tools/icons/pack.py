#!/usr/bin/env python3
"""Packs brand/icons/*.svg into components/gfx/assets/icons.c.

    python3 tools/icons/pack.py

The SVG files hold one path in a 256-unit square, with M, L, Q and Z and whole numbers only, as
tools/icons/draw.py writes them. The bytes are described in components/gfx/include/gfx/path.h.
"""

import re
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
SOURCE = ROOT / "brand" / "icons"
OUT = ROOT / "components" / "gfx" / "assets" / "icons.c"
HEADER = ROOT / "components" / "gfx" / "include" / "gfx" / "assets.h"

END, MOVE, LINE, QUAD = range(4)
ARGS = {"M": 2, "L": 2, "Q": 4, "Z": 0}


def commands(path):
    """(letter, numbers) for every command, with repeated commands written out."""
    out = []
    for letter, numbers in re.findall(r"([MLQZ])([^MLQZ]*)", path):
        values = [int(v) for v in numbers.replace(",", " ").split()]
        n = ARGS[letter]
        if not n:
            assert not values
            out.append((letter, []))
            continue
        assert values and len(values) % n == 0, f"{letter} needs groups of {n}"
        out += [(letter, values[i:i + n]) for i in range(0, len(values), n)]
    return out


def pack(path):
    data = bytearray()
    head = None  # Where the command byte of the last group of lines or curves is.
    for letter, values in commands(path):
        assert all(0 <= v <= 255 for v in values), "coordinates are 0 to 255"
        if letter == "Z":
            head = None
        elif letter == "M":
            data += bytes([MOVE << 6 | 1, *values])
            head = None
        else:
            assert data, "a line or curve needs a contour"
            op = LINE if letter == "L" else QUAD
            if head is not None and data[head] >> 6 == op and data[head] & 63 < 63:
                data[head] += 1
            else:
                head = len(data)
                data.append(op << 6 | 1)
            data += bytes(values)
    data.append(END)
    return bytes(data)


def main():
    lines = ["/* The system icons from brand/icons. Made by tools/icons/pack.py. */",
             '#include "gfx/assets.h"', ""]
    total = 0
    declared = set(re.findall(r"extern const gfx_icon_t gfx_icon_(\w+);", HEADER.read_text()))
    names = {svg.stem.replace("-", "_") for svg in SOURCE.glob("*.svg")}
    assert declared == names, f"assets.h has to declare exactly {sorted(names)}"
    for svg in sorted(SOURCE.glob("*.svg")):
        text = svg.read_text()
        assert 'viewBox="0 0 256 256"' in text, svg.name
        paths = re.findall(r' d="([^"]*)"', text)
        assert len(paths) == 1, svg.name
        data = pack(paths[0])
        total += len(data)
        name = svg.stem.replace("-", "_")
        lines.append(f"static const uint8_t {name}[{len(data)}] = {{")
        for i in range(0, len(data), 16):
            lines.append("    " + ", ".join(str(b) for b in data[i:i + 16]) + ",")
        lines += ["};", f"const gfx_icon_t gfx_icon_{name} = {{{name}}};", ""]
    OUT.write_text("\n".join(lines[:-1]) + "\n")
    print(f"{len(list(SOURCE.glob('*.svg')))} icons, {total} bytes")


if __name__ == "__main__":
    main()
