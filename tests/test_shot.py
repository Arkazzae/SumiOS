"""The PNG files of screenshots, read again with zlib alone. -v takes all of the screens and prints the sizes."""
import os
import random
import struct
import subprocess
import sys
import unittest
import zlib
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
TOOL = ROOT / os.environ.get("BUILD", "build/host") / "shot_png"
W, H = 240, 135


def chunks(data):
    assert data[:8] == b"\x89PNG\r\n\x1a\n"
    at = 8
    while at < len(data):
        size, name = struct.unpack_from(">I4s", data, at)
        body = data[at + 8:at + 8 + size]
        assert len(body) == size and struct.unpack_from(">I", data, at + 8 + size)[0] == zlib.crc32(name + body), name
        yield name, body
        at += 12 + size


def read(data):
    """Width, height and the pixels as (r, g, b). Takes the filters None and Up."""
    parts = list(chunks(data))
    names = [name for name, _ in parts]
    assert names[0] == b"IHDR" and names[-1] == b"IEND" and set(names[1:-1]) == {b"IDAT"}, names
    w, h, depth, kind, *rest = struct.unpack(">IIBBBBB", parts[0][1])
    assert (depth, kind, rest) == (8, 2, [0, 0, 0])
    stream = zlib.decompressobj()
    raw = stream.decompress(b"".join(body for name, body in parts if name == b"IDAT"))
    assert stream.eof and not stream.unused_data and len(raw) == h * (3 * w + 1)
    above, out = bytes(3 * w), []
    for y in range(h):
        row = raw[y * (3 * w + 1):(y + 1) * (3 * w + 1)]
        assert row[0] in (0, 2)
        above = bytes((a + b) & 255 for a, b in zip(row[1:], above)) if row[0] else row[1:]
        out += zip(above[::3], above[1::3], above[2::3])
    return w, h, out


def wide(pixel):
    r, g, b = pixel >> 11, pixel >> 5 & 63, pixel & 31
    return r << 3 | r >> 2, g << 2 | g >> 4, b << 3 | b >> 2


def narrow(rgb):
    r, g, b = rgb
    return r >> 3 << 11 | g >> 2 << 5 | b >> 3


class Shot(unittest.TestCase):
    def encode(self, pixels, w=W, h=H, *more):
        data = struct.pack(f"={len(pixels)}H", *pixels)
        return subprocess.run([TOOL, str(w), str(h), *map(str, more)], input=data, capture_output=True)

    def check(self, name, pixels, w=W, h=H, most=None):
        got = self.encode(pixels, w, h)
        self.assertEqual(got.returncode, 0, name)
        # Not assertEqual, whose list of what differs takes minutes.
        self.assertTrue(read(got.stdout) == (w, h, [wide(p) for p in pixels]), name)
        if most:
            self.assertLess(len(got.stdout), most, name)
        if "-v" in sys.argv:
            print(f"  {name}: {len(got.stdout)} bytes", file=sys.stderr)
        return got.stdout

    def test_made_up(self):
        noise = random.Random(1)
        self.check("black", [0] * W * H, most=2000)
        self.check("white", [0xFFFF] * W * H, most=2000)
        self.check("noise", [noise.randrange(65536) for _ in range(W * H)], most=112000)
        self.check("across", [x * 31 // W << 11 | x * 63 // W << 5 for _ in range(H) for x in range(W)], most=4000)
        self.check("down", [y * 63 // H << 5 | y * 31 // H for y in range(H) for _ in range(W)], most=5000)
        self.check("slanted", [(x + y) * 7 & 0xFFFF for y in range(H) for x in range(W)])
        self.check("stripes", [0xF81F if x & 1 else 0x07E0 for _ in range(H) for x in range(W)])

    def test_every_colour(self):
        self.check("every colour", list(range(65536)) + [0] * 224, 240, 274)

    def test_runs(self):
        """Repeats of every length around what a match can hold, and other widths."""
        noise = random.Random(2)
        for w in (1, 2, 3, 7, 86, 87, 239):
            for h in (1, 2, 40):
                self.check(f"{w} x {h}", [noise.choice((0, 0, 0, 0xFFFF)) for _ in range(w * h)], w, h)
        pixels = []
        while len(pixels) < W * H:
            pixels += [noise.randrange(65536)] * noise.randrange(1, 180)
        self.check("runs", pixels[:W * H])

    def test_last_piece(self):
        """The bytes left for the last piece, down to a single one."""
        noise = random.Random(3)
        pixels = [noise.randrange(65536) for _ in range(239)]
        for h, last in ((119, 1), (239, 500)):
            data = self.check(f"1 x {h}", pixels[:h], 1, h)
            self.assertEqual([len(body) for name, body in chunks(data) if name == b"IDAT"][-1], last)

    def test_screens(self):
        """Real screens: the approved pictures of the system and the apps."""
        sizes = []
        for path in sorted((ROOT / "tests/screens").glob("*.png"))[::1 if "-v" in sys.argv else 9]:
            w, h, rgb = read(path.read_bytes())
            if (w, h) == (W, H):
                sizes.append((len(self.check(path.stem, [narrow(p) for p in rgb])), path.stem))
        self.assertGreater(len(sizes), 30)
        sizes.sort()
        if "-v" in sys.argv:
            print("smallest, middle and largest", sizes[0], sizes[len(sizes) // 2], sizes[-1], file=sys.stderr)

    def test_failures(self):
        """A write that fails ends it, whichever one it is."""
        whole = self.encode([0] * W * H).stdout
        writes = 1 + len(list(chunks(whole)))
        for n in range(writes):
            got = self.encode([0] * W * H, W, H, n)
            self.assertEqual(got.returncode, 3, n)
            self.assertTrue(whole.startswith(got.stdout) and len(got.stdout) < len(whole))
        self.assertEqual(self.encode([0] * W * H, W, H, writes).stdout, whole)

    def test_sizes(self):
        for w, h in ((0, 1), (241, 1), (1, 0)):
            self.assertEqual(self.encode([], w, h).returncode, 4)


if __name__ == "__main__":
    unittest.main()
