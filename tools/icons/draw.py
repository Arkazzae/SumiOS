#!/usr/bin/env python3
"""Draws the system icons and writes them to brand/icons as SVG.

    python3 tools/icons/draw.py

An icon is a set of outlines in a 32-unit square. Solid outlines add, cut outlines remove. The same few
numbers below shape every icon, so the set stays a family: change one and all of them follow.

The rules, also in docs/design.md:
  - solid shapes; lines only where the thing itself is a line
  - corners use the same curve as the launcher tiles
  - lines end flat, like the letters of the wordmark
  - cuts and gaps are never narrower than GAP, which is still a pixel and a half in a 17 px icon
"""

import math
from pathlib import Path

LINE = 3.6  # width of a line
CUT = 3.0   # width of a line cut out of a solid shape
GAP = 3.0   # between two parts of one icon
SOFT = 1.2  # radius of small corners

OUT = Path(__file__).resolve().parents[2] / "brand" / "icons"


# An outline is a start point and a list of segments: (x, y) is a line, (cx, cy, x, y) a quadratic curve.


def _ends(outline):
    start, segments = outline
    return [start] + [s[-2:] for s in segments]


def _turn(outline, clockwise):
    """Gives the outline the wanted direction. Solid is clockwise, a cut runs the other way."""
    points = _ends(outline)
    area = sum(a[0] * b[1] - b[0] * a[1] for a, b in zip(points, points[1:] + points[:1]))
    if (area > 0) == clockwise:
        return outline
    segments = outline[1]
    back = [seg[:-2] + p for seg, p in zip(segments, points)]
    return points[-1], back[::-1]


def cut(*outlines):
    return [_turn(o, False) for o in outlines]


def solid(*outlines):
    return [_turn(o, True) for o in outlines]


def tile(x0, y0, x1, y1, r, corners="nesw"):
    """Rectangle with continuous corners. `corners` names the round ones: n is top left, then clockwise."""
    e = min(r * 1.28, (x1 - x0) / 2, (y1 - y0) / 2)
    c, m = 0.4576 * e, 0.2288 * e
    places = [("n", x0, y0, 1, 1), ("e", x1, y0, -1, 1), ("s", x1, y1, -1, -1), ("w", x0, y1, 1, -1)]
    path = []
    for i, (name, x, y, dx, dy) in enumerate(places):
        if name not in corners:
            path.append((x, y))
            continue
        a, b = (x, y + dy * e), (x + dx * e, y)
        ca, cb, mid = (x, y + dy * c), (x + dx * c, y), (x + dx * m, y + dy * m)
        if i % 2:
            a, b, ca, cb = b, a, cb, ca
        path += [a, ca + mid, cb + b]
    return path[0], path[1:]


def box(x0, y0, x1, y1):
    return tile(x0, y0, x1, y1, 0, "")


def polygon(points, r=SOFT):
    """Corners are softened by `r`, less where an edge is too short for it."""
    n = len(points)
    path = []
    for i, p in enumerate(points):
        a, b = points[i - 1], points[(i + 1) % n]
        da, db = math.dist(a, p), math.dist(p, b)
        ka, kb = min(r, da / 2) / da, min(r, db / 2) / db
        before = (p[0] + (a[0] - p[0]) * ka, p[1] + (a[1] - p[1]) * ka)
        after = (p[0] + (b[0] - p[0]) * kb, p[1] + (b[1] - p[1]) * kb)
        path += [before, p + after] if r else [p]
    return path[0], path[1:]


def _at(cx, cy, r, degrees):
    """Degrees run clockwise from twelve o'clock."""
    a = math.radians(degrees)
    return cx + r * math.sin(a), cy - r * math.cos(a)


def _curve(cx, cy, r, a0, a1):
    """Quadratic curves along a circle, 45 degrees or less each."""
    n = max(1, math.ceil(abs(a1 - a0) / 45 - 1e-9))
    step = (a1 - a0) / n
    k = r / math.cos(math.radians(step / 2))
    return [
        _at(cx, cy, k, a0 + step * (i + 0.5)) + _at(cx, cy, r, a0 + step * (i + 1)) for i in range(n)
    ]


