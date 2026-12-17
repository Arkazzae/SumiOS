#!/usr/bin/env python3
"""Packs the letters of brand/wordmark-white.svg into components/ui/src/wordmark.c.

    python3 tools/icons/wordmark.py

Each letter gets a 256-unit square of its own, in the format of the icons. The SVG holds one path with
M, L, H, V, Q and Z, and the letters follow each other in it.
"""

import re

from pack import ROOT, pack

SOURCE = ROOT / "brand" / "wordmark-white.svg"
OUT = ROOT / "components" / "ui" / "src" / "wordmark.c"

LETTERS = [("c", 1), ("a", 2), ("r", 1), ("d", 2), ("o", 2), ("s", 1)]  # Contours of each letter.
UNITS = 2.4  # Units of the square for one unit of the SVG. The letters are 100 high.
# Where the design has the wordmark: pixels for one unit of the SVG, and its top left corner.
SCALE, LEFT, TOP = 0.286, 56.5, 44.875
MIDDLE = 120


def contours(path):
    """Lists of (letter, numbers) with absolute M, L and Q only."""
    out, x, y = [], 0, 0
    for letter, numbers in re.findall(r"([MLHVQZ])([^MLHVQZ]*)", path):
        v = [float(n) for n in re.findall(r"-?\d*\.?\d+", numbers)]
        step = {"M": 2, "L": 2, "H": 1, "V": 1, "Q": 4, "Z": 1}[letter]
        for i in range(0, len(v), step):
            p = v[i:i + step]
            if letter == "H":
                p = [p[0], y]
            elif letter == "V":
                p = [x, p[0]]
            if letter == "M":
                out.append([])
            out[-1].append(("Q" if letter == "Q" else "M" if letter == "M" else "L", p))
            x, y = p[-2:]
    return out


def extent(contour):
    """Leftmost and rightmost point of the curves themselves."""
    xs, x0 = [], 0
    for letter, p in contour:
        if letter == "Q":
            for t in (i / 8 for i in range(1, 8)):
                xs.append((1 - t) ** 2 * x0 + 2 * t * (1 - t) * p[0] + t * t * p[2])
        xs.append(p[-2])
        x0 = p[-2]
    return min(xs), max(xs)


def main():
    path = re.search(r' d="([^"]+)"', SOURCE.read_text()).group(1)
    rest = contours(path)
    assert len(rest) == sum(n for _, n in LETTERS)
    lines = ["/* The letters of brand/wordmark-white.svg. Made by tools/icons/wordmark.py. */",
             '#include "wordmark.h"', ""]
    rows, total = [], 0
    for name, count in LETTERS:
        letter, rest = rest[:count], rest[count:]
        sides = [extent(c) for c in letter]
        middle = round((min(s[0] for s in sides) + max(s[1] for s in sides)) / 2)
        text = ""
        for contour in letter:
            for command, p in contour:
                units = [round(128 + (v - (50 if i % 2 else middle)) * UNITS) for i, v in enumerate(p)]
                text += command + " ".join(map(str, units))
            text += "Z"
        data = pack(text)
        total += len(data)
        lines.append(f"static const uint8_t {name}[{len(data)}] = {{")
        for i in range(0, len(data), 16):
            lines.append("    " + ", ".join(map(str, data[i:i + 16])) + ",")
        lines += ["};", ""]
        rows.append(f"    {{{{{name}}}, {round((LEFT + middle * SCALE) * 256) - MIDDLE * 256}}},")
    lines += ["const ui_letter_t ui_wordmark[UI_WORDMARK_LETTERS] = {", *rows, "};",
              f"const gfx_fx_t ui_wordmark_y = {round((TOP + 50 * SCALE) * 256)};",
              f"const gfx_fx_t ui_wordmark_size = {round(256 * SCALE / UNITS * 256)};"]
    OUT.write_text("\n".join(lines) + "\n")
    print(f"{len(LETTERS)} letters, {total} bytes")


if __name__ == "__main__":
    main()
