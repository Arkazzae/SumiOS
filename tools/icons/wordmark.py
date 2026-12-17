#!/usr/bin/env python3
"""Packs the letters of brand/wordmark-white.svg into components/ui/src/wordmark.c.

    python3 tools/icons/wordmark.py

Each letter gets a 256-unit square of its own, in the format of the icons. The SVG holds one path with
M, L, H, V, Q and Z, and the letters follow each other in it. Its aria-label is the word. Contours that
overlap from left to right belong to one letter, like the counter of an O or the dot of an i, so any
word works as long as its letters do not overlap each other. A letter drawn the same as an earlier one,
like the second S of SumiOS, uses that one's outline.
"""

import re

from pack import ROOT, pack

SOURCE = ROOT / "brand" / "wordmark-white.svg"
OUT = ROOT / "components" / "ui" / "src" / "wordmark.c"
HEADER = OUT.with_suffix(".h")

UNITS = 2.4  # Units of the square for one unit of the SVG. The letters are 100 high.
# Where the design has the wordmark: Inter SemiBold at 38 px, whose ink is 28.6 px high from y 44.875,
# so pixels for one unit of the SVG and the top. Across, the word is centred on the screen.
SCALE, TOP = 0.286, 44.875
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


def letters(all_contours):
    """The contours grouped into letters, from left to right as they come."""
    out, right = [], None
    for c in all_contours:
        left, end = extent(c)
        if out and left < right:
            out[-1].append(c)
            right = max(right, end)
        else:
            out.append([c])
            right = end
    return out


def c_name(char, taken):
    base = char.lower() if char.isascii() and char.isalpha() else "letter"
    name, n = base, 2
    while name in taken:
        name, n = f"{base}{n}", n + 1
    return name


def main():
    svg = SOURCE.read_text()
    word = re.search(r'aria-label="([^"]+)"', svg).group(1)
    width = float(re.search(r'viewBox="0 0 ([\d.]+) ', svg).group(1))
    left = MIDDLE - width * SCALE / 2
    groups = letters(contours(re.search(r' d="([^"]+)"', svg).group(1)))
    if len(groups) != len(word):
        raise SystemExit(f"{SOURCE.name} says {word!r}, but its outlines make {len(groups)} letters")
    lines = ["/* The letters of brand/wordmark-white.svg. Made by tools/icons/wordmark.py. */",
             '#include "wordmark.h"', ""]
    rows, total, made = [], 0, {}
    for char, letter in zip(word, groups):
        sides = [extent(c) for c in letter]
        middle = round((min(s[0] for s in sides) + max(s[1] for s in sides)) / 2)
        text = ""
        for contour in letter:
            for command, p in contour:
                units = [round(128 + (v - (50 if i % 2 else middle)) * UNITS) for i, v in enumerate(p)]
                text += command + " ".join(map(str, units))
            text += "Z"
        data = pack(text)
        name = made.get(data)
        if not name:
            name = made[data] = c_name(char, made.values())
            total += len(data)
            lines.append(f"static const uint8_t {name}[{len(data)}] = {{")
            for i in range(0, len(data), 16):
                lines.append("    " + ", ".join(map(str, data[i:i + 16])) + ",")
            lines += ["};", ""]
        rows.append(f"    {{{{{name}}}, {round((left + middle * SCALE) * 256) - MIDDLE * 256}}},")
    lines += ["const ui_letter_t ui_wordmark[UI_WORDMARK_LETTERS] = {", *rows, "};",
              f"const gfx_fx_t ui_wordmark_y = {round((TOP + 50 * SCALE) * 256)};",
              f"const gfx_fx_t ui_wordmark_size = {round(256 * SCALE / UNITS * 256)};"]
    OUT.write_text("\n".join(lines) + "\n")
    header = HEADER.read_text()
    HEADER.write_text(re.sub(r"UI_WORDMARK_LETTERS = \d+", f"UI_WORDMARK_LETTERS = {len(word)}", header))
    print(f"{word}: {len(word)} letters, {total} bytes")


if __name__ == "__main__":
    main()