def circle(cx, cy, r):
    return _at(cx, cy, r, 0), _curve(cx, cy, r, 0, 360)


def ring(cx, cy, r, a0, a1, width=LINE):
    """Part of a ring with flat ends. `r` runs through the middle of the line."""
    outer, inner = r + width / 2, r - width / 2
    return (
        _at(cx, cy, outer, a0),
        _curve(cx, cy, outer, a0, a1) + [_at(cx, cy, inner, a1)] + _curve(cx, cy, inner, a1, a0),
    )


def line(*points, width=LINE):
    """A bent line with flat ends and pointed bends."""
    h = width / 2
    left, right = [], []
    for i, p in enumerate(points):
        near = [q for q in (points[i - 1] if i else None, points[i + 1] if i + 1 < len(points) else None) if q]
        before = _unit(points[i - 1], p) if i else _unit(p, near[0])
        after = _unit(p, points[i + 1]) if i + 1 < len(points) else before
        nx, ny = -(before[1] + after[1]), before[0] + after[0]
        size = math.hypot(nx, ny)
        nx, ny = nx / size, ny / size
        k = h / (nx * -before[1] + ny * before[0])
        left.append((p[0] + nx * k, p[1] + ny * k))
        right.append((p[0] - nx * k, p[1] - ny * k))
    return polygon(left + right[::-1], 0)


def pipe(*points, width=LINE, radius=4.0):
    """A line with flat ends and round bends. `radius` is measured in the middle of the line."""
    h = width / 2
    left, right = [], []
    d = _unit(points[0], points[1])
    left.append((points[0][0] - d[1] * h, points[0][1] + d[0] * h))
    right.append((points[0][0] + d[1] * h, points[0][1] - d[0] * h))
    for a, p, b in zip(points, points[1:], points[2:]):
        d, e = _unit(a, p), _unit(p, b)
        side = 1 if d[0] * e[1] - d[1] * e[0] > 0 else -1
        bend = math.degrees(math.acos(d[0] * e[0] + d[1] * e[1]))
        back = radius * math.tan(math.radians(bend / 2))
        cx, cy = p[0] - d[0] * back - side * d[1] * radius, p[1] - d[1] * back + side * d[0] * radius
        a0 = math.degrees(math.atan2(side * d[1], side * d[0]))
        for path, r in ((left, radius - side * h), (right, radius + side * h)):
            path.append(_at(cx, cy, r, a0))
            path += _curve(cx, cy, r, a0, a0 + side * bend)
    d, p = _unit(points[-2], points[-1]), points[-1]
    left.append((p[0] - d[1] * h, p[1] + d[0] * h))
    right.append((p[0] + d[1] * h, p[1] - d[0] * h))
    return left[0], left[1:] + _turn_back(right)


def _turn_back(path):
    ends = [s[-2:] for s in path]
    return [ends[-1]] + [seg[:-2] + p for seg, p in zip(path[:0:-1], ends[-2::-1])]


def _unit(a, b):
    d = math.dist(a, b)
    return (b[0] - a[0]) / d, (b[1] - a[1]) / d


def moved(outlines, dx=0.0, dy=0.0, degrees=0.0):
    """Turns around the middle of the square, then moves."""
    a = math.radians(degrees)

    def point(x, y):
        x, y = x - 16, y - 16
        return 16 + x * math.cos(a) - y * math.sin(a) + dx, 16 + x * math.sin(a) + y * math.cos(a) + dy

    def segment(s):
        return sum((point(*s[i : i + 2]) for i in range(0, len(s), 2)), ())

    return [(point(*start), [segment(s) for s in segments]) for start, segments in outlines]


# Launcher


def clock():
    return solid(circle(16, 16, 13)) + cut(line((16, 7.8), (16, 17), (23.2, 17), width=CUT))


