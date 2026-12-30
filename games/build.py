"""Build the two original cartridges and the C arrays bundled with their emulators.

Needs ca65 and ld65 (cc65) and rgbasm and rgblink (RGBDS) only when changing
the games. The firmware and the simulator use the checked-in headers.
"""
from pathlib import Path
import subprocess
import tempfile

HERE = Path(__file__).resolve().parent
ROOT = HERE.parent
OUT = ROOT / "build" / "games"

# Five columns, seven rows. The low bit in each byte is the top pixel.
FONT = {
    '0': '3e5149453e', '1': '00427f4000', '2': '624951514e', '3': '2241494936',
    '4': '1814127f10', '5': '2745454539', '6': '3e49494932', '7': '0101710907',
    '8': '3649494936', '9': '264949493e', 'A': '7e0909097e', 'B': '7f49494936',
    'C': '3e41414122', 'D': '7f4141221c', 'E': '7f49494941', 'F': '7f09090901',
    'G': '3e4141497a', 'H': '7f0808087f', 'I': '00417f4100', 'J': '204040403f',
    'K': '7f08142241', 'L': '7f40404040', 'M': '7f020c027f', 'N': '7f0408107f',
    'O': '3e4141413e', 'P': '7f09090906', 'Q': '3e4151215e', 'R': '7f09192946',
    'S': '2649494932', 'T': '01017f0101', 'U': '3f4040403f', 'V': '1f2040201f',
    'W': '7f2018207f', 'X': '6314081463', 'Y': '0304780403', 'Z': '6151494543',
    '+': '08083e0808', '-': '0808080808', ':': '0036360000', '.': '0060600000',
}


def letter(ch, x, y):
    return 0 <= x < 5 and 0 <= y < 7 and (bytes.fromhex(FONT[ch])[x] >> y) & 1


def tile(fn, gb=False):
    planes = [[sum(((fn(x, y) >> i) & 1) << (7 - x) for x in range(8)) for y in range(8)]
              for i in (0, 1)]
    if gb:
        return bytes(b for row in zip(*planes) for b in row)
    return bytes(planes[0] + planes[1])


