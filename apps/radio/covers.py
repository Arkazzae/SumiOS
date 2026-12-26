#!/usr/bin/env python3
"""Draws the covers of the stations Radio knows and writes them to apps/radio/covers.c.

    python3 apps/radio/covers.py [sheet.png]

Each cover is drawn at 768 x 768, then brought down to 96 x 96 for the system and to 76, 54 and 34
for the dial, each size with its own 16 colours. The order is that of the names in list.c. Needs
Pillow. Give a file name to also get a sheet of all the covers at every size, to look at.

The backgrounds behind the covers are in backdrops.c. When a cover changes, the test prints them.
"""

import math
import random
import sys
from pathlib import Path

from PIL import Image, ImageDraw

OUT = Path(__file__).resolve().parent / "covers.c"
Z = 768


def h(c):
    return tuple(int(c[i:i + 2], 16) for i in (1, 3, 5))


def vg(top, bottom):
    a, b = h(top), h(bottom)
    im = Image.new("RGB", (Z, Z))
    d = ImageDraw.Draw(im)
    for y in range(Z):
        t = y / (Z - 1)
        d.line([(0, y), (Z, y)], fill=tuple(round(a[i] + (b[i] - a[i]) * t) for i in range(3)))
    return im


def flat(c):
    return Image.new("RGB", (Z, Z), h(c))


def disc(d, cx, cy, r, c):
    d.ellipse((cx - r, cy - r, cx + r, cy + r), fill=h(c))


# --- The covers ---

def sunrise():  # RMF FM: a sun coming up over rolling hills.
    im = vg("#FF9A3C", "#FFD27A"); d = ImageDraw.Draw(im)
    disc(d, 384, 430, 170, "#FFF4C7")
    for k, (c, base, amp, ph) in enumerate([("#E9813A", 470, 50, 0.3), ("#4F9A5A", 560, 60, 1.6),
                                             ("#2C6B45", 660, 55, 3.1)]):
        pts = [(x, base + amp * math.sin(x / Z * math.pi * 2.2 + ph)) for x in range(-10, Z + 20, 8)]
        d.polygon(pts + [(Z + 20, Z), (-10, Z)], fill=h(c))
    return im


def lighthouse():  # Radio ZET: a lighthouse at dusk.
    im = vg("#1B2A5C", "#3E5C9A"); d = ImageDraw.Draw(im)
    d.polygon([(400, 250), (Z, 120), (Z, 330)], fill=h("#F6E7A6"))
    for x, y in [(110, 120), (210, 200), (90, 300), (300, 90), (620, 440)]:
        disc(d, x, y, 9, "#F6E7A6")
    d.polygon([(330, 650), (360, 280), (440, 280), (470, 650)], fill=h("#F4F1E8"))
    for y0, y1 in [(360, 420), (500, 560)]:
        t0, t1 = (y0 - 280) / 370, (y1 - 280) / 370
        d.polygon([(360 - 30 * t0, y0), (440 + 30 * t0, y0), (440 + 30 * t1, y1), (360 - 30 * t1, y1)],
                  fill=h("#2F8F9D"))
    d.rectangle((345, 210, 455, 280), fill=h("#F6E7A6"))
    d.polygon([(330, 210), (400, 150), (470, 210)], fill=h("#2F8F9D"))
    d.rectangle((0, 640, Z, Z), fill=h("#12204A"))
    for y in (690, 740):
        d.rectangle((120, y, 300, y + 10), fill=h("#3E5C9A"))
        d.rectangle((480, y + 20, 680, y + 30), fill=h("#3E5C9A"))
    return im