def weather():
    cloud = [circle(9.8, 15, 6.6), circle(18.6, 10.8, 8.4), circle(23.8, 16, 5.6), box(9.8, 12, 23.8, 21.6)]
    rain = [line((x + 2, 24), (x - 0.8, 29.6), width=CUT) for x in (10.4, 16.8, 23.2)]
    return solid(*cloud, *rain)


def files():
    back = polygon([(3, 11), (3, 5), (12.6, 5), (15.6, 8), (29, 8), (29, 11)], 1.8)
    return solid(back, tile(3, 14, 29, 27.4, 3.4))


def music():
    beam = polygon([(10, 7.4), (28, 3.4), (28, 9.8), (10, 13.8)], 0.8)
    stems = [box(10, 9, 13.6, 24.4), box(24.4, 6, 28, 21)]
    return solid(beam, *stems, circle(8.8, 24.2, 4.8), circle(23.2, 20.8, 4.8))


def notes():
    pencil = [
        polygon([(12.2, 1.4), (19.8, 1.4), (19.8, 4.6), (12.2, 4.6)], 1),
        box(12.2, 7.4, 19.8, 22.2),
        polygon([(12.2, 24.6), (19.8, 24.6), (16, 31)], 0.8),
    ]
    return solid(*moved(pencil, 1.6, -1.6, 45), box(17, 25.6, 29, 29.2))


def snake():
    body = pipe((2.8, 26), (25.2, 26), (25.2, 16), (6.8, 16), (6.8, 6.4), (17, 6.4), width=6.2, radius=4.4)
    return solid(body, circle(17.4, 6.4, 4.6), circle(27.4, 6.4, 2.7)) + cut(circle(18.4, 5.2, 1.5))


def games():
    pad = polygon([(7.4, 7.6), (24.6, 7.6), (28.4, 10.6), (30, 25), (26.4, 26.4), (21, 20.6), (11, 20.6), (5.6, 26.4),
                   (2, 25), (3.6, 10.6)], 3)
    x, y, r, w = 10.4, 13.8, 3.6, 1.3
    cross = [(x - w, y - r), (x + w, y - r), (x + w, y - w), (x + r, y - w), (x + r, y + w), (x + w, y + w),
             (x + w, y + r), (x - w, y + r), (x - w, y + w), (x - r, y + w), (x - r, y - w), (x - w, y - w)]
    return solid(pad) + cut(polygon(cross, 0.01), circle(23.6, 11.6, 1.8), circle(20, 15.8, 1.8))


def emulators():
    case = polygon([(4, 3), (24, 3), (24, 7), (28, 7), (28, 29), (4, 29)], 1.6)
    return solid(case) + cut(tile(7.5, 9.5, 24.5, 21, 1.8),
                             polygon([(12.4, 23.6), (19.6, 23.6), (16, 27)], 0.6))


def calculator():
    keys = [box(x, y, x + 4.6, y + 3.8) for x in (9.9, 17.5) for y in (15, 21.8)]
    return solid(tile(5, 2.6, 27, 29.4, 4.6)) + cut(box(9.9, 7.2, 22.1, 12), *keys)


def terminal():
    prompt = line((8.4, 10.6), (13.8, 16), (8.4, 21.4), width=CUT)
    return solid(tile(2.8, 4.6, 29.2, 27.4, 5)) + cut(prompt, box(16.6, 18.8, 23.8, 18.8 + CUT))


def recorder():
    holder = ring(16, 13.6, 9.2, 90, 270, CUT + 0.2)
    return solid(tile(11.2, 2.4, 20.8, 18.4, 4.8), holder, box(14.2, 23, 17.8, 29.6))


def remote():
    keys = [box(x, y, x + 3.2, y + 3.2) for x in (11.2, 17.6) for y in (15.4, 21.6)]
    return solid(tile(7.2, 2.4, 24.8, 29.6, 4.8)) + cut(circle(16, 9, 2.9), *keys)


def store():
    awning = [polygon([(5.6, 2.8), (26.4, 2.8), (29.5, 11), (2.5, 11)], 1.4)]
    awning += [circle(x, 10.8, 4.5) for x in (7, 16, 25)]
    return solid(*awning, tile(4.6, 18.3, 27.4, 29.2, 2.4, "sw")) + cut(box(16.6, 21.4, 22.6, 29.2))