class Tiles:
    def __init__(self, gb):
        self.gb = gb
        self.tiles = [bytes(16)] * (256 if gb else 512)
        self.next = 91
        self.index = {bytes(16): 0}
        for ch in FONT:
            def glyph(x, y):
                if letter(ch, x - 1, y):
                    return 3
                # A second, slightly dimmer pixel keeps the NES type legible at 180x135.
                return 2 if not gb and letter(ch, x - 2, y) else 0
            self.tiles[ord(ch)] = tile(glyph, gb)

    def put(self, i, fn):
        self.tiles[i] = tile(fn, self.gb)

    def add(self, fn):
        b = tile(fn, self.gb)
        if b not in self.index:
            if self.next >= 256:
                raise ValueError("background tile budget exceeded")
            self.index[b] = self.next
            self.tiles[self.next] = b
            self.next += 1
        return self.index[b]

    def sprite(self, start, rows):
        for j in range(len(rows) // 8):
            for i in range(len(rows[0]) // 8):
                self.put(start, lambda x, y: int(rows[8 * j + y][8 * i + x]))
                start += 1

    def logo(self, screen, word, row, scale):
        # A slanted, two-tone wordmark with a two-pixel shadow.
        width = (len(word) * 6 - 1) * scale
        cols = (width + 13) // 8
        left = (screen.width - cols) // 2

        def ink(x, y):
            if not 0 <= y < scale * 7:
                return False
            x -= (scale * 7 - y) // 5
            k, u = divmod(x // scale, 6)
            return 0 <= k < len(word) and letter(word[k], u, y // scale)

        def colour(x, y):
            if ink(x, y) or ink(x - 1, y):
                return 3 if y < 4 * scale else 2
            return int(ink(x - 1, y - 2) or ink(x - 2, y - 2))

        for v in range((7 * scale + 9) // 8):
            for u in range(cols):
                screen.set(left + u, row + v, self.add(lambda x, y: colour(u * 8 + x, v * 8 + y)))


class Screen:
    def __init__(self, gb):
        self.width = 20 if gb else 32
        self.cells = bytearray(32 * 32)

    def set(self, x, y, value):
        self.cells[y * 32 + x] = value

    def text(self, row, text, col=None):
        if col is None:
            col = (self.width - len(text)) // 2
        for i, ch in enumerate(text):
            self.set(col + i, row, ord(ch))


def sky(t, gb):
    s = Screen(gb)
    height = 18 if gb else 30
    for i in range(1, 4):
        t.put(i, lambda x, y: max(0, i - abs(x - 3) - abs(y - 3)))
    for k in range(s.width * 4):
        x, y = (k * 17 + k // 3) % s.width, (k * 7 + k * k // 5) % (height - 5) + 2
        s.set(x, y, 3 if k % 9 == 0 else 1 + k % 2)
    return s


def orbit(t):
    title, field, over = (sky(t, False) for _ in range(3))
    # Rows 0-23 of the second pattern table are reserved for the moving objects.
    t.sprite(256, [
        "000000000022200000000000", "000000000022220000000000",
        "000000000022322000000000", "000000000022332200000000",
        "000000000022333222000000", "000011112233333111220000",
        "001122213333331133112200", "112233213333331133333322",
        "112233212222222222222222", "001122211111111111112200",
        "000011112222222222220000", "000000000022333222000000",
        "000000000022332200000000", "000000000022322000000000",
        "000000000022220000000000", "000000000022200000000000",
    ])
    t.sprite(262, [
        "0000011111100000", "0001122222211000", "0012233332222100", "0122332221112210",
        "0123322211122210", "1223222211222221", "1232222222222221", "1222222222222221",
        "1222211122222221", "1222111122222211", "1122111222211110", "0122222222111210",
        "0112222222111100", "0011122222211000", "0000111111100000", "0000000000000000",
    ])
    t.sprite(266, [
        "00022000", "00233200", "01233210", "12333321", "12333321", "01233210", "00233200", "00022000",
    ])
    t.put(4, lambda x, y: 2 if 0 < x < 7 and 0 < y < 7 else 1)
    t.put(5, lambda x, y: 1 if y in (1, 6) else 0)
    t.sprite(6, ["00000000", "03300330", "33333333", "33333333", "03333330", "00333300", "00033000", "00000000"])
    # The ringed planet is made of background tiles, so it costs no sprites.
    for j in range(8):
        for i in range(10):
            def planet(x, y):
                u, v = i * 8 + x - 40, j * 8 + y - 32
                r = u * u + v * v
                a, b = 8 * u + 3 * v, 8 * v - 3 * u
                q = a * a + 12 * b * b
                if 68000 < q < 103000 and (b > 0 or r >= 23 ** 2):
                    return 2 if q < 90000 else 3
                if r > 23 ** 2:
                    return int(r < 24 ** 2)
                if (v - u // 3 + 50) % 12 < 3 or u + v > 18:
                    return 1
                return 3 if u + v < -15 else 2
            field.set(i + 19, j + 4, t.add(planet))
    t.logo(title, "ORBIT", 4, 5)
    t.logo(title, "RUSH", 10, 5)
    title.cells[976:984] = bytes([0x50] * 8)
    title.cells[984:992] = bytes([0x05] * 8)
    title.text(2, "S U M I   A R C A D E")
    title.text(18, "START TO FLY")
    title.text(21, "D-PAD MOVE   HOLD A SHIELD")
    title.text(24, "GOLD +5 AND RECHARGE")
    title.text(26, "BREAK ROCKS +1")
    field.text(2, "SCORE 0000", 2)
    field.text(2, "SHIELD", 14)
    over.text(6, "O R B I T   R U S H")
    over.text(10, "FLIGHT OVER")
    over.text(14, "SCORE 0000")
    over.text(16, "BEST  0000")
    over.text(22, "START TO RETRY")
    return title, field, over


def flux(t):
    title, field, over = (sky(t, True) for _ in range(3))
    t.logo(title, "FLUX", 2, 4)
    t.logo(title, "FLIP", 6, 4)
    title.text(1, "S U M I   G B")
    title.text(11, "PRESS START")
    title.text(13, "A FLIPS GRAVITY")
    title.text(15, "AVOID THE SPIKES")
    t.sprite(4, [
        "0003333333333000", "0031111111111300", "0311111111111130", "3111111111111113",
        "3111113333333333", "3111133322332233", "3111133322332233", "3111133333333333",
        "3111113333333333", "3111111111111113", "3111111111111113", "3221111111111123",
        "0322222222222230", "0033333333333300", "0003300000033000", "0003300000033000",
    ])
    for j in range(2):
        for i in range(2):
            def spike(x, y):
                d = 2 * abs(i * 8 + x - 7) - (j * 8 + y)
                if d > 0:
                    return 0
                return 3 if d > -3 or j * 8 + y > 13 else (2 if i else 1)
            t.put(8 + i + 2 * j, spike)
    t.sprite(12, ["00033000", "00311300", "03111130", "31122113", "31122113", "03111130", "00311300", "00033000"])
    t.sprite(13, ["00000000", "00000000", "00111111", "01122222", "00111111", "00000000", "00000000", "00000000"])
    for i in range(2):
        t.put(14 + i, lambda x, y: 3 if (7 - y if i else y) < 3 else 1 + ((x + y) // 4 % 2))
    for i in range(6):
        def city(x, y):
            if y < (i * 3 + x // 5) % 5:
                return 0
            return 1 if y % 3 and x % 4 < 2 else 2
        t.put(16 + i, city)
    for x in range(20):
        field.set(x, 3, 15)
        field.set(x, 15, 14)
        field.set(x, 16, 16 + (x * 7 + x // 4) % 6)
        field.set(x, 17, 16 + (x * 5 + 2) % 6)
    field.text(1, "RUN 000   BEST 000")
    over.text(3, "F L U X   F L I P")
    over.text(6, "SIGNAL LOST")
    over.text(9, "RUN 000")
    over.text(11, "BEST 000")
    over.text(14, "START TO RETRY")
    return title, field, over


def header(path, name, data, source='games/build.py'):
    # Sparse offsets keep the padding of the two cartridges out of source diffs.
    lines = [f"/* Generated by {source}. */",
             f"static const uint8_t {name}_rom[{len(data)}] = {{"]
    for i in range(0, len(data), 16):
        block = data[i:i+16]
        if any(block):
            lines.append(f"    [{i}] = " + ", ".join(f"0x{v:02x}" for v in block) + ",")
    path.write_text("\n".join(lines + ["};", ""]))


def build(gb):
    name, folder = ("flux", "gameboy") if gb else ("orbit", "nes")
    tiles = Tiles(gb)
    maps = flux(tiles) if gb else orbit(tiles)
    with tempfile.TemporaryDirectory() as work:
        def run(*args):
            subprocess.run(args, cwd=work, check=True)
        for screen, kind in zip(maps, ("title", "field", "over")):
            (Path(work) / kind).write_bytes(screen.cells)
        (Path(work) / "tiles").write_bytes(b"".join(tiles.tiles))
        if gb:
            run("rgbasm", "-o", "flux.o", HERE / "flux.asm")
            run("rgblink", "-p", "0", "-o", "flux.gb", "flux.o")
            rom = bytearray((Path(work) / "flux.gb").read_bytes()).ljust(32768, b"\0")
            assert len(rom) == 32768
            rom[0x14d] = (-sum(rom[0x134:0x14d]) - 25) & 255
            rom[0x14e:0x150] = (sum(rom) & 65535).to_bytes(2, "big")
            out = OUT / "Flux Flip.gb"
        else:
            run("ca65", "-o", "orbit.o", HERE / "orbit.s")
            run("ld65", "-C", HERE / "orbit.cfg", "-o", "orbit.nes", "orbit.o")
            rom = (Path(work) / "orbit.nes").read_bytes()
            assert len(rom) == 24592
            out = OUT / "Orbit Rush.nes"
        header(ROOT / "apps" / folder / (name + ".h"), name, rom)
        out.write_bytes(rom)
        print(out.name, len(rom), "bytes,", tiles.next, "background tiles")


if __name__ == "__main__":
    OUT.mkdir(parents=True, exist_ok=True)
    build(False)
    build(True)