def disco():  # Radio Eska: a mirror ball.
    im = vg("#3A1468", "#7A2C8F"); d = ImageDraw.Draw(im)
    d.rectangle((378, 0, 390, 170), fill=h("#C9B8E8"))
    cx, cy, r = 384, 400, 230
    m = Image.new("L", (Z, Z), 0); ImageDraw.Draw(m).ellipse((cx - r, cy - r, cx + r, cy + r), fill=255)
    ball = Image.new("RGB", (Z, Z), h("#9C8FC4")); b = ImageDraw.Draw(ball)
    rnd = random.Random(3)
    for j in range(-6, 7):
        for i in range(-7, 8):
            x, y = cx + i * 38 - 19, cy + j * 38 - 19
            shade = rnd.choice(["#B9AEDB", "#9C8FC4", "#7F72AD", "#DDD6F2", "#6A5E9A"])
            if (x - cx + 60) ** 2 + (y - cy + 80) ** 2 < 90 ** 2:
                shade = "#F5F2FF"
            b.rectangle((x + 3, y + 3, x + 35, y + 35), fill=h(shade))
    im.paste(ball, (0, 0), m)
    for x, y, s in [(120, 150, 34), (640, 220, 28), (110, 560, 24), (660, 600, 36)]:
        d.polygon([(x, y - s), (x + s * .28, y - s * .28), (x + s, y), (x + s * .28, y + s * .28), (x, y + s),
                   (x - s * .28, y + s * .28), (x - s, y), (x - s * .28, y - s * .28)], fill=h("#FFE9A8"))
    return im


def microphone():  # VOX FM: a microphone on a stand.
    im = flat("#FFC83D"); d = ImageDraw.Draw(im)
    d.rounded_rectangle((300, 110, 468, 430), 84, fill=h("#2B2B33"))
    for y in range(170, 410, 46):
        d.rectangle((316, y, 452, y + 14), fill=h("#45454F"))
    d.arc((250, 250, 518, 520), 0, 180, fill=h("#2B2B33"), width=26)
    d.rectangle((371, 515, 397, 640), fill=h("#2B2B33"))
    d.rounded_rectangle((280, 630, 488, 662), 16, fill=h("#2B2B33"))
    for k, r in enumerate((150, 230)):
        d.arc((384 - r - 40, 270 - r, 384 + r - 40, 270 + r), 140, 220, fill=h("#E8892B"), width=22)
        d.arc((384 - r + 40, 270 - r, 384 + r + 40, 270 + r), -40, 40, fill=h("#E8892B"), width=22)
    return im