def radio():
    mast = polygon([(8, 11.4), (23.2, 3.2), (24.8, 6.2), (14.6, 11.4)])
    slots = [box(19.2, y, 25.2, y + GAP) for y in (14.8, 20.8)]
    return solid(tile(3.6, 11, 28.4, 27.4, 3.6), mast) + cut(circle(11.4, 19.2, 4.6), *slots)


def settings():
    teeth, points = 8, []
    for i in range(teeth):
        a = 360 / teeth * i
        points += [_at(16, 16, 10.2, a - 13.5), _at(16, 16, 13.8, a - 10.2)]
        points += [_at(16, 16, 13.8, a + 10.2), _at(16, 16, 10.2, a + 13.5)]
    return solid(polygon(points, 0.9)) + cut(circle(16, 16, 4.6))


# Status, controls and files


def wifi(bars=3):
    parts = [(_at(16, 26.8, 0.01, -45), [_at(16, 26.8, 6, -45)] + _curve(16, 26.8, 6, -45, 45))]
    parts += [ring(16, 26.8, r, -45, 45) for r in (10.8, 17.6)]
    return solid(*parts[:bars])


def bluetooth():
    rune = line((8.6, 10), (21.6, 21.6), (16, 26.8), (16, 5.2), (21.6, 10.4), (8.6, 22), width=3.2)
    return solid(rune)


def lock():
    shackle = [ring(16, 10, 6, 270, 450), box(8.2, 9.8, 11.8, 15), box(20.2, 9.8, 23.8, 15)]
    return solid(tile(4.8, 13.6, 27.2, 28.6, 4), *shackle)


def search():
    return solid(ring(13.4, 13.4, 8.6, 0, 180, 4), ring(13.4, 13.4, 8.6, 180, 360, 4), line((19.6, 19.6), (28.2, 28.2), width=4.4))


def _cone():
    return polygon([(2.6, 11.2), (7.6, 11.2), (15.4, 4.6), (15.4, 27.4), (7.6, 20.8), (2.6, 20.8)], 1)


def sound():
    return solid(_cone(), ring(12.6, 16, 8.4, 48, 132, 3.2), ring(12.6, 16, 14.8, 48, 132, 3.2))


def mute():
    return solid(_cone(), line((19.2, 11.6), (28, 20.4), width=3.4), line((28, 11.6), (19.2, 20.4), width=3.4))


def battery():
    shell = tile(1.8, 8.6, 27, 23.4, 4.6)
    return solid(shell, tile(27.6, 13.2, 30.2, 18.8, 1.2, "ne")) + cut(tile(4.8, 11.6, 24, 20.4, 2.2)) + solid(box(6.8, 13.6, 16.4, 18.4))


def install():
    head = line((7.6, 12.4), (16, 20.8), (24.4, 12.4), width=4)
    return solid(box(14, 3.4, 18, 18.6), head, box(5, 25, 27, 29))


def track():
    """A line with a siding."""
    return solid(line((2, 24.4), (30, 24.4), width=4.4), line((4, 24.4), (10, 22), (19.6, 9.6), (24, 7.6), (30, 7.6), width=4.4))


def timer():
    return solid(circle(16, 18, 11.6), box(12, 1.8, 20, 4.8)) + cut(line((16, 10.4), (16, 19.6), width=CUT))


def play():
    return solid(polygon([(7, 4), (28, 16), (7, 28)], 2))


def pause():
    return solid(tile(6, 4, 13.4, 28, 1.4), tile(18.6, 4, 26, 28, 1.4))


def following():
    return solid(polygon([(4.6, 5.4), (21, 16), (4.6, 26.6)], 1.8), tile(23, 5.4, 27.4, 26.6, 0.9))


def previous():
    return solid(polygon([(27.4, 5.4), (27.4, 26.6), (11, 16)], 1.8), tile(4.6, 5.4, 9, 26.6, 0.9))


