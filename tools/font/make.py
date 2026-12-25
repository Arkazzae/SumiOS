#!/usr/bin/env python3
"""Turns the font files into the C data in components/gfx/assets.

    python3 tools/font/make.py InterVariable.ttf AtkinsonHyperlegibleMono.ttf

Needs Pillow. FreeType draws the glyphs through Pillow's basic layout, the same way as the design
kit, and they are stored in the format described in components/gfx/include/gfx/font.h.
"""

import json
import struct
import sys
import unicodedata
from pathlib import Path

from PIL import Image, ImageDraw, ImageFont

ROOT = Path(__file__).resolve().parents[2]
OUT = ROOT / "components" / "gfx" / "assets"
TEXTS = ROOT / "components" / "shell" / "text"
W_MAX = 64
PAD = 4

LATIN = (list(range(0x20, 0x7F)) + list(range(0xA0, 0x180)) + list(range(0x218, 0x21C))
         + list(range(0x400, 0x460))
         + [0x2013, 0x2014, 0x2018, 0x2019, 0x201A, 0x201C, 0x201D, 0x201E, 0x2022, 0x2026, 0x2039,
            0x203A, 0x20AC, 0x2116, 0x2190, 0x2191, 0x2192, 0x2193, 0x2212])
CLOCK = [0x20, 0x25] + list(range(0x30, 0x3B))
MISSING = 0xFFFD  # Stored as the font's replacement box, which is the glyph .notdef.
SOFT_HYPHEN = 0xAD

# Every language written in Latin script that the system has to show completely.
LANGUAGES = {
    "Polish": "ĄąĆćĘęŁłŃńÓóŚśŹźŻż",
    "Czech": "ÁáČčĎďÉéĚěÍíŇňÓóŘřŠšŤťÚúŮůÝýŽž",
    "Hungarian": "ÁáÉéÍíÓóÖöŐőÚúÜüŰű",
    "Turkish": "ÇçĞğİıÖöŞşÜü",
    "Romanian": "ĂăÂâÎîȘșȚț",
    "Russian": "АБВГДЕЁЖЗИЙКЛМНОПРСТУФХЦЧШЩЪЫЬЭЮЯабвгдеёжзийклмнопрстуфхцчшщъыьэюя",
}

# The time in words: lower case letters of every language above, the space, hyphen and apostrophes.
WORDS = sorted({ord(c) for letters in LANGUAGES.values() for c in letters if c.islower()}
               | set(range(0x61, 0x7B)) | {0x20, 0x27, 0x2D, 0x2019})

# name, face, size, weight, characters
FONTS = [
    ("inter_12_500", "inter", 12, 500, LATIN),
    ("inter_12_600", "inter", 12, 600, LATIN),
    ("inter_14_500", "inter", 14, 500, LATIN),
    ("inter_14_600", "inter", 14, 600, LATIN),
    ("inter_15_500", "inter", 15, 500, LATIN),
    ("inter_15_600", "inter", 15, 600, LATIN),
    ("inter_17_600", "inter", 17, 600, LATIN),
    ("inter_19_700", "inter", 19, 700, LATIN),
    ("clock_44", "inter", 44, 600, CLOCK),
    ("clock_62", "inter", 62, 600, CLOCK),
    ("mono_13", "mono", 13, 500, LATIN),
    ("words_29", "inter", 29, 600, WORDS),
]

LICENCE = {"inter": "Inter-OFL.txt", "mono": "AtkinsonHyperlegibleMono-OFL.txt"}


def tables(data):
    count = struct.unpack(">H", data[4:6])[0]
    out = {}
    for i in range(count):
        tag, _, offset, length = struct.unpack(">4sIII", data[12 + 16 * i:28 + 16 * i])
        out[tag.decode()] = data[offset:offset + length]
    return out