def storm():  # Antyradio: a lightning bolt out of a dark cloud.
    im = flat("#3B4458"); d = ImageDraw.Draw(im)
    for cx, cy, r in [(250, 270, 120), (400, 220, 150), (540, 280, 115), (330, 320, 110), (470, 330, 110)]:
        disc(d, cx, cy, r, "#1A1F2B")
    d.polygon([(420, 360), (300, 560), (390, 560), (330, 720), (500, 480), (410, 480), (470, 360)],
              fill=h("#FFB020"))
    for x in (150, 250, 560, 660):
        for y in (470, 600):
            d.line([(x + (y - 470) // 6, y), (x + (y - 470) // 6 - 30, y + 70)], fill=h("#8FA0C0"), width=14)
    return im


def coffee():  # Radio 357: a cup of coffee in the morning.
    im = flat("#F2E3CF"); d = ImageDraw.Draw(im)
    d.rectangle((0, 560, Z, Z), fill=h("#C8693D"))
    d.ellipse((150, 560, 618, 640), fill=h("#E7D3B8"))
    d.rounded_rectangle((230, 330, 530, 600), 70, fill=h("#2F6F73"))
    d.rectangle((230, 330, 530, 420), fill=h("#2F6F73"))
    d.arc((470, 380, 600, 520), -90, 90, fill=h("#2F6F73"), width=30)
    d.ellipse((230, 300, 530, 360), fill=h("#5B3A29"))
    for x in (300, 380, 460):
        pts = [(x + 22 * math.sin(t / 30), 270 - t) for t in range(0, 170, 6)]
        d.line(pts, fill=h("#FFFFFF"), width=18, joint="curve")
    return im


def planet():  # Radio Nowy Świat: a new world with a ring.
    im = vg("#1D1446", "#40307A"); d = ImageDraw.Draw(im)
    rnd = random.Random(11)
    for _ in range(26):
        disc(d, rnd.randrange(30, Z - 30), rnd.randrange(30, Z - 30), rnd.choice((5, 7, 10)), "#E8E2FF")
    cx, cy, r = 384, 400, 190
    d.ellipse((cx - 330, cy - 70, cx + 330, cy + 70), outline=h("#FF9E7A"), width=26)
    disc(d, cx, cy, r, "#4FC3A1")
    d.chord((cx - r, cy - r, cx + r, cy + r), 200, 340, fill=h("#3BA888"))
    d.ellipse((cx - 120, cy + 40, cx + 30, cy + 110), fill=h("#3BA888"))
    d.chord((cx - 330, cy - 70, cx + 330, cy + 70), 0, 180, outline=h("#FF9E7A"), width=26)
    d.rectangle((cx - 330, cy - 80, cx + 330, cy), fill=None)
    # The front half of the ring goes over the planet.
    ring = Image.new("L", (Z, Z), 0)
    ImageDraw.Draw(ring).ellipse((cx - 330, cy - 70, cx + 330, cy + 70), outline=255, width=26)
    ImageDraw.Draw(ring).rectangle((0, 0, Z, cy), fill=0)
    im.paste(Image.new("RGB", (Z, Z), h("#FF9E7A")), (0, 0), ring)
    return im


def gold():  # Złote Przeboje: a golden record.
    im = flat("#123F4A"); d = ImageDraw.Draw(im)
    cx, cy = 384, 384
    disc(d, cx, cy, 300, "#C8901E")
    for r in (270, 235, 200, 165):
        d.ellipse((cx - r, cy - r, cx + r, cy + r), outline=h("#A8731A"), width=8)
    d.pieslice((cx - 300, cy - 300, cx + 300, cy + 300), 200, 250, fill=h("#F4CF66"))
    d.pieslice((cx - 300, cy - 300, cx + 300, cy + 300), 20, 70, fill=h("#F4CF66"))
    disc(d, cx, cy, 110, "#F7EBD0")
    disc(d, cx, cy, 18, "#123F4A")
    return im


def headphones():  # Heart: a pair of headphones.
    im = vg("#8ED8C8", "#5BB8A8"); d = ImageDraw.Draw(im)
    d.arc((170, 140, 598, 568), 180, 360, fill=h("#1F3A44"), width=46)
    d.rectangle((170, 350, 216, 440), fill=h("#1F3A44"))
    d.rectangle((552, 350, 598, 440), fill=h("#1F3A44"))
    for x in (140, 508):
        d.rounded_rectangle((x, 390, x + 120, 610), 54, fill=h("#1F3A44"))
        inner = x + 70 if x < 300 else x
        d.rounded_rectangle((inner, 420, inner + 50, 580), 25, fill=h("#FF8C6B"))
    return im


def skyline():  # Capital: a city at sunset.
    im = vg("#FF7E5F", "#6A3D8F"); d = ImageDraw.Draw(im)
    disc(d, 520, 360, 120, "#FFD18A")
    x = 0
    rnd = random.Random(5)
    for w, top in [(110, 430), (90, 330), (130, 470), (80, 260), (120, 400), (100, 350), (140, 450)]:
        d.rectangle((x, top, x + w, Z), fill=h("#2A1B45"))
        for wy in range(top + 30, Z - 30, 60):
            for wx in range(x + 18, x + w - 30, 40):
                if rnd.random() < .35:
                    d.rectangle((wx, wy, wx + 18, wy + 28), fill=h("#FFC56B"))
        x += w
    return im


def cassette():  # Heart 80s: a cassette tape.
    im = vg("#1A1236", "#2D1B55"); d = ImageDraw.Draw(im)
    for i, c in enumerate(["#FF4FA3", "#FFB347", "#3FD6E0"]):
        d.rectangle((0, 600 + i * 40, Z, 630 + i * 40), fill=h(c))
    d.rounded_rectangle((110, 200, 658, 560), 40, fill=h("#3FD6E0"))
    d.rounded_rectangle((160, 240, 608, 330), 16, fill=h("#F7F3E8"))
    d.rectangle((160, 300, 608, 318), fill=h("#FF4FA3"))
    d.rounded_rectangle((220, 360, 548, 470), 50, fill=h("#1A1236"))
    for x in (290, 478):
        disc(d, x, 415, 38, "#F7F3E8"); disc(d, x, 415, 16, "#1A1236")
    d.polygon([(230, 560), (260, 500), (508, 500), (538, 560)], fill=h("#2BB0BA"))
    return im


def speaker():  # Radio X: a loudspeaker.
    im = flat("#FF6A2B"); d = ImageDraw.Draw(im)
    d.rounded_rectangle((170, 90, 598, 690), 40, fill=h("#24201E"))
    disc(d, 384, 240, 80, "#4A4440"); disc(d, 384, 240, 30, "#24201E")
    disc(d, 384, 500, 160, "#4A4440"); disc(d, 384, 500, 120, "#24201E"); disc(d, 384, 500, 50, "#6E6560")
    for y in (110, 670):
        for x in (196, 572):
            disc(d, x, y, 10, "#6E6560")
    return im


def piano():  # Classic FM: the keys of a piano.
    im = vg("#7A1E3A", "#4E1226"); d = ImageDraw.Draw(im)
    top, bottom = 300, 640
    d.rectangle((60, top - 30, 708, bottom + 10), fill=h("#2A0B16"))
    w = 648 / 9
    for i in range(9):
        d.rectangle((60 + i * w + 4, top, 60 + (i + 1) * w - 4, bottom), fill=h("#FBF6EC"))
    for i in (1, 2, 4, 5, 6, 8):
        x = 60 + i * w
        d.rectangle((x - 22, top, x + 22, top + 200), fill=h("#1A0A10"))
    d.rectangle((60, top - 30, 708, top), fill=h("#C9A14A"))
    return im


def bubbles():  # LBC: two people talking.
    im = flat("#2F5BD3"); d = ImageDraw.Draw(im)
    d.rounded_rectangle((90, 130, 520, 400), 80, fill=h("#FFFFFF"))
    d.polygon([(170, 380), (150, 500), (290, 395)], fill=h("#FFFFFF"))
    d.rounded_rectangle((260, 360, 690, 620), 80, fill=h("#FFCE3A"))
    d.polygon([(600, 600), (630, 710), (480, 610)], fill=h("#FFCE3A"))
    for i in range(3):
        disc(d, 220 + i * 85, 265, 26, "#2F5BD3")
    for y in (450, 530):
        d.rounded_rectangle((320, y - 14, 630 if y == 450 else 540, y + 14), 14, fill=h("#2F5BD3"))
    return im


def globe():  # BBC World Service: the globe.
    im = vg("#0B2E4F", "#16507A"); d = ImageDraw.Draw(im)
    cx, cy, r = 384, 384, 270
    m = Image.new("L", (Z, Z), 0); ImageDraw.Draw(m).ellipse((cx - r, cy - r, cx + r, cy + r), fill=255)
    g = Image.new("RGB", (Z, Z), h("#2E8FC9")); gd = ImageDraw.Draw(g)
    for poly in [[(200, 220), (330, 170), (420, 230), (380, 330), (290, 360), (230, 310)],
                 [(330, 420), (430, 400), (470, 500), (420, 610), (360, 580)],
                 [(470, 200), (590, 240), (620, 340), (540, 360), (490, 300)]]:
        gd.polygon(poly, fill=h("#7BD389"))
    for k in (-2, -1, 0, 1, 2):
        e = abs(k) * 0.37 * r
        gd.ellipse((cx - (r - e), cy - r, cx + (r - e), cy + r), outline=h("#D8F0FF"), width=8)
    for k in (-2, -1, 1, 2):
        y = cy + k * r * 0.4
        half = math.sqrt(max(0, r * r - (y - cy) ** 2))
        gd.line([(cx - half, y), (cx + half, y)], fill=h("#D8F0FF"), width=8)
    gd.line([(cx - r, cy), (cx + r, cy)], fill=h("#D8F0FF"), width=8)
    im.paste(g, (0, 0), m)
    d.ellipse((cx - r, cy - r, cx + r, cy + r), outline=h("#D8F0FF"), width=10)
    return im


def rain():  # KEXP: rain over evergreen hills.
    im = vg("#8FA9B8", "#C9D6DC"); d = ImageDraw.Draw(im)
    for cx, cy, r in [(250, 220, 100), (380, 180, 130), (510, 230, 95), (320, 260, 90), (450, 270, 90)]:
        disc(d, cx, cy, r, "#F4F7F8")
    for x in range(200, 600, 60):
        for y0 in (380, 470):
            yy = y0 + (x // 60 % 2) * 40
            d.line([(x, yy), (x - 14, yy + 40)], fill=h("#3D6E8C"), width=12)

    def tree(x, y, s, c):
        for k in range(3):
            d.polygon([(x, y - s * (1.5 - .42 * k)), (x - s * (.34 + .12 * k), y - s * (.78 - .36 * k)),
                       (x + s * (.34 + .12 * k), y - s * (.78 - .36 * k))], fill=h(c))
    for x, s in [(80, 260), (220, 300), (560, 280), (700, 250)]:
        tree(x, 720, s, "#2F6B4F")
    d.rectangle((0, 700, Z, Z), fill=h("#1E4A37"))
    for x, s in [(380, 330), (640, 300)]:
        tree(x, 790, s, "#1E4A37")
    return im


def island():  # Radio Paradise: an island at dusk.
    im = vg("#F66D69", "#FFD062"); d = ImageDraw.Draw(im)
    disc(d, 468, 334, 167, "#FFEFC2")
    d.rectangle((0, 426, Z, Z), fill=h("#139FAF"))
    for y, w in [(448, 114), (488, 78), (532, 58), (572, 38)]:
        d.rounded_rectangle((458 - w, y, 458 + w, y + 16), 8, fill=h("#FCD796"))
    ink = h("#192050")
    d.ellipse((-260, 544, 532, 1150), fill=ink)
    d.polygon([(162, 579), (229, 579), (240, 407), (300, 240), (276, 240), (202, 405)], fill=ink)
    for x, y, bend in [(40, 270, 126), (107, 410, 140), (150, 88, 30),
                       (384, 74, -28), (541, 207, 100), (451, 361, 114)]:
        points = []
        for j in range(25):
            t = j / 24
            points.append((288 + t * (x - 288), 244 + t * (y - 244) - 4 * bend * t * (1 - t)))
        d.polygon(points + [(x, y), (288 + (x - 288) * .52, (y + 244) / 2 - bend + 66)], fill=ink)
    return im


def grooves():  # FIP: vinyl grooves.
    im = vg("#FF4784", "#90195F"); d = ImageDraw.Draw(im)
    disc(d, 384, 384, 298, "#210E42")
    for radius in (170, 212, 254):
        box = (384 - radius, 384 - radius, 384 + radius, 384 + radius)
        for start in (12, 192):
            d.arc(box, start, start + 58, fill=h("#B985EE"), width=18)
    disc(d, 384, 384, 112, "#FFCA65")
    disc(d, 384, 384, 32, "#210E42")
    return im


def mast():  # Deutschlandfunk: a transmitting tower.
    im = vg("#153EA1", "#46CCF9"); d = ImageDraw.Draw(im)
    white = h("#F6FCFF")
    for r in (148, 236):
        for start in (-48, 132):
            d.arc((384-r, 304-r, 384+r, 304+r), start, start + 96, fill=white, width=34)
    d.polygon([(384, 300), (238, 680), (296, 680), (384, 423), (472, 680), (530, 680)], fill=white)
    d.line([(305, 592), (463, 592)], fill=white, width=30)
    disc(d, 384, 304, 70, "#FFE264")
    return im


def lake():  # WBEZ Chicago: the city across Lake Michigan.
    im = vg("#5434A4", "#FF9459"); d = ImageDraw.Draw(im)
    disc(d, 514, 362, 135, "#FFC683")
    for x, y, w in [(0, 352, 116), (112, 262, 82), (192, 336, 160), (322, 281, 107),
                    (412, 393, 136), (548, 309, 79), (602, 360, 166)]:
        d.rectangle((x, y, x + w, 516), fill=h("#442072"))
    for x, y, w in [(0, 434, 251), (193, 349, 58), (236, 218, 112), (252, 172, 80),
                    (348, 373, 45), (372, 431, 420), (486, 359, 85), (621, 291, 80)]:
        d.rectangle((x, y, x + w, 532), fill=h("#161438"))
    for x in (267, 316):
        d.line([(x, 92), (x, 203)], width=15, fill=h("#161438"))
    d.rectangle((0, 532, Z, Z), fill=h("#2761A8"))
    for x, y, w in [(168, 572, 180), (437, 560, 158), (324, 616, 187), (89, 652, 172), (417, 684, 202)]:
        d.rounded_rectangle((x, y, x+w, y+16), 8, fill=h("#80D7FB"))
    return im


COVERS = [("rmffm", sunrise), ("radiozet", lighthouse), ("radioeska", disco), ("voxfm", microphone),
          ("antyradio", storm), ("radio357", coffee), ("radionowyswiat", planet),
          ("zloteprzeboje", gold), ("heart", headphones), ("capital", skyline),
          ("heart80s", cassette), ("radiox", speaker), ("classicfm", piano), ("lbc", bubbles),
          ("bbcworldservice", globe), ("kexp", rain), ("radioparadise", island),
          ("fip", grooves), ("deutschlandfunk", mast), ("wbezchicago", lake)]


# The sizes, each with the type and name of its array in covers.c.
SIZES = [
    (96, "os_picture_t", "radio_covers"),
    (76, "cover_big_t", "radio_big"),
    (54, "cover_mid_t", "radio_mid"),
    (34, "cover_small_t", "radio_small"),
]

HEADER = """/* The drawn covers in 16 colours: 96 x 96 for the system, and at the three sizes of the dial,
 * each brought down from the drawing and given its own 16 colours. Our own drawings, in the order
 * of the names in list.c. Made by covers.py: change that, not this. */
#include "radio.h"
"""


def sized(im, z):
    small = im.resize((z, z), Image.LANCZOS)
    return small.quantize(16, method=Image.Quantize.MEDIANCUT, kmeans=6, dither=Image.Dither.NONE)


def rgb565(r, g, b):
    return round(r * 31 / 255) << 11 | round(g * 63 / 255) << 5 | round(b * 31 / 255)


def packed(q):
    """The 16 colours as RGB565, and the pixels two to a byte, the left one low."""
    pal = q.getpalette()[:48]
    pal += [0] * (48 - len(pal))
    colours = [rgb565(*pal[k * 3:k * 3 + 3]) for k in range(16)]
    px = q.tobytes()
    return colours, [px[j] | px[j + 1] << 4 for j in range(0, len(px), 2)]


def wrapped(first, items, last):
    """Items after `first`, with `last` after the final one, in lines of at most 100 columns."""
    lines, line = [], first
    for i, item in enumerate(items):
        word = item + ("," if i < len(items) - 1 else last)
        if line.strip() and len(line) + 1 + len(word) > 100:
            lines.append(line)
            line = "      " + word
        else:
            line += (" " if line[-1] != "{" else "") + word
    return lines + [line]


def entry(key, colours, pixels):
    lines = ["    /* " + key + " */"]
    lines += wrapped("    {{", [f"0x{c:04x}" for c in colours], "},")
    lines += wrapped("     {", [f"0x{b:02x}" for b in pixels], "}},")
    return lines


def main():
    drawn = [(key, draw()) for key, draw in COVERS]
    lines = [HEADER]
    sheet = Image.new("RGB", (len(drawn) * 100, len(SIZES) * 100), (70, 70, 90))
    for row, (z, kind, name) in enumerate(SIZES):
        lines.append(f"const {kind} {name}[COVERS] = {{")
        for i, (key, master) in enumerate(drawn):
            q = sized(master, z)
            lines += entry(key, *packed(q))
            sheet.paste(q.convert("RGB"), (i * 100 + 2, row * 100 + 2))
        lines.append("};")
        lines.append("")
    OUT.write_text("\n".join(lines[:-1]) + "\n")
    if len(sys.argv) > 1:
        sheet.save(sys.argv[1])


if __name__ == "__main__":
    main()