def file():
    page = polygon([(5.4, 2.6), (15.6, 2.6), (15.6, 13), (26.6, 13), (26.6, 29.4), (5.4, 29.4)], 2.2)
    return solid(page, polygon([(18.6, 2.6), (26.6, 10), (18.6, 10)], 0.8))


def text():
    return file() + cut(box(10, 16.4, 22, 16.4 + CUT), box(10, 22.2, 18.4, 22.2 + CUT))


def send():
    waves = [ring(16, 16, r, a - 42, a + 42, 3.2) for r in (8, 14) for a in (90, 270)]
    return solid(circle(16, 16, 3.2), *waves)


def done():
    return solid(line((4.6, 16.4), (12.6, 24.4), (27.6, 8.4), width=4.4))


def card():
    body = polygon([(5, 2.6), (20, 2.6), (27, 9.6), (27, 29.4), (5, 29.4)], 2.6)
    return solid(body) + cut(*[box(x, 9.2, x + CUT, 15.8) for x in (8.5, 14.5, 20.5)])


def moon():
    cx, cy, r, sx, sy, sr = 16, 16, 13, 22.4, 11.2, 10
    d = math.hypot(sx - cx, sy - cy)
    toward = math.degrees(math.atan2(sx - cx, cy - sy))
    half = math.degrees(math.acos((r * r + d * d - sr * sr) / (2 * r * d)))
    back = math.degrees(math.acos((sr * sr + d * d - r * r) / (2 * sr * d)))
    outer = _curve(cx, cy, r, toward + half, toward - half + 360)
    inner = _curve(sx, sy, sr, toward + 180 + back - 360, toward + 180 - back - 360)
    return solid((_at(cx, cy, r, toward + half), outer + inner))


def bell():
    body = (4, 24), [(7.4, 20.8, 7.4, 14.6), (7.4, 4.4, 16, 4.4), (24.6, 4.4, 24.6, 14.6), (24.6, 20.8, 28, 24)]
    clapper = (11.2, 24 + GAP), [(20.8, 24 + GAP), (20.2, 30.8, 16, 30.8), (11.8, 30.8, 11.2, 24 + GAP)]
    return solid(body, clapper, box(16 - LINE / 2, 1.4, 16 + LINE / 2, 6))


def camera():
    """The lens is a disc in a cut ring, a gap wide."""
    return solid(tile(3, 8, 29, 27, 4.6), tile(10.5, 4.6, 21.5, 12, 2.2, "ne")) + \
        cut(circle(16, 17.4, 6.2)) + solid(circle(16, 17.4, 3.2))


ICONS = {
    "clock": clock, "weather": weather, "files": files, "music": music, "notes": notes, "snake": snake, "games": games, "emulators": emulators,
    "calculator": calculator, "terminal": terminal, "recorder": recorder, "remote": remote, "store": store,
    "settings": settings, "radio": radio, "wifi": wifi, "wifi-2": lambda: wifi(2), "wifi-1": lambda: wifi(1),
    "battery": battery, "bluetooth": bluetooth, "lock": lock, "search": search, "sound": sound, "mute": mute, "install": install, "track": track,
    "timer": timer, "play": play, "pause": pause, "next": following, "previous": previous, "file": file,
    "text": text, "send": send, "done": done, "moon": moon, "card": card, "camera": camera, "bell": bell,
}


def svg(outlines):
    """Whole numbers in a 256-unit square, which is also the format the device reads."""
    number = lambda v: str(min(255, max(0, round(v * 8))))
    path = []
    for start, segments in outlines:
        path.append("M" + " ".join(map(number, start)))
        path += [("L" if len(s) == 2 else "Q") + " ".join(map(number, s)) for s in segments]
        path.append("Z")
    return f'<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 256 256"><path d="{"".join(path)}"/></svg>\n'


def main():
    OUT.mkdir(parents=True, exist_ok=True)
    for name, draw in ICONS.items():
        (OUT / f"{name}.svg").write_text(svg(draw()))
    print(f"{len(ICONS)} icons in {OUT}")


if __name__ == "__main__":
    main()
