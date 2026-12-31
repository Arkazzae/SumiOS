"""Rebuild catalogue.h from D3-Celestial. The normal app build needs no downloads."""
import json
import math
import sys
import urllib.request
from pathlib import Path

REVISION = "7e720a3de062059d4c5400a379146a601d9010e0"
SOURCE = f"https://raw.githubusercontent.com/ofrohn/d3-celestial/{REVISION}/data/"
DEST = Path(__file__).with_name("catalogue.h")


def data(name):
    name += ".json"
    if len(sys.argv) > 1:
        return json.loads((Path(sys.argv[1]) / name).read_bytes())
    with urllib.request.urlopen(SOURCE + name, timeout=30) as f:
        return json.load(f)


def vector(point):
    ra, dec = map(math.radians, point)
    return math.cos(ra)*math.cos(dec), math.sin(ra)*math.cos(dec), math.sin(dec)


def packed(point, magnitude, bv):
    # Octahedral normal encoding. The low byte is brightness and B-V colour.
    x, y, z = vector(point)
    length = abs(x) + abs(y) + abs(z)
    x, y = x / length, y / length
    if z < 0:
        x, y = math.copysign(1 - abs(y), x), math.copysign(1 - abs(x), y)
    color = min(7, max(0, round((bv + .2)*4)))
    light = min(31, max(0, round((6 - magnitude)*4)))
    return (round((1+x)*2047.5) << 20 | round((1+y)*2047.5) << 8 | light << 3 | color)


def rows(values, width):
    for i in range(0, len(values), width):
        yield "    " + ", ".join(values[i:i+width]) + ","


def catalogue():
    stars = sorted(data("stars.6")["features"], key=lambda f: f["properties"]["mag"])
    magnitude = {tuple(f["geometry"]["coordinates"]): f["properties"]["mag"] for f in stars}
    names = data("starnames")
    constellations = data("constellations")["features"]
    figures = data("constellations.lines")["features"]
    # Keep the line endpoints at the start, so only these projections need caching.
    points = {}
    paths, labels = [], []
    for line, label in zip(figures, constellations, strict=True):
        assert line["id"] == label["id"]
        start = len(paths)
        members = {}
        for path in line["geometry"]["coordinates"]:
            for i, point in enumerate(path):
                members[tuple(point)] = vector(point)
                idx = points.setdefault(tuple(point), len(points))
                paths.append(str(idx if i else -1 - idx))
        # Aim at the bright stars of each figure. The atlas label often lies
        # well outside the line drawing and makes a poor target for search.
        center = [sum(v[k] * 10**(-.3 * magnitude.get(p, 6)) for p, v in members.items())
                  for k in range(3)]
        norm = math.hypot(*center)
        aim = ", ".join(str(round(c * 32767 / norm)) for c in center)
        at = ", ".join(str(round(c * 32767)) for c in vector(label["geometry"]["coordinates"]))
        labels.append(f'    {{"{label["properties"]["name"]}", {start}, {{{aim}}}, {{{at}}}}},')
    vertices = len(points)
    # Three endpoints are fainter than the cut. Keep them as line vertices only.
    dots = [packed(p, 6, 0) for p in points]
    named = []
    actual = set()
    for star in stars:
        p = tuple(star["geometry"]["coordinates"])
        fields = star["properties"]
        dot = packed(p, fields["mag"], float(fields["bv"] or .5))
        if p in points and p not in actual:
            idx = points[p]
            dots[idx] = dot
        else:
            idx = len(dots)
            dots.append(dot)
        actual.add(p)
        name = names.get(str(star["id"]), {}).get("name")
        if name and fields["mag"] <= 2.3:
            named.append(f'    {{"{name}", {idx}}},')
    yield f"/* Made by catalogue.py from D3-Celestial {REVISION}."
    yield " * Copyright (c) 2015, Olaf Frohn. See LICENSES/D3-Celestial-BSD-3-Clause.txt. */"
    yield "#pragma once"
    yield f"enum {{ VERTICES = {vertices}, STARS = {len(stars)} }};"
    yield "static const uint32_t stars[] = {"
    yield from rows([f"0x{v:08x}" for v in dots], 8)
    yield "};"
    yield "static const uint16_t unlit[] = {" + ", ".join(str(i) for p, i in points.items()
                                                          if p not in actual) + "};"
    yield "static const int16_t strokes[] = {"
    yield from rows(paths, 14)
    yield "};"
    yield "static const struct { const char *name; uint16_t index; } named[] = {"
    yield from named
    yield "};"
    yield "static const struct { const char *name; uint16_t start; int16_t centre[3], label[3]; } figures[] = {"
    yield from labels
    yield "};"


if __name__ == "__main__":
    DEST.write_text("\n".join(catalogue()) + "\n", encoding="utf-8")
