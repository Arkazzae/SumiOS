"""Render host reference PNGs from little-endian RGB565 and return frame checksums."""
import struct
import zlib
from pathlib import Path

OUT = Path(__file__).resolve().parents[2] / "build/s3"
NAMES = ("home", "selection", "stopwatch", "editor", "qr", "select-system", "system",
         "select-notes", "notes", "select-countdown", "countdown", "back")
W, H = 240, 135


def chunk(tag, data):
    return struct.pack(">I", len(data)) + tag + data + struct.pack(">I", zlib.crc32(tag + data))


def frames():
    raw = (OUT / "frames.rgb565").read_bytes()
    size = W * H * 2
    if len(raw) != len(NAMES) * size:
        raise ValueError("Unexpected framebuffer length")
    result = []
    for i, name in enumerate(NAMES):
        frame = raw[i * size:(i + 1) * size]
        result.append(zlib.crc32(frame))
        rgb = bytearray()
        for j, (pixel,) in enumerate(struct.iter_unpack("<H", frame)):
            if j % W == 0:
                rgb.append(0)
            rgb.extend(((pixel >> 11) * 255 // 31, ((pixel >> 5) & 63) * 255 // 63,
                        (pixel & 31) * 255 // 31))
        png = (b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", W, H, 8, 2, 0, 0, 0))
               + chunk(b"IDAT", zlib.compress(rgb)) + chunk(b"IEND", b""))
        (OUT / f"{name}.png").write_bytes(png)
    if len(set(result)) != len(NAMES) - 1 or result[0] != result[-1]:
        raise ValueError("Navigation did not return to home")
    return result


if __name__ == "__main__":
    print("Reference CRC32", *(f"{crc:08x}" for crc in frames()))
