#!/usr/bin/env python3
"""Cuts Inter down to what the Portal writes, for components/portal/web/fonts.

    python3 tools/font/web.py Inter.ttf

Needs fontTools with brotli. Both files keep the weights from 400 to 700 and take the optical size 14.
Cyrillic is a file of its own, so that only the languages that need it load it. The page says in
style.css which characters are in it.
"""

import sys
from io import BytesIO
from pathlib import Path

from fontTools.subset import Options, Subsetter
from fontTools.ttLib import TTFont
from fontTools.varLib.instancer import instantiateVariableFont

OUT = Path(__file__).resolve().parents[2] / "components" / "portal" / "web" / "fonts"
LATIN = [*range(0x20, 0x7F), *range(0xA0, 0x100),
         *map(ord, "ĄąĆćĘęŁłŃńŚśŹźŻżŒœŸẞ‐‑–—‘’‚“”„…•‹›€−×→←↑↓⌘⌥⌫⇧\N{THIN SPACE}")]
CYRILLIC = [*range(0x410, 0x450), *map(ord, "Ёё№")]


def cut(source, chars, name):
    # The subsetter wants the table of variations as a file has it, with every glyph.
    whole = BytesIO()
    instantiateVariableFont(TTFont(source, recalcTimestamp=False), {"opsz": 14, "wght": (400, 700)}).save(whole)
    font = TTFont(whole, recalcTimestamp=False)
    options = Options(flavor="woff2", hinting=False, notdef_outline=True, name_IDs=[1, 2, 5, 13],
                      layout_features=["kern", "tnum", "ccmp", "locl", "mark", "mkmk"])
    subsetter = Subsetter(options)
    subsetter.populate(unicodes=chars)
    subsetter.subset(font)
    font.flavor = "woff2"
    font.save(OUT / name)
    print(f"{(OUT / name).stat().st_size:6d}  {name}")


if __name__ == "__main__":
    if len(sys.argv) != 2:
        sys.exit(__doc__)
    cut(sys.argv[1], LATIN, "inter.woff2")
    cut(sys.argv[1], CYRILLIC, "inter-cyrillic.woff2")
