"""Build the Sky Post LoROM, including all its planar tiles and tile maps."""
from pathlib import Path
import math
import subprocess
import tempfile

from build import HERE, ROOT, OUT, letter

PALETTE = ("171531", "fff8de", "ffdb69", "ff9745", "f64e52", "ae376a", "79418b", "503474",
           "323363", "202346", "5457a1", "9371c6", "d386bb", "ff9e9a", "ffc18b", "6ee5ed")


def canvas(w=256, h=224):
    return [bytearray(w) for _ in range(h)]


def box(img, x, y, w, h, c):
    for row in img[max(y, 0):max(0, y + h)]:
        for i in range(max(x, 0), min(x+w, len(row))):
            row[i] = c


def disc(img, x, y, radius, c):
    for dy in range(-radius, radius+1):
        half = math.isqrt(radius*radius - dy*dy)
        box(img, x-half, y+dy, 2*half+1, 1, c)


def text(img, x, y, msg, scale, c):
    for i, ch in enumerate(msg):
        if ch == " ":
            continue
        for j in range(7):
            for k in range(5):
                if letter(ch, k, j):
                    box(img, x+(6*i+k)*scale, y+j*scale, scale, scale, c)


def heading(img, y, msg, scale):
    x = (256-(len(msg)*6-1)*scale)//2
    for dx, dy in [(0, 5), (2, 4), (0, -2), (-2, 0), (2, 0), (-2, 3)]:
        text(img, x+dx, y+dy, msg, scale, 9)
    text(img, x, y+2, msg, scale, 4)
    text(img, x, y, msg, scale, 1)
    for row in img[y+scale*4:y+scale*7]:
        for xx, c in enumerate(row):
            if c == 1:
                row[xx] = 2


