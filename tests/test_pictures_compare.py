"""The decoders in components/pictures against those of Pillow, and of libjpeg where djpeg is there.

    python3 tests/test_pictures_compare.py <bridge>

The pictures are drawn here. Without Pillow the tests are skipped: tests/test_pictures.c has files
of every kind and needs nothing else."""
import functools
import io
import math
from pathlib import Path
import random
import shutil
import struct
import subprocess
import sys
import tempfile
import unittest
import zlib

try:
    from PIL import Image, ImageChops, ImageDraw, ImageStat
except ImportError:
    Image = None

W, H = 240, 135
MEMORY = 45000
MORE, DONE, DAMAGED, LARGE, FOREIGN, LOST = range(6)
BRIDGE = None


@functools.lru_cache(maxsize=8)
def coloured(w, h):
    """Slopes, edges, a circle and some grain."""
    random.seed(w * 1000 + h)
    size = max(w, h)
    im = Image.new("RGB", (w, h))
    im.putdata([(x * 255 // max(w - 1, 1), y * 255 // max(h - 1, 1),
                 int(127 + 100 * math.sin(x * 9 / size) * math.cos(y * 7 / size)))
                for y in range(h) for x in range(w)])
    d = ImageDraw.Draw(im)
    d.ellipse((w * .2, h * .2, w * .5, h * .6), fill=(240, 200, 30))
    d.rectangle((w * .6, h * .5, w * .9, h * .8), fill=(20, 40, 160))
    d.line((0, h, w, 0), fill=(255, 255, 255), width=max(1, size // 60))
    return im


def drawing(w, h, mode="RGB"):
    return coloured(w, h).convert(mode)


def fit(w, h):
    scale = min(W / w, H / h, 1)
    return max(1, round(w * scale)), max(1, round(h * scale))


def area(im, scaled):
    """The mean under every pixel. Pillow's box takes whole pixels only, so there are more of them."""
    k = 6 if im.width < 1000 else 2
    return im.resize((im.width * k, im.height * k), Image.NEAREST).resize(scaled, Image.BOX)


def flat(im):
    """Over what lies under transparent pixels."""
    if im.mode in ("RGBA", "LA", "PA") or "transparency" in im.info:
        im = im.convert("RGBA")
        ground = Image.new("RGBA", im.size, (0xBF, 0xBF, 0xBF, 255))
        return Image.alpha_composite(ground, im).convert("RGB")
    return im.convert("RGB")


def filtered(lines, back):
    """The rows of a PNG, with another filter for every row."""
    out, above = b"", bytes(len(lines[0]) if lines else 0)
    rng = random.Random(len(lines) * back)
    for line in lines:
        way = rng.randrange(5)
        coded = bytearray()
        for i, v in enumerate(line):
            a, b, c = (line[i - back], above[i], above[i - back]) if i >= back else (0, above[i], 0)
            near = min((a, b, c), key=lambda n: abs(a + b - c - n))
            coded.append(v - (0, a, b, (a + b) // 2, near)[way] & 255)
        out += bytes([way]) + coded
        above = line
    return out


def chunk(name, body):
    return struct.pack(">I", len(body)) + name + body + struct.pack(">I", zlib.crc32(name + body))


def write_png(w, h, depth, kind, interlaced):
    """Any kind of PNG, with several data chunks, one of them empty."""
    channels = {0: 1, 2: 3, 3: 1, 4: 2, 6: 4}[kind]
    values = [[[(x * 7 + y * (c + 3) + (x ^ y)) * (257 if depth == 16 else 1) & (1 << depth) - 1 for c in range(channels)]
               for x in range(w)] for y in range(h)]

    def rows(picture):
        lines = []
        for row in picture:
            bits = "".join(f"{v:0{depth}b}" for pixel in row for v in pixel)
            bits += "0" * (-len(bits) % 8)
            lines.append(bytes(int(bits[i:i + 8], 2) for i in range(0, len(bits), 8)))
        return filtered(lines, max(1, channels * depth // 8))

    data = b""
    for x0, dx, y0, dy in (((0, 8, 0, 8), (4, 8, 0, 8), (0, 4, 4, 8), (2, 4, 0, 4), (0, 2, 2, 4), (1, 2, 0, 2),
                            (0, 1, 1, 2)) if interlaced else ((0, 1, 0, 1),)):
        part = [row[x0::dx] for row in values[y0::dy]]
        data += rows(part) if part and part[0] else b""
    packed = zlib.compress(data)
    third = len(packed) // 3
    return (b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, depth, kind, 0, 0, interlaced)) +
            chunk(b"tEXt", b"Title\0A test") +
            (chunk(b"PLTE", bytes(i * 37 & 255 for i in range(3 << depth))) if kind == 3 else b"") +
            chunk(b"IDAT", packed[:third]) + chunk(b"IDAT", b"") + chunk(b"IDAT", packed[third:]) + chunk(b"IEND", b""))


@unittest.skipUnless(Image, "needs Pillow")
class Compare(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.folder = tempfile.TemporaryDirectory()
        cls.root = Path(cls.folder.name)

    @classmethod
    def tearDownClass(cls):
        cls.folder.cleanup()

    def show(self, path, scaled, window=None, memory=MEMORY, work=100000):
        """The result, the size and the pixels of the window that the bridge drew."""
        left, top, w, h = window or (0, 0, *scaled)
        line = f"{memory} {work} {scaled[0]} {scaled[1]} {left} {top} 0 0 {w} {h} {path}\n"
        out = subprocess.run([BRIDGE], input=line.encode(), capture_output=True)
        self.assertEqual(out.returncode, 0, out.stderr.decode()[-3000:])
        head, _, data = out.stdout.partition(b"\n")
        result, _, pw, ph, painted, _ = map(int, head.split())
        if not painted:
            return result, (pw, ph), None
        im = Image.frombytes("RGB", (W, H), data, "raw", "BGR;16")
        return result, (pw, ph), im.crop((0, 0, w, h))

    def near(self, got, want, most, mean, what):
        """`want` is cut to RGB565 as the screen is."""
        five, six = [(v >> 3) * 255 // 31 for v in range(256)], [(v >> 2) * 255 // 63 for v in range(256)]
        want = want.point(five + six + five)
        off = ImageStat.Stat(ImageChops.difference(got, want))
        self.assertLessEqual(sum(off.mean) / 3, mean, what)
        self.assertLessEqual(max(high for _, high in off.extrema), most, what)

    def reference(self, path):
        """Without smoothed colours, which the decoder does not have either."""
        djpeg = shutil.which("djpeg")
        if not djpeg:
            return None
        out = path.with_suffix(".ppm")
        subprocess.run([djpeg, "-nosmooth", "-dct", "int", "-outfile", str(out), str(path)], check=True)
        return Image.open(out).convert("RGB")

    def test_jpeg_pixels(self):
        n = 0
        for size in ((1, 1), (7, 9), (16, 16), (17, 33), (100, 75), (239, 134)):
            for mode in ("RGB", "L"):
                for sampling in (0, 1, 2) if mode == "RGB" else (0,):
                    for progressive in (False, True):
                        for more in ({}, {"restart_marker_blocks": 3}, {"optimize": True}):
                            for quality in (30, 92):
                                path = self.root / f"{n}.jpg"
                                n += 1
                                drawing(*size, mode).save(path, quality=quality, progressive=progressive,
                                                          subsampling=sampling, **more)
                                want = self.reference(path)
                                what = (size, mode, sampling, progressive, more, quality)
                                result, shown, got = self.show(path, size)
                                self.assertEqual((result, shown), (DONE, size), what)
                                if want:
                                    self.near(got, want, 9, .6, what)

    def test_jpeg_scaled(self):
        for size in ((300, 200), (641, 480), (1200, 900), (1999, 1111), (3200, 2400)):
            for progressive in (False, True):
                for sampling in (0, 2):
                    path = self.root / "scaled.jpg"
                    drawing(*size).save(path, quality=88, progressive=progressive, subsampling=sampling)
                    want = Image.open(path).convert("RGB")
                    for scaled in {fit(*size), (fit(*size)[0] * 2, fit(*size)[1] * 2)}:
                        w, h = min(scaled[0], W), min(scaled[1], H)
                        left, top = (scaled[0] - w) // 3, (scaled[1] - h) // 2
                        what = (size, progressive, sampling, scaled)
                        result, shown, got = self.show(path, scaled, (left, top, w, h))
                        self.assertEqual((result, shown), (DONE, size), what)
                        expected = area(want, scaled).crop((left, top, left + w, top + h))
                        self.near(got, expected, 170, 2, what)

    def test_turned(self):
        for turn in range(1, 9):
            path = self.root / "turned.jpg"
            exif = Image.Exif()
            exif[0x112] = turn
            im = drawing(200, 120)
            im.save(path, quality=95, subsampling=0, exif=exif)
            ways = {2: Image.FLIP_LEFT_RIGHT, 3: Image.ROTATE_180, 4: Image.FLIP_TOP_BOTTOM, 5: Image.TRANSPOSE,
                    6: Image.ROTATE_270, 7: Image.TRANSVERSE, 8: Image.ROTATE_90}
            want = Image.open(path).convert("RGB")
            want = want.transpose(ways[turn]) if turn > 1 else want
            left, top = max(0, want.width - W), max(0, (want.height - H) // 2)
            result, shown, got = self.show(path, want.size, (left, top, min(W, want.width), min(H, want.height)))
            self.assertEqual((result, shown), (DONE, want.size), turn)
            self.near(got, want.crop((left, top, left + got.width, top + got.height)), 17, .7, turn)

    def test_png(self):
        n = 0
        for size in ((1, 1), (5, 3), (33, 17), (200, 100), (900, 700)):
            base = drawing(*size)
            alpha = drawing(*size, "L")
            rgba = base.copy()
            rgba.putalpha(alpha)
            grey_alpha = base.convert("L")
            grey_alpha.putalpha(alpha)
            deep = Image.new("I;16", size)
            deep.putdata([v * 257 for v in alpha.getdata()])
            pictures = {"rgb": base, "grey": base.convert("L"), "rgba": rgba, "la": grey_alpha, "1": base.convert("1"),
                        "p": base.quantize(200), "p4": base.quantize(16), "p2": base.quantize(4), "deep": deep}
            for name, im in pictures.items():
                for how in ({}, {"compress_level": 0}, {"compress_level": 1}, {"optimize": True}):
                    path = self.root / f"{n}.png"
                    n += 1
                    if name.startswith("p") and how == {}:
                        how = {"transparency": 1}
                    im.save(path, **how)
                    want = Image.open(path)
                    want = Image.merge("RGB", [alpha] * 3) if name == "deep" else flat(want)
                    scaled = fit(*size)
                    result, shown, got = self.show(path, scaled)
                    self.assertEqual((result, shown), (DONE, size), (size, name, how))
                    exact = scaled == size
                    self.near(got, want if exact else area(want, scaled), 8 if exact else 17,
                              .3 if exact else 1.2, (size, name, how))

    def test_png_kinds(self):
        for kind, depths in ((0, (1, 2, 4, 8, 16)), (2, (8, 16)), (3, (1, 2, 4, 8)), (4, (8, 16)), (6, (8, 16))):
            for depth in depths:
                for interlaced in (0, 1):
                    for size in ((1, 1), (3, 2), (8, 8), (61, 43)):
                        path = self.root / "kind.png"
                        path.write_bytes(write_png(*size, depth, kind, interlaced))
                        want = Image.open(path)
                        if depth == 16 and kind == 0:
                            want.load()
                            want = Image.frombytes("L", size, bytes(v >> 8 for v in want.getdata()))
                        what = (kind, depth, interlaced, size)
                        result, shown, got = self.show(path, size)
                        self.assertEqual((result, shown), (DONE, size), what)
                        self.near(got, flat(want), 9, .7, what)

    def test_jpeg_varieties(self):
        cjpeg = shutil.which("cjpeg")
        if not cjpeg:
            self.skipTest("needs cjpeg")
        scans = self.root / "scans"
        ways = {"separate scans": ["-scans", "0;\n1;\n2;\n"], "two scans": ["-scans", "0;\n1 2;\n"],
                "progressive": ["-progressive"], "one scan": ["-optimize"], "restarts": ["-restart", "2B"],
                "progressive restarts": ["-progressive", "-restart", "1"],
                "first colours whole": ["-scans", "0:0-0,0,0;\n1:0-0,0,0;\n2:0-0,0,0;\n0:1-63,0,0;\n"
                                        "1:1-63,0,0;\n2:1-63,0,0;\n"]}
        im = drawing(203, 131)
        source = self.root / "source.ppm"
        im.save(source)
        for sampling in ("1x1", "2x1", "1x2", "2x2", "4x1", "4x2", "1x4", "2x2,2x1,1x1", "1x1,2x2,2x2"):
            for name, how in ways.items():
                args = list(how)
                if "-scans" in args:
                    scans.write_text(args[1])
                    args[1] = str(scans)
                path = self.root / "variety.jpg"
                subprocess.run([cjpeg, "-quality", "85", "-sample", sampling, *args, "-outfile", str(path), str(source)],
                               check=True)
                want = self.reference(path)
                result, shown, got = self.show(path, im.size)
                self.assertEqual((result, shown), (DONE, im.size), (sampling, name))
                self.near(got, want, 9, .6, (sampling, name))

    def test_thumbnail_first(self):
        """The thumbnail of a camera shows before the picture, and nothing of it is left."""
        im = drawing(1600, 1200)
        small = io.BytesIO()
        im.resize((160, 120)).convert("L").save(small, "JPEG")
        thumb = small.getvalue()
        tiff = b"II*\0" + struct.pack("<I", 8) + struct.pack("<H", 1) + struct.pack("<HHII", 0x112, 3, 1, 3)
        tiff += struct.pack("<I", 26) + struct.pack("<H", 2) + struct.pack("<HHII", 0x201, 4, 1, 56)
        tiff += struct.pack("<HHII", 0x202, 4, 1, len(thumb)) + struct.pack("<I", 0) + thumb
        path = self.root / "camera.jpg"
        im.save(path, quality=90, exif=b"Exif\0\0" + tiff)
        result, shown, got = self.show(path, (180, 135))
        self.assertEqual((result, shown), (DONE, (1600, 1200)))
        want = area(Image.open(path).convert("RGB"), (180, 135)).transpose(Image.ROTATE_180)
        self.near(got, want, 170, 2, "thumbnail")

    def test_refused(self):
        im = drawing(64, 64)
        for name, how, wanted in (("a.webp", {}, FOREIGN), ("cmyk.jpg", {"mode": "CMYK"}, FOREIGN),
                                  ("wide.png", {"size": (12000, 4)}, LARGE)):
            mode, size = how.get("mode", "RGB"), how.get("size", im.size)
            path = self.root / name
            im.convert(mode).resize(size).save(path)
            self.assertEqual(self.show(path, (10, 10))[0], wanted, name)

    def test_gif(self):
        for size in ((1, 1), (5, 3), (33, 17), (200, 100), (900, 700)):
            for colours in (2, 9, 256):
                for interlace in (0, 1):
                    for more in ({}, {"transparency": 1}):
                        path = self.root / "a.gif"
                        im = drawing(*size).quantize(colours)
                        im.save(path, interlace=interlace, **more)
                        want = flat(Image.open(path))
                        scaled = fit(*size)
                        what = (size, colours, interlace, more)
                        result, shown, got = self.show(path, scaled)
                        self.assertEqual((result, shown), (DONE, size), what)
                        if scaled == size:
                            self.near(got, want, 8, .3, what)
                        elif not interlace:
                            self.near(got, area(want, scaled), 17, 1.2, what)
                        else:
                            self.near(got, area(want, scaled), 130, 1.5, what)

    def test_bmp(self):
        for size in ((1, 1), (5, 3), (33, 17), (200, 100), (900, 700)):
            for mode in ("RGB", "L", "1", "P", "RGBA"):
                path = self.root / "a.bmp"
                im = drawing(*size).quantize(100) if mode == "P" else drawing(*size, mode)
                im.save(path)
                want = im.convert("RGB")
                scaled = fit(*size)
                result, shown, got = self.show(path, scaled)
                self.assertEqual((result, shown), (DONE, size), (size, mode))
                exact = scaled == size
                self.near(got, want if exact else area(want, scaled), 8 if exact else 200,
                          .3 if exact else (20 if mode == "1" else 1), (size, mode))

    def test_steps_change_nothing(self):
        for name, how in (("a.jpg", {"progressive": True}), ("b.jpg", {}), ("c.png", {}), ("d.gif", {}), ("e.bmp", {})):
            path = self.root / name
            drawing(700, 500).save(path, **how)
            whole = self.show(path, fit(700, 500), work=10**8)
            pieces = self.show(path, fit(700, 500), work=1)
            self.assertEqual(whole[0], DONE)
            self.assertEqual(whole[2].tobytes(), pieces[2].tobytes(), name)


if __name__ == "__main__":
    BRIDGE = sys.argv.pop(1)
    unittest.main()
