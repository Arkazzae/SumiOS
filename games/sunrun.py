"""Assemble Sun Run with Clang's ARM backend. No linker or external art needed."""
import random
import struct
import subprocess
import tempfile
from pathlib import Path
from build import HERE, ROOT, OUT, letter, header

PALETTE = "12102c 231747 473079 81529c e16f82 ff9561 ffc361 fff493 fffff4 812858 ff4052 388bc9 42e9e9 b4ffff 543076 110e24"
SHIP = (
    "0000000000000000", "00000ff000000000", "00000faf00000000", "00000faaf0000000",
    "0000ff88ffff0000", "000f88888ddbf000", "060faa888dccbf00", "676faaa8888888ff",
    "676f999a888888bf", "060f9bbbbbfffff0", "0000ff9aaf000000", "00000f9af0000000",
    "00000faf00000000", "00000ff000000000", "0000000000000000", "0000000000000000",
)
GEM = (
    "00000000f0000000", "0000000f8f000000", "000000f88df00000", "00000f88ddcf0000",
    "0000f88ddccbf000", "000f88ddcccbbf00", "00f88ddccccbbbf0", "0f88ddcccccbbbbf",
    "00fddccccbbbbbf0", "000fdcccbbbbbf00", "0000fccbbbbbf000", "00000fcbbbbf0000",
    "000000fbbbf00000", "0000000fbf000000", "00000000f0000000", "0000000000000000",
)


def label(img, text, y, scale, color, start=None):
    if start is None:
        start = (240 - (6*len(text)-1)*scale)//2
    for i, ch in enumerate(text):
        if ch == " ":
            continue
        for v in range(7*scale):
            for u in range(5*scale):
                if letter(ch, u//scale, v//scale):
                    img[y+v][start+6*i*scale+u] = color


def sky():
    rng = random.Random(127)
    img = [[min(6, 1 + y//18)] * 240 for y in range(160)]
    for _ in range(100):
        x, y = rng.randrange(240), rng.randrange(80)
        img[y][x] = rng.choice([8, 13, 3])
    for y in range(36, 160):
        for x in range(240):
            if (x-165)**2 + (y-89)**2 < 33**2 and (y < 83 or y%5 != 3):
                img[y][x] = 8 if y < 71 else 7
            if y > 115 - abs((x+44)%88-44)*.63:
                img[y][x] = 3
            if y > 122 - abs((x+3)%76-38)*.7:
                img[y][x] = 2
            if y > 115:
                img[y][x] = 14 if y < 137 else 1
            if 116 <= y < 146 and abs(x-165) < rng.randrange(7, 26) and y%4 < 2:
                img[y][x] = 5 if y < 130 else 4
            if y > 156 - abs(x-135)*.26:
                img[y][x] = 15
    for x in list(range(3, 83, 6)) + list(range(184, 238, 6)):
        bottom = int(157-abs(x-135)*.26)
        height = rng.randrange(8, 28)
        for k in range(height):
            w = min(3, k//4)
            img[bottom-height+k][x-w:x+w+1] = [15]*(2*w+1)
    return img


def screen(index):
    image = sky()
    if index == 1:
        label(image, "GEMS     - 9", 9, 1, 13, 9)
        return image
    title = ["SUN RUN", "", "MISSED", "PERFECT"][index]
    for y, color in [(28, 15), (25, 9), (23, 8)]:
        label(image, title, y, 4, color)
    for y in range(126, 145):
        image[y][74:166] = [15]*92
    label(image, "PRESS START", 132, 1, 7)
    return image


def tile(img, x, y):
    return bytes(row[u] | (row[u+1] << 4) for row in img[y:y+8] for u in range(x, x+8, 2))


def graphics(work):
    colors = bytearray()
    for c in PALETTE.split():
        r, g, b = bytes.fromhex(c)
        colors += struct.pack("<H", (r>>3) | (g>>3)<<5 | (b>>3)<<10)
    tiles, maps = {}, bytearray(8192)
    for i in range(4):
        img = screen(i)
        for y in range(20):
            for x in range(30):
                idx = tiles.setdefault(tile(img, x*8, y*8), len(tiles))
                struct.pack_into("<H", maps, i*2048+y*64+x*2, idx)
    assert len(tiles) <= 1024
    objects = bytearray()
    for obj in (SHIP, GEM):
        img = [[int(c, 16) for c in row] for row in obj]
        for y in (0, 8):
            for x in (0, 8):
                objects += tile(img, x, y)
    for i in range(10):
        img = [[0]*8 for _ in range(8)]
        label(img, str(i), 0, 1, 8, 0)
        objects += tile(img, 0, 0)
    for name, data in [("colors", colors), ("maps", maps),
                       ("tiles", b"".join(tiles)), ("objects", objects)]:
        (work/(name+".bin")).write_bytes(data)


def assemble(work):
    subprocess.run(["clang", "-target", "arm-none-eabi", "-mcpu=arm7tdmi",
                    "-c", str(HERE/"sunrun.s"), "-o", "sun.o"], cwd=work, check=True)
    obj = (work/"sun.o").read_bytes()
    # Self-contained ELF32 .text. Reject unresolved relocations.
    off, = struct.unpack_from("<I", obj, 32)
    step, count, strings = struct.unpack_from("<HHH", obj, 46)
    sections = [struct.unpack_from("<10I", obj, off+i*step) for i in range(count)]
    names = sections[strings][4]
    assert not any(s[1] in (4, 9) and s[5] for s in sections)
    text = next(s for s in sections if obj.startswith(b".text\0", names+s[0]))
    rom = bytearray(obj[text[4]:text[4]+text[5]])
    rom[0xbd] = (-sum(rom[0xa0:0xbd])-0x19) & 255
    return rom


if __name__ == "__main__":
    with tempfile.TemporaryDirectory() as temp:
        graphics(Path(temp))
        data = assemble(Path(temp))
    OUT.mkdir(parents=True, exist_ok=True)
    (OUT/"Sun Run.gba").write_bytes(data)
    header(ROOT/"apps/gba/builtin.h", "sun", data, "games/sunrun.py")
    print("Sun Run.gba", len(data), "bytes")
