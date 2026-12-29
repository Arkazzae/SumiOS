#!/usr/bin/env python3
"""Draws the files in this folder, one picture in several formats. tests/test_pictures.c has the
same formula and compares every pixel.

    python3 tests/pictures/make.py

Needs Pillow. The files are in the repository, so the tests do not."""
from pathlib import Path
import sys

from PIL import Image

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


if __name__ == "__main__":
    main()