def landscape():
    img = canvas()
    for y, col in [(0, 8), (24, 10), (52, 11), (84, 12), (108, 13), (132, 14), (150, 2)]:
        box(img, 0, y, 256, 224-y, col)
    for i in range(48):
        x, y = (i*37+13) % 256, (i*i*11+23) % 87
        box(img, x, y, 2, 2, 1)
        if i % 6 == 0:
            box(img, x-2, y, 6, 1, 1)
            box(img, x, y-2, 1, 6, 1)
    disc(img, 178, 126, 35, 2)
    disc(img, 178, 126, 31, 1)
    for i in range(5):
        box(img, 145, 123+6*i, 65, 1+i//2, 2)
    for x, y in [(37, 83), (70, 114), (231, 66), (8, 118), (118, 94), (252, 127)]:
        for dx, r in [(-18, 8), (-7, 13), (6, 10), (16, 5)]:
            disc(img, x+dx, y, r, 14)
        box(img, x-31, y, 62, 6, 13)
        box(img, x-37, y+6, 70, 3, 14)
    for n, (y, c, peak) in enumerate([(146, 6, 36), (166, 7, 26), (184, 8, 12)]):
        for x in range(256):
            f = abs(((x+18*n) % 77)-38)
            top = y+f*peak//38 + ((x*13//9) % 4)//2
            box(img, x, top, 1, 224-top, c)
            if f < 14 and n == 0:
                box(img, x, top, 1, 8-f//2, 12)
    box(img, 0, 172, 256, 52, 10)
    for i in range(36):
        box(img, (i*43) % 256, 172+(i*7) % 49, 18, 2, 11)
        box(img, 145+(i*21) % 58, 172+(i*5) % 52, 12+i%14, 2, 14)
    for x in range(-6, 270, 11):
        h = (x*23 % 21) + 18 + abs(x-140)//6
        if 62 < x < 207:
            h //= 3
        for y in range(h):
            half = (y % 12)//3+y//14
            box(img, x-half, 224-h+y, half*2+1, 1, 9)
    return img


def overlay(phase):
    img = canvas()
    box(img, 0, 0, 256, 27, 9)
    box(img, 0, 27, 256, 1, 11)
    text(img, 45, 16, "MAIL", 1, 1)
    text(img, 173, 16, "BEST", 1, 1)
    disc(img, 118, 19, 4, 4)
    if phase == 0:
        heading(img, 48, "SKY POST", 4)
    if phase == 2:
        heading(img, 63, "GROUNDED", 4)
    if phase != 1:
        box(img, 72, 152, 112, 23, 9)
        box(img, 72, 175, 112, 2, 4)
        text(img, 81, 157, "PRESS  B" if not phase else "B  RETRY", 2, 1)
    return img


def objects():
    img = canvas(128, 16)
    # Plane fuselage, propeller, cockpit and wings.
    box(img, 2, 2, 5, 10, 9)
    box(img, 3, 3, 3, 6, 4)
    box(img, 15, 2, 8, 8, 9)
    box(img, 16, 3, 5, 5, 15)
    box(img, 17, 3, 2, 2, 1)
    box(img, 4, 6, 24, 7, 9)
    box(img, 6, 7, 21, 4, 3)
    box(img, 6, 7, 20, 2, 2)
    box(img, 22, 7, 4, 5, 4)
    box(img, 28, 2, 2, 13, 1)
    box(img, 27, 7, 4, 3, 9)
    for y in range(6):
        box(img, 11-y, 9+y, 9, 2, 9)
        box(img, 12-y, 9+y, 7, 1, 4 if y > 1 else 1)
    # Airmail.
    box(img, 32, 2, 16, 12, 9)
    box(img, 33, 3, 14, 10, 1)
    for i in range(7):
        box(img, 33+i, 4+i//2, 1, 2, 4)
        box(img, 46-i, 4+i//2, 1, 2, 4)
    # Thundercloud.
    disc(img, 56, 6, 6, 9)
    disc(img, 52, 7, 4, 9)
    disc(img, 60, 7, 3, 9)
    box(img, 50, 7, 12, 4, 9)
    box(img, 53, 3, 6, 2, 7)
    for i in range(8):
        box(img, 56-i//2+(3 if i>3 else 0), 8+i, 3, 1, 2)
    return img


def tile(img, x, y):
    data = bytearray(32)
    for row in range(8):
        for col in range(8):
            c = img[y+row][x+col] if y+row < len(img) else 0
            for b in range(4):
                data[(b//2)*16+row*2+b%2] |= ((c >> b) & 1) << (7-col)
    return bytes(data)


def generate(folder):
    tiles = {bytes(32): 0}
    for digit in range(10):
        img = canvas(8, 8)
        text(img, 0, 0, str(digit), 1, 2)
        tiles[tile(img, 0, 0)] = digit + 1
    maps = bytearray()
    for img in [overlay(i) for i in range(3)] + [landscape()]:
        for y in range(0, 256, 8):
            for x in range(0, 256, 8):
                idx = tiles.setdefault(tile(img, x, y), len(tiles))
                maps.extend(idx.to_bytes(2, "little"))
    (folder/"maps").write_bytes(maps)
    (folder/"tiles").write_bytes(b"".join(tiles))
    art = objects()
    (folder/"objects").write_bytes(b"".join(tile(art, x, y) for y in [0, 8] for x in range(0, 128, 8)))
    colours = bytearray()
    for rgb in PALETTE:
        r, g, b = bytes.fromhex(rgb)
        colours.extend(((r>>3) | ((g>>3)<<5) | ((b>>3)<<10)).to_bytes(2, "little"))
    (folder/"palette").write_bytes(colours.ljust(256, b"\0")*2)
    print(len(tiles), "tiles")


def build():
    with tempfile.TemporaryDirectory() as work:
        generate(Path(work))
        subprocess.run(["ca65", "-o", "sky.o", HERE/"sky.s"], cwd=work, check=True)
        subprocess.run(["ld65", "-C", HERE/"sky.cfg", "-o", "sky.sfc", "sky.o"], cwd=work, check=True)
        rom = bytearray((Path(work)/"sky.sfc").read_bytes())
    assert len(rom) == 32768
    checksum = sum(rom) & 65535
    rom[0x7fdc:0x7fe0] = (65535-checksum).to_bytes(2, "little") + checksum.to_bytes(2, "little")
    OUT.mkdir(parents=True, exist_ok=True)
    (OUT/"Sky Post.sfc").write_bytes(rom)
    lines = ["/* Generated by games/sky.py. */", "static const uint8_t sky_rom[32768] = {"]
    for i in range(0, len(rom), 16):
        if any(rom[i:i+16]):
            lines.append(f"    [{i}] = " + ", ".join(f"0x{v:02x}" for v in rom[i:i+16]) + ",")
    (ROOT/"apps/snes/sky.h").write_text("\n".join(lines + ["};", ""]))


if __name__ == "__main__":
    build()