def mapped(data):
    """Code points that have a glyph, from the format 12 or format 4 cmap."""
    cmap = tables(data)["cmap"]
    subtables = {}
    for i in range(struct.unpack(">H", cmap[2:4])[0]):
        _, _, offset = struct.unpack(">HHI", cmap[4 + 8 * i:12 + 8 * i])
        subtables[struct.unpack(">H", cmap[offset:offset + 2])[0]] = offset
    out = set()
    if 12 in subtables:
        o = subtables[12]
        for j in range(struct.unpack(">I", cmap[o + 12:o + 16])[0]):
            first, last, glyph = struct.unpack(">III", cmap[o + 16 + 12 * j:o + 28 + 12 * j])
            out |= {c for c in range(first, last + 1) if glyph + c - first}
        return out
    o = subtables[4]
    n = struct.unpack(">H", cmap[o + 6:o + 8])[0] // 2
    array = lambda k: struct.unpack(f">{n}H", cmap[o + 14 + 2 * k * n + (2 if k else 0):][:2 * n])
    ends, starts, deltas, ranges = array(0), array(1), array(2), array(3)
    for i in range(n):
        for c in range(starts[i], ends[i] + 1):
            if ranges[i]:
                at = o + 16 + 6 * n + 2 * i + ranges[i] + 2 * (c - starts[i])
                glyph = struct.unpack(">H", cmap[at:at + 2])[0]
                glyph = glyph and (glyph + deltas[i]) & 0xFFFF
            else:
                glyph = (c + deltas[i]) & 0xFFFF
            if glyph and c != 0xFFFF:
                out.add(c)
    return out


def font_name(data, ident):
    table = tables(data)["name"]
    _, count, strings = struct.unpack(">HHH", table[:6])
    for i in range(count):
        entry = table[6 + 12 * i:18 + 12 * i]
        platform, _, language, nid, length, offset = struct.unpack(">6H", entry)
        if platform == 3 and language == 0x409 and nid == ident:
            return table[strings + offset:strings + offset + length].decode("utf-16-be")
    return ""


def load(path, size, weight):
    """The axes the design kit sets: weight, and optical size as the size below 30 px, else 32."""
    font = ImageFont.truetype(str(path), size, layout_engine=ImageFont.Layout.BASIC)
    try:
        axes = font.get_variation_axes()
    except OSError:
        axes = []  # a static face such as SF Mono
    if axes:
        values = []
        for axis in axes:
            label = axis["name"].decode() if isinstance(axis["name"], bytes) else axis["name"]
            if "eight" in label:
                values.append(weight)
            elif "ptical" in label:
                values.append(max(axis["minimum"], min(axis["maximum"], size if size < 30 else 32)))
            else:
                values.append(axis["default"])
        font.set_variation_by_axes(values)
    return font


