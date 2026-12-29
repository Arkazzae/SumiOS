#!/usr/bin/env python3
"""Draws the files in this folder: one picture in several formats, which tests/test_pictures.c
compares pixel by pixel with the same formula, and three for the test of the Files app.

    python3 tests/pictures/make.py

Needs Pillow. The files are in the repository, so the tests do not."""
import math
from pathlib import Path
import sys

from PIL import Image, ImageDraw

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from test_pictures_compare import chunk, filtered  # noqa: E402
import struct  # noqa: E402
import zlib  # noqa: E402

HERE = Path(__file__).resolve().parent
W, H = 120, 80


def colour(x, y):
    if (x - 34) ** 2 + (y - 30) ** 2 < 400:
        return 240, 200, 40
    if 70 <= x < 110 and 44 <= y < 70:
        return 24, 40, 160
    return x * 2, y * 3, 120


def interlaced_png(im):
    data = b""
    for x0, dx, y0, dy in ((0, 8, 0, 8), (4, 8, 0, 8), (0, 4, 4, 8), (2, 4, 0, 4), (0, 2, 2, 4), (1, 2, 0, 2),
                           (0, 1, 1, 2)):
        lines = [bytes(v for x in range(x0, W, dx) for v in im.getpixel((x, y))) for y in range(y0, H, dy)]
        data += filtered(lines, 3)
    return (b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", W, H, 8, 2, 0, 0, 1)) +
            chunk(b"IDAT", zlib.compress(data, 9)) + chunk(b"IEND", b""))


def blend(a, b, t):
    return tuple(round(p + (q - p) * t) for p, q in zip(a, b))


def valley(w, h):
    """An evening over a lake."""
    im = Image.new("RGB", (w, h))
    d = ImageDraw.Draw(im)
    shore = h * 0.68
    for y in range(h):
        t = min(1, y / shore)
        sky = blend((38, 58, 120), (246, 170, 110), t ** 1.6)
        d.line((0, y, w, y), fill=sky if y < shore else blend((226, 150, 110), (30, 46, 92), (y - shore) / (h - shore)))
    d.ellipse((w * .64, h * .38, w * .74, h * .38 + w * .1), fill=(255, 236, 180))
    ridges = (((142, 112, 150), .50, .11, 3.1, .4), ((92, 78, 124), .57, .09, 4.7, 2.2), ((46, 50, 84), .64, .06, 7.9, 1.1))
    for colour_, base, high, rate, shift in ridges:
        line = [(x, h * (base - high * (math.sin(x / w * rate + shift) * .6 + math.sin(x / w * rate * 2.7 + shift) * .3 +
                                        abs(math.sin(x / w * rate * 9 + shift)) * .18))) for x in range(0, w + 8, 8)]
        d.polygon(line + [(w, shore), (0, shore)], fill=colour_)
    for i in range(26):
        y = shore + (h - shore) * (i / 26) ** 1.3 + 4
        half = w * (.05 - .025 * i / 26) * (1 + .5 * math.sin(i * 2.3))
        d.line((w * .69 - half, y, w * .69 + half, y), fill=blend((255, 226, 170), (120, 110, 130), i / 26), width=max(2, h // 200))
    for i in range(7):
        x, tall = w * (.02 + .035 * i), h * (.30 - .025 * i + .05 * (i % 2))
        for k in range(4):
            top = h * .93 - tall + tall * k * .2
            half = w * .012 * (k + 1.4)
            d.polygon([(x, top), (x - half, top + tall * .34), (x + half, top + tall * .34)], fill=(18, 24, 40))
        d.rectangle((x - w * .003, h * .9, x + w * .003, h), fill=(18, 24, 40))
    d.rectangle((0, h * .95, w, h), fill=(18, 24, 40))
    return im


def ticket(w, h):
    """A tall one with letters-like lines, as a picture of a phone's screen has them."""
    im = Image.new("RGB", (w, h), (244, 244, 248))
    d = ImageDraw.Draw(im)
    d.rounded_rectangle((w * .08, h * .08, w * .92, h * .92), w * .06, fill=(255, 255, 255))
    d.rounded_rectangle((w * .08, h * .08, w * .92, h * .3), w * .06, fill=(11, 95, 224))
    d.rectangle((w * .08, h * .24, w * .92, h * .3), fill=(11, 95, 224))
    d.rectangle((w * .16, h * .15, w * .56, h * .18), fill=(255, 255, 255))
    d.rectangle((w * .16, h * .21, w * .4, h * .225), fill=(150, 190, 250))
    for i, long in enumerate((.7, .5, .62, .3)):
        d.rectangle((w * .16, h * (.36 + .045 * i), w * (.16 + long), h * (.375 + .045 * i)), fill=(70, 74, 88))
    for y in range(12):
        for x in range(12):
            if (x * 7 + y * 5 + x * y) % 3 == 0 or x in (0, 11) or y in (0, 11):
                d.rectangle((w * (.29 + x * .035), h * .6 + y * w * .035, w * (.325 + x * .035) - 1, h * .6 + (y + 1) * w * .035 - 1),
                            fill=(17, 17, 20))
    return im


def fish():
    """16 x 16 with a transparent ground."""
    rows = ("................", "................", ".......OOO......", ".....OOOOOOO...O", "...OOOOOOOOOO.OO", "..OOWWOOLOOOOOOO",
            ".OOOWKOOLOOLOOOO", "OOOOWWOOLOOLOOO.", ".OOOOOOOLOOLOOOO", "..OOOOOOLOOOOOOO", "...OOOOOOOOOO.OO", ".....OOOOOOO...O",
            ".......OOO......", "................", "................", "................")
    im = Image.new("RGBA", (16, 16))
    colours = {".": (0, 0, 0, 0), "O": (242, 101, 34, 255), "W": (255, 255, 255, 255), "K": (0, 0, 0, 255), "L": (255, 190, 80, 255)}
    im.putdata([colours[c] for row in rows for c in row])
    return im


def main():
    im = Image.new("RGB", (W, H))
    im.putdata([colour(x, y) for y in range(H) for x in range(W)])
    im.save(HERE / "baseline.jpg", quality=93, subsampling=2, restart_marker_blocks=5)
    im.save(HERE / "progressive.jpg", quality=93, subsampling=0, progressive=True)
    exif = Image.Exif()
    exif[0x112] = 6
    im.transpose(Image.ROTATE_90).save(HERE / "turned.jpg", quality=93, subsampling=0, exif=exif)
    im.save(HERE / "colour.png", optimize=True)
    (HERE / "interlaced.png").write_bytes(interlaced_png(im))
    few = im.quantize(256)
    few.save(HERE / "palette.png", optimize=True)
    few.save(HERE / "interlaced.gif", interlace=1)
    few.save(HERE / "rows.gif", interlace=0)
    im.save(HERE / "colour.bmp")
    valley(3200, 2136).resize((1600, 1068), Image.LANCZOS).save(HERE / "valley.jpg", quality=80)
    ticket(480, 860).quantize(64).save(HERE / "ticket.png", optimize=True)
    fish().save(HERE / "fish.png")


if __name__ == "__main__":
    main()
