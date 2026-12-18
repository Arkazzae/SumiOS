"""The cover of a game, from a PNG file to the bytes in its package, which sdk/package.h describes.

Only the standard library, so that the same bytes come out everywhere: build.py uses it, and so do
the tests, without ESP-IDF.
"""

import struct
import zlib

W, H = 240, 135
SMALL_W, SMALL_H = 57, 32
COLOURS = 16
BYTES = COLOURS * 2 + W // 2 * H + SMALL_W * SMALL_H * 2  # OS_COVER_BYTES in sdk/package.h.
SIGNATURE = b"\x89PNG\r\n\x1a\n"


class Refused(Exception):
    """A sentence that says why the picture cannot be a cover."""


def unfilter(raw, width, height, step, row_bytes):
    """The rows of a PNG image without their filters. `step` is the bytes of one pixel, at least 1."""
    rows, previous, at = [], bytearray(row_bytes), 0
    for _ in range(height):
        kind, line = raw[at], bytearray(raw[at + 1:at + 1 + row_bytes])
        at += 1 + row_bytes
        for i in range(row_bytes):
            a = line[i - step] if i >= step else 0
            b = previous[i]
            c = previous[i - step] if i >= step else 0
            if kind == 1:
                line[i] = (line[i] + a) & 255
            elif kind == 2:
                line[i] = (line[i] + b) & 255
            elif kind == 3:
                line[i] = (line[i] + (a + b) // 2) & 255
            elif kind == 4:
                p = a + b - c
                pa, pb, pc = abs(p - a), abs(p - b), abs(p - c)
                line[i] = (line[i] + (a if pa <= pb and pa <= pc else b if pb <= pc else c)) & 255
            elif kind:
                raise Refused(f"it has a row filter {kind}, which PNG does not have")
        rows.append(line)
        previous = line
    return rows


def read(data):
    """The size and the colour of every pixel, (r, g, b) in rows, of a PNG file without
    transparency or interlacing."""
    if not data.startswith(SIGNATURE):
        raise Refused("it is not a PNG file")
    at, chunks, idat = len(SIGNATURE), {}, b""
    while at + 8 <= len(data):
        size, kind = struct.unpack_from(">I4s", data, at)
        body = data[at + 8:at + 8 + size]
        at += 12 + size
        if kind == b"IDAT":
            idat += body
        else:
            chunks.setdefault(kind, body)
        if kind == b"IEND":
            break
    if b"IHDR" not in chunks:
        raise Refused("it is not a PNG file")
    width, height, depth, colour, _, _, interlace = struct.unpack(">IIBBBBB", chunks[b"IHDR"])
    if interlace:
        raise Refused("it is interlaced, save it without")
    if b"tRNS" in chunks or colour in (4, 6):
        raise Refused("it has transparency, and a cover fills the screen")
    channels = {0: 1, 2: 3, 3: 1}.get(colour)
    if channels is None or (colour != 3 and depth != 8) or depth not in (1, 2, 4, 8):
        raise Refused("save it with a palette or as RGB with 8 bits per channel")
    row_bytes = (width * channels * depth + 7) // 8
    rows = unfilter(zlib.decompress(idat), width, height, max(1, channels * depth // 8), row_bytes)
    if colour == 3:
        table = chunks.get(b"PLTE", b"")
        palette = [tuple(table[i:i + 3]) for i in range(0, len(table) - 2, 3)]
    pixels = []
    for line in rows:
        if colour == 2:
            pixels.append([tuple(line[i:i + 3]) for i in range(0, 3 * width, 3)])
            continue
        values = [(line[i * depth // 8] >> (8 - depth - i * depth % 8)) & ((1 << depth) - 1)
                  for i in range(width)]
        if colour == 0:
            pixels.append([(v * 255 // ((1 << depth) - 1),) * 3 for v in values])
        elif max(values) >= len(palette):
            raise Refused("a pixel has a colour its palette does not have")
        else:
            pixels.append([palette[v] for v in values])
    return width, height, pixels


def rgb565(r, g, b):
    """As the screen takes it: the high bits of each channel."""
    return (r >> 3) << 11 | (g >> 2) << 5 | b >> 3


def small(pixels):
    """Each pixel of the small cover is the average of the part of the picture it covers, parts of
    pixels included. Counted in units of 1/SMALL_W by 1/SMALL_H of a pixel, so that the sums are
    whole numbers."""
    def spans(source, target):
        """For each target pixel, the source pixels it covers and by how much."""
        out = []
        for t in range(target):
            lo, hi = t * source, (t + 1) * source
            out.append([(s, min(hi, (s + 1) * target) - max(lo, s * target))
                        for s in range(lo // target, (hi + target - 1) // target)])
        return out
    columns, rows, area = spans(W, SMALL_W), spans(H, SMALL_H), W * H
    out = []
    for row in rows:
        for column in columns:
            total = [0, 0, 0]
            for y, wy in row:
                for x, wx in column:
                    for c in range(3):
                        total[c] += pixels[y][x][c] * wx * wy
            out.append(rgb565(*((t + area // 2) // area for t in total)))
    return out


def blob(data):
    """The cover's bytes in the package, from the bytes of the PNG file."""
    width, height, pixels = read(data)
    if (width, height) != (W, H):
        raise Refused(f"it is {width} x {height} pixels, a cover is {W} x {H}")
    colours = sorted({rgb565(*p) for row in pixels for p in row})
    if len(colours) > COLOURS:
        raise Refused(f"it has {len(colours)} colours on the screen, a cover has at most {COLOURS}")
    index = {c: i for i, c in enumerate(colours)}
    picture = bytearray()
    for row in pixels:
        for x in range(0, W, 2):
            picture.append(index[rgb565(*row[x])] | index[rgb565(*row[x + 1])] << 4)
    palette = colours + [0] * (COLOURS - len(colours))
    small_cover = small(pixels)
    return (struct.pack(f"<{COLOURS}H", *palette) + bytes(picture) +
            struct.pack(f"<{len(small_cover)}H", *small_cover))


if __name__ == "__main__":
    import sys
    # For the tests of the screens: python3 tools/apps/cover.py cover.png out
    with open(sys.argv[1], "rb") as source, open(sys.argv[2], "wb") as out:
        out.write(blob(source.read()))