def render(font, c, size):
    """Coverage in 16 levels, cut to the ink, and its place relative to the pen on the baseline."""
    advance = font.getlength(chr(c))
    assert advance == int(advance), f"U+{c:04X} has a fractional advance"
    if c == SOFT_HYPHEN:
        return {"advance": 0, "x": 0, "y": 0, "rows": []}
    side = size * 4
    image = Image.new("L", (side, side))
    ImageDraw.Draw(image).text((size, size * 2), chr(c), font=font, fill=255, anchor="ls")
    levels = image.point(lambda v: (v * 15 + 127) // 255)
    box = levels.getbbox()
    if not box:
        return {"advance": int(advance), "x": 0, "y": 0, "rows": []}
    x0, y0, x1, y1 = box
    px = levels.load()
    rows = [[px[x, y] for x in range(x0, x1)] for y in range(y0, y1)]
    return {"advance": int(advance), "x": x0 - size, "y": y0 - size * 2, "rows": rows}


def pixels(g):
    """Glyph as a dictionary from (x, y) to level, without empty pixels."""
    return {(g["x"] + i, g["y"] + j): v
            for j, row in enumerate(g["rows"]) for i, v in enumerate(row) if v}


def crop(points):
    xs = [p[0] for p in points]
    ys = [p[1] for p in points]
    x0, y0 = min(xs), min(ys)
    rows = [[points.get((x, y), 0) for x in range(x0, max(xs) + 1)] for y in range(y0, max(ys) + 1)]
    return {"x": x0, "y": y0, "rows": rows}


def split(glyphs, c):
    """The plain letter and the accent of an accented letter, if they do not touch."""
    parts = unicodedata.decomposition(chr(c)).split()
    if not parts or parts[0].startswith("<"):
        return None
    base = int(parts[0], 16)
    while unicodedata.decomposition(chr(base))[:1] not in ("", "<"):
        base = int(unicodedata.decomposition(chr(base)).split()[0], 16)
    whole = pixels(glyphs[c])
    for b in [base] + ([0x131] if base == ord("i") else []):
        if b not in glyphs:
            continue
        plain = pixels(glyphs[b])
        if not plain or any(whole.get(p) != v for p, v in plain.items()):
            continue
        rest = {p: v for p, v in whole.items() if p not in plain}
        if rest:
            return b, crop(rest)
    return None


def encode(g):
    """Header and the pixels, as described in font.h."""
    rows = g["rows"]
    w, h = (len(rows[0]), len(rows)) if rows else (0, 0)
    assert w <= W_MAX and h < 256 and -128 <= g["x"] < 128 and -128 <= g["y"] < 128
    body = bytearray()
    for row in rows:
        row = row + [0] * (w % 2)
        body += bytes(row[i] | row[i + 1] << 4 for i in range(0, w, 2))
    return bytes([w, h, g["x"] & 255, g["y"] & 255]) + body


def ranges(chars):
    """Runs of code points. Gaps of up to three are filled with the replacement box."""
    out = []
    for c in sorted(chars):
        if out and c - out[-1][1] <= 4:
            out[-1][1] = c + 1
        else:
            out.append([c, c + 1])
    return [(a, b - a) for a, b in out]


class Data:
    def __init__(self):
        self.bytes = bytearray()
        self.seen = {}

    def add(self, blob):
        if blob not in self.seen:
            assert len(self.bytes) + len(blob) <= 0x10000, "a font has more than 64 KB of bitmaps"
            self.seen[blob] = len(self.bytes)
            self.bytes += blob
        return self.seen[blob]


def build(path, size, weight, chars, cyr_path=None):
    data = path.read_bytes()
    have = mapped(data) | {SOFT_HYPHEN}
    have_cyr = set()
    font_cyr = None
    if cyr_path:
        have_cyr = mapped(cyr_path.read_bytes()) | {SOFT_HYPHEN}
        font_cyr = load(cyr_path, size, weight)
    if chars is LATIN and not cyr_path:
        for language, letters in LANGUAGES.items():
            gaps = "".join(c for c in letters if ord(c) not in have)
            assert not gaps, f"{path.name} lacks {gaps} for {language}"
    font = load(path, size, weight)
    glyphs = {}
    for c in chars:
        if cyr_path and (0x400 <= c < 0x460 or c == 0x2116) and c in have_cyr:
            glyphs[c] = render(font_cyr, c, size)
        elif c in have:
            glyphs[c] = render(font, c, size)
    glyphs[MISSING] = render(font, MISSING if MISSING in have else 0x10FFFF, size)
    table = ranges(set(chars) | {MISSING})
    store, marks, mark_index, records = Data(), [], {}, []
    for first, count in table:
        for c in range(first, first + count):
            g = glyphs.get(c, glyphs[MISSING])
            from_cyr = cyr_path and c in glyphs and (0x400 <= c < 0x460 or c == 0x2116)
            parts = split(glyphs, c) if c in glyphs and not from_cyr else None
            mark = 0
            if parts:
                base, accent = parts
                bitmap = store.add(encode(glyphs[base]))
                offset = store.add(encode(accent))
                if offset not in mark_index:
                    mark_index[offset] = len(marks)
                    marks.append(offset)
                mark = mark_index[offset] + 1
                assert mark < 256
            else:
                bitmap = store.add(encode(g))
            records.append((bitmap, g["advance"], mark, c))
    missing = sum(n for f, n in table if f < MISSING)
    lacking = sorted(c for c in chars if c not in have and c not in have_cyr)
    # Rows are read four bytes at a time, and a read may go four bytes past the last row.
    return store.bytes + bytes(PAD), records, marks, table, missing, lacking


def rows(values, per_row, form):
    return ["    " + ", ".join(form.format(v) for v in values[i:i + per_row]) + ","
            for i in range(0, len(values), per_row)]


def range_rows(table):
    first = [sum(n for _, n in table[:i]) for i in range(len(table))]
    return [f"    {{0x{c:04x}, {n}, {g}}}," for (c, n), g in zip(table, first)]


def label(c):
    if c == MISSING:
        return "replacement box"
    ch = chr(c)
    shown = ch.isprintable() and not ch.isspace() and ch not in "*/\\"
    return f"U+{c:04X} {ch}" if shown else f"U+{c:04X}"


def family(data):
    return font_name(data, 16) or font_name(data, 1).split(" ExtraLight")[0]


def write(name, face, size, weight, chars, path, shared, out=OUT, cyr_path=None):
    blob, records, marks, table, missing, lacking = build(path, size, weight, chars, cyr_path)
    data = path.read_bytes()
    version = font_name(data, 5).split(";")[0].removeprefix("Version ")
    if cyr_path:
        title = f"{family(data)} {version} for Latin and SF Mono for Cyrillic, {size} px, weight {weight}"
        licence = (f"SIL Open Font License 1.1 for Atkinson, see LICENSES/{LICENCE[face]}; "
                   "SF Mono from macOS, see tools/font/README.md.")
    else:
        title = f"{family(data)} {version}, {size} px, weight {weight}"
        licence = f"SIL Open Font License 1.1, see LICENSES/{LICENCE[face]}."
    lines = [f"/* {title}. Licensed under {licence}",
             " * Made by tools/font/make.py. */",
             '#include "gfx/assets.h"', '#include "gfx/font.h"', "",
             f"static const uint8_t data[{len(blob)}] = {{", *rows(blob, 16, "0x{:02x}"), "};", "",
             "static const gfx_glyph_t glyphs[] = {",
             *[f"    {{{b}, {a}, {m}}}, /* {label(c)} */" for b, a, m, c in records], "};", ""]
    if marks:
        lines += ["static const uint16_t marks[] = {", *rows(marks, 12, "0x{:04x}"), "};", ""]
    if shared:
        assert table == shared, "the text fonts must share one table of code points"
    else:
        lines += ["static const gfx_range_t ranges[] = {", *range_rows(table), "};", ""]
    fields = ["data", "glyphs", "marks" if marks else "NULL",
              "gfx_latin_ranges" if shared else "ranges", str(len(table)), str(missing)]
    lines.append(f"const gfx_font_t gfx_font_{name} = {{{', '.join(fields)}}};")
    (out / f"font_{name}.c").write_text("\n".join(lines) + "\n")
    size_bytes = len(blob) + 4 * len(records) + 2 * len(marks) + (0 if shared else 6 * len(table))
    return size_bytes, lacking, len(records)


def hello():
    """The letters of the word hello in every language of the system, which the first start shows
    in large type."""
    words = [json.loads(p.read_text(encoding="utf-8"))["hello"] for p in TEXTS.glob("*.json")]
    return sorted({ord(c) for word in words for c in word})


def write_latin(table):
    lines = ["/* Code points of the text fonts. Made by tools/font/make.py. */",
             '#include "gfx/font.h"', "",
             "const gfx_range_t gfx_latin_ranges[] = {", *range_rows(table), "};"]
    (OUT / "latin.c").write_text("\n".join(lines) + "\n")


def main():
    if len(sys.argv) not in (3, 4):
        sys.exit("usage: make.py InterVariable.ttf AtkinsonHyperlegibleMono.ttf [SF-Mono-Medium.otf]")
    paths = {"inter": Path(sys.argv[1]), "mono": Path(sys.argv[2])}
    cyr_mono = Path(sys.argv[3]) if len(sys.argv) == 4 else None
    for language, letters in LANGUAGES.items():
        assert all(ord(c) in LATIN for c in letters), language
    shared = ranges(set(LATIN) | {MISSING})
    write_latin(shared)
    total = 6 * len(shared)
    for name, face, size, weight, chars in FONTS:
        own = shared if chars is LATIN else None
        n, lacking, count = write(name, face, size, weight, chars, paths[face], own, OUT,
                                  cyr_mono if name == "mono_13" else None)
        total += n
        note = f", no glyph for {' '.join(f'{c:04X}' for c in lacking)}" if lacking else ""
        print(f"{name}: {count} glyphs, {n} bytes{note}")
    print(f"all fonts: {total} bytes")
    n, _, count = write("hello", "inter", 52, 600, hello(), paths["inter"], None,
                        ROOT / "components" / "ui" / "src")
    print(f"hello: {count} glyphs, {n} bytes")


if __name__ == "__main__":
    main()
