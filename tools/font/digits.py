#!/usr/bin/env python3
"""Turns the digits of Inter into outlines in components/gfx/assets/digits.c, for large numbers.

    python3 tools/font/digits.py InterVariable.ttf

Needs fontTools. The weight is 600 and the optical size 32, as for the clock. The format is the one of
the icons, see components/gfx/include/gfx/path.h.
"""

import sys
from pathlib import Path

from fontTools.pens.recordingPen import DecomposingRecordingPen
from fontTools.ttLib import TTFont
from fontTools.varLib.instancer import instantiateVariableFont

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "icons"))
from pack import ROOT, pack

OUT = ROOT / "components" / "gfx" / "assets" / "digits.c"
CHARS = "0123456789.,:+\N{MINUS SIGN}\N{DEGREE SIGN}E "
EM = 280        # Units of an outline for the size of the font.
BASELINE = 212  # Where the baseline is in the square of 256 units.
TRACK = 0.03    # Large type is set tighter by this much of its size.


def contours(commands):
    """The recorded outline as M, L and Q with one control point each."""
    out = []
    for name, points in commands:
        if name == "moveTo":
            out.append(("M", list(points)))
        elif name == "lineTo":
            out.append(("L", list(points)))
        elif name == "qCurveTo":
            assert points[-1] is not None
            for i, p in enumerate(points[:-1]):
                last = i == len(points) - 2
                n = points[i + 1]
                end = n if last else ((p[0] + n[0]) / 2, (p[1] + n[1]) / 2)
                out.append(("Q", [p, end]))
        else:
            assert name == "closePath"
            out.append(("Z", []))
    return out


def main():
    font = instantiateVariableFont(TTFont(sys.argv[1]), {"wght": 600, "opsz": 32})
    em = font["head"].unitsPerEm
    glyphs, names, metrics = font.getGlyphSet(), font.getBestCmap(), font["hmtx"].metrics
    lines = ["/* The digits of Inter as outlines. Made by tools/font/digits.py. Licence: Inter-OFL.txt. */",
             '#include "gfx/digits.h"', ""]
    rows, total = [], 0
    for c in CHARS:
        name = names[ord(c)]
        advance = metrics[name][0]
        pen = DecomposingRecordingPen(glyphs)
        glyphs[name].draw(pen)
        commands = contours(pen.value)
        xs = [p[0] for _, points in commands for p in points]
        left = min(xs) if xs else 0
        text = ""
        for letter, points in commands:
            text += letter + " ".join(
                f"{round((x - left) * EM / em)} {round(BASELINE - y * EM / em)}" for x, y in points)
        data = pack(text)
        total += len(data)
        ident = f"u{ord(c):x}"
        lines.append(f"static const uint8_t {ident}[{len(data)}] = {{")
        for i in range(0, len(data), 16):
            lines.append("    " + ", ".join(map(str, data[i:i + 16])) + ",")
        lines += ["};", ""]
        rows.append(f"    {{{{{ident}}}, 0x{ord(c):x}, {round(left * 4096 / em)}, "
                    f"{round((advance / em - TRACK) * 4096)}}},")
    lines += [f"const gfx_digit_t gfx_digits[GFX_DIGITS] = {{", *rows, "};"]
    OUT.write_text("\n".join(lines) + "\n")
    print(f"{len(CHARS)} characters, {total} bytes of outlines")


main()
