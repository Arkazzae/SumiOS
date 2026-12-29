"""Build Star Tide (.sms and .gg) and Firefly (.pce). Only Firefly needs cc65."""
from pathlib import Path
import math
import random
import subprocess
import tempfile

from build import HERE, OUT, ROOT, letter

SEA = "000055 0000aa 0055aa 0055ff 00aaff 00ffff 55ffff ffffff ffff55 ffaa00 ff5555 aa0055 000000 5555aa 55aaff ffaaff"
WOODS = "130e32 291948 492957 913d58 f4764c ffab56 ffd47a ffffe2 f5ff71 cde73e 8de83c 24ac71 121329 145074 248e9b 8be2bc"
STAR = ["00080000","00080000","00898000","88978988","0988890","00898000","08000800","00000000"]
BOAT = ["00070000","00775000","00775500","07775500","07775550","00090000","baaaaaab","0bbbbbb0"]
FROG = ["00000000","0aa00aa0","a77aa77a","a7caa7ca","aaaaaaaa","abccccba","0a8888a0","bb0000bb"]


def word(value):
    return value.to_bytes(2, "little")


def sprite(rows):
    return [[int(c, 16) for c in row.ljust(8, "0")] for row in rows]


def scene(pce, gear):
    h = 224 if pce else 192
    image = [[0] * 256 for _ in range(h)]
    rng = random.Random(30)
    bottom = 168 if gear else h
    horizon = bottom - (64 if gear else 80)
    for y, row in enumerate(image):
        row[:] = [max(0, min(5, (y - horizon + 75) // 15))] * 256
    for _ in range(60):
        x, y = rng.randrange(256), rng.randrange(horizon - 45)
        image[y][x] = rng.choice([7, 14, 15])
    # Sunset, distant ridges and a curving shoreline.
    for y in range(horizon - 56, h):
        for x in range(256):
            c = image[y][x]
            if (x - 164)**2 + (y - horizon + 11)**2 < 21**2 and y % 5 != 3:
                c = 7 if y < horizon - 11 else 8
            if y > horizon - abs((x + 25) % 80 - 40) * .63:
                c = 13
            if y > horizon + 7 - abs((x + 8) % 64 - 32) * .52:
                c = 1
            if y >= horizon + 7:
                c = 14 if y < horizon + 13 else 13 if y < horizon + 22 else 1
                if x % 32 in range((y * 9) % 24, (y * 9) % 24 + 7) and y % 4 == 1:
                    c = 15 if pce else 5
            if y > bottom - 25 + int(2 * math.sin(x * math.pi / 16)):
                c = 12 if pce else 3
            if y >= bottom - 17:
                c = 0
            image[y][x] = c
    if pce:
        for x, y in ((18, 115), (212, 139), (242, 100), (41, 154), (66, 161)):
            for yy in range(y, bottom - 22):
                dx = max(1, (yy - y) // 6 + ((yy - y) % 14) // 2)
                for xx in range(max(0, x-dx), min(256, x+dx+1)):
                    image[yy][xx] = 12 if xx < x + dx - 2 else 13
    def title(text, x, y, scale, ink):
        for k, ch in enumerate(text):
            if ch == " ":
                continue
            for j in range(7*scale):
                for i in range(5*scale):
                    if letter(ch, i//scale, j//scale):
                        image[y+j+scale][x+k*6*scale+i] = 12
                        image[y+j][x+k*6*scale+i] = ink
    heading = "FIREFLY" if pce else "STAR TIDE"
    title(heading, 128 - len(heading)*6, 32 if gear else 12, 2, 7)
    title("CATCH THE STARS", 84, bottom-12, 1, 8)
    return image


def tile(pixels, pce):
    def plane(y, b):
        return sum(((c >> b) & 1) << (7-x) for x, c in enumerate(pixels[y]))
    if pce:
        return bytes(plane(y, b) for pair in (0, 2) for y in range(8) for b in (pair, pair+1))
    return bytes(plane(y, b) for y in range(8) for b in range(4))


def graphics(pce=False, gear=False):
    image = scene(pce, gear)
    tiles = []
    for ch in "0123456789":
        tiles.append(tile([[8 if letter(ch, x-1, y) else 0 for x in range(8)] for y in range(8)], pce))
    if not pce:
        tiles.extend([tile(sprite(rows), False) for rows in (BOAT, STAR)])
    cells = bytearray()
    for y in range(0, len(image), 8):
        for x in range(0, 256, 8):
            pattern = tile([row[x:x+8] for row in image[y:y+8]], pce)
            if pattern not in tiles:
                tiles.append(pattern)
            cells.extend(word(tiles.index(pattern) + (64 if pce else 0)))
    palette = bytearray()
    for col in (WOODS if pce else SEA).split():
        r, g, b = bytes.fromhex(col)
        if pce:
            palette.extend(word((g >> 5) * 64 + (r >> 5) * 8 + (b >> 5)))
        elif gear:
            palette.extend(word((b >> 4) * 256 + (g >> 4) * 16 + (r >> 4)))
        else:
            palette.append((b >> 6) * 16 + (g >> 6) * 4 + (r >> 6))
    print(len(tiles), "tiles")
    return bytes(palette), b"".join(tiles), bytes(cells)


def tide(gear):
    """Emit the short Z80 program directly, with labelled absolute jumps."""
    pal, tiles, cells = graphics(gear=gear)
    rom = bytearray(32768)
    code = bytearray([0xf3, 0x31, 0xf0, 0xdf, 0xc3, 0x70, 0])
    code.extend(bytes(0x66 - len(code)) + b"\xed\x45" + bytes(8))  # Pause NMI
    labels, refs = {}, []
    left, right, top, floor = (48, 192, 52, 128) if gear else (0, 240, 32, 152)
    score_addr = 0x3800 + (4 if gear else 2)*64 + (24 if gear else 29)*2

    def emit(*values):
        code.extend(values)

    def label(name):
        labels[name] = len(code)

    def jump(name, op=0xc3):
        emit(op)
        refs.append((len(code), name))
        emit(0, 0)

    def port(v, p=0xbf):
        emit(0x3e, v, 0xd3, p)

    def vdp(lo, hi):
        port(lo)
        port(hi)

    def address(addr):
        vdp(addr & 255, 0x40 | (addr >> 8))

    def store(i):
        emit(0x32, i, 0xc0)

    def load(i):
        emit(0x3a, i, 0xc0)

    def upload(start, data):
        rom[start:start+len(data)] = data
        emit(0x21, *word(start), 0x0e, 0xbe)  # HL, C
        for k in range(0, len(data), 256):
            emit(0x06, min(256, len(data)-k) & 255, 0xed, 0xb3)  # OTIR

    for reg, val in enumerate([4, 1, 0xff, 0xff, 0xff, 0x7e, 0, 0, 0, 0, 255]):
        vdp(val, 128+reg)
    vdp(0, 0xc0)
    upload(0x400, pal * 2)
    assert len(tiles) < 0x3800
    address(0)
    upload(0x800, tiles)
    address(0x3800)
    upload(0x4800, cells)
    # RAM holds player X, star X, star Y and the streak.
    for i, val in enumerate([120, 120, top, 0]):
        emit(0x3e, val)
        store(i)
    vdp(0x41, 0x81)
    label("wait")
    emit(0xdb, 0xbf, 0xe6, 128)
    jump("wait", 0xca)
    port(0x9f, 0x7f)
    emit(0xdb, 0xdc, 0x47, 0xe6, 4)
    jump("right", 0xc2)
    load(0)
    emit(0xfe, left)
    jump("right", 0xca)
    emit(0xd6, 2)
    store(0)
    label("right")
    emit(0x78, 0xe6, 8)
    jump("fall", 0xc2)
    load(0)
    emit(0xfe, right)
    jump("fall", 0xca)
    emit(0xc6, 2)
    store(0)
    label("fall")
    load(2)
    emit(0x3c, 0xfe, floor)
    store(2)
    jump("draw", 0xda)
    load(1)
    emit(0x47)
    load(0)
    emit(0x90, 0xc6, 13, 0xfe, 27)  # |player-star| <= 13
    jump("miss", 0xd2)
    port(0x80, 0x7f)
    port(10, 0x7f)
    port(0x92, 0x7f)
    load(3)
    emit(0x3c, 0xfe, 10)
    jump("score", 0xda)
    label("miss")
    emit(0xaf)
    label("score")
    store(3)
    load(1)
    emit(0xc6, 52)
    jump("spawn", 0xda)
    emit(0xfe, right+1)
    jump("spawn", 0xd2)
    jump("set_x")
    label("spawn")
    emit(0xd6, right-left)
    label("set_x")
    store(1)
    emit(0x3e, top)
    store(2)
    label("draw")
    address(score_addr)
    load(3)
    emit(0xd3, 0xbe)
    address(0x3f00)
    port(floor-1, 0xbe)
    load(2)
    emit(0xd3, 0xbe)
    port(208, 0xbe)
    address(0x3f80)
    for i in (0, 1):
        load(i)
        emit(0xd3, 0xbe)
        port(10+i, 0xbe)
    jump("wait")
    assert len(code) < 1024
    for pos, name in refs:
        code[pos:pos+2] = word(labels[name])
    rom[:len(code)] = code
    rom[0x7ff0:0x7ff8] = b"TMR SEGA"
    rom[0x7fff] = 0x6c if gear else 0x4c
    rom[0x7ffa:0x7ffc] = word(sum(rom[:0x7ff0]) & 65535)
    return rom


def firefly():
    pal, tiles, cells = graphics(pce=True)
    sprites = bytearray()
    for shape in (FROG, STAR):
        for plane in range(4):
            for row in sprite(shape):
                sprites.extend(word(sum(3 << (14-2*i) for i, c in enumerate(row) if c & (1 << plane))) * 2)
    with tempfile.TemporaryDirectory() as work:
        (Path(work) / "palette").write_bytes(pal)
        subprocess.run(["ca65", "-o", "game.o", HERE/"firefly.s"], cwd=work, check=True)
        subprocess.run(["ld65", "-C", HERE/"firefly.cfg", "-o", "firefly.pce", "game.o"], cwd=work, check=True)
        rom = bytearray((Path(work)/"firefly.pce").read_bytes())
    assert len(tiles) < 0x4000 and len(cells) < 0x1000 and len(rom) == 8192
    rom.extend(tiles.ljust(0x4000, b"\0") + cells.ljust(0x1000, b"\0") + sprites.ljust(0x1000, b"\0"))
    return rom


def header(path, name, data, symbol="builtin_rom"):
    source = [f"/* {name} generated by games/retro.py */", "#pragma once",
              f"static const uint8_t {symbol}[{len(data)}] = {{"]
    for i in range(0, len(data), 16):
        chunk = data[i:i+16]
        if any(chunk):
            source.append(f"    [{i}] = " + ",".join(f"0x{v:02x}" for v in chunk) + ",")
    source.append("};\n")
    path.write_text("\n".join(source))


def save(name, data, app=None):
    OUT.mkdir(parents=True, exist_ok=True)
    (OUT/name).write_bytes(data)
    if app:
        header(ROOT/"apps"/app/"builtin.h", name, data)


def main():
    import argparse
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--gear-header", type=Path, help="only generate the Game Gear test fixture")
    args = parser.parse_args()
    if args.gear_header:
        header(args.gear_header, "Star Tide.gg", tide(True), "gear_rom")
        return
    save("Star Tide.sms", tide(False), "sms")
    save("Star Tide.gg", tide(True))
    save("Firefly.pce", firefly(), "pce")


if __name__ == "__main__":
    main()
