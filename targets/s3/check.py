"""Render host reference PNGs from little-endian RGB565 and return frame checksums."""
import struct
import sys
import zlib
from pathlib import Path

OUT = Path(__file__).resolve().parents[2] / "build/s3"
NAMES = ("home", "selection", "stopwatch", "editor", "qr", "select-system", "system",
         "select-notes", "notes", "select-countdown", "countdown", "back")
W, H = 240, 135


def chunk(tag, data):
    return struct.pack(">I", len(data)) + tag + data + struct.pack(">I", zlib.crc32(tag + data))


def preview(name, frame):
    if len(frame) != W * H * 2:
        raise ValueError(f"Bad frame length for {name}")
    rgb = bytearray()
    for j, (pixel,) in enumerate(struct.iter_unpack("<H", frame)):
        if j % W == 0:
            rgb.append(0)
        rgb.extend(((pixel >> 11) * 255 // 31, ((pixel >> 5) & 63) * 255 // 63,
                    (pixel & 31) * 255 // 31))
    png = (b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", W, H, 8, 2, 0, 0, 0))
           + chunk(b"IDAT", zlib.compress(rgb)) + chunk(b"IEND", b""))
    (OUT / f"{name}.png").write_bytes(png)


def column_order(frame):
    """A row after row 240 x 135 frame as the board's CRCs take it: column
    after column, as its strips go to the panel."""
    pixels = memoryview(frame).cast("H")
    return b"".join(pixels[x::W].tobytes() for x in range(W))


def frames():
    raw = (OUT / "frames.rgb565").read_bytes()
    size = W * H * 2
    if len(raw) != len(NAMES) * size:
        raise ValueError("Unexpected framebuffer length")
    result = []
    for i, name in enumerate(NAMES):
        frame = raw[i * size:(i + 1) * size]
        result.append(zlib.crc32(column_order(frame)))
        preview(name, frame)
    if len(set(result)) != len(NAMES) - 1 or result[0] != result[-1]:
        raise ValueError("Navigation did not return to home")
    return result


if __name__ == "__main__":
    if sys.argv[1:] == ["--card"]:
        for name in ("ram-only", "install-pl", "installing-pl", "battery", "system-apps", "card", "card-pl", "check-pl",
                     "record-pl", "voice-pl", "player-pl", "transfer-pl"):
            preview(name, (OUT / f"{name}.rgb565").read_bytes())
        raw = (OUT / "frames-apps.rgb565").read_bytes()
        for index, name in ((20, "metronome"), (25, "snake"), (26, "snake-paused"),
                            (30, "calculator"), (35, "set-clock"), (38, "world-clock"),
                            (40, "clock-card"), (41, "clock-alert"), (44, "fishing"),
                            (45, "fishing-cast"), (47, "terminal-ls"), (49, "terminal"),
                            (50, "terminal-removed"), (52, "sd-notes"), (54, "sd-restored"),
                            (55, "files"), (56, "files-docs"), (57, "calendar"),
                            (58, "add-event"), (59, "event"), (61, "paint"),
                            (62, "gallery"), (63, "reader"), (64, "book"), (65, "page"),
                            (66, "reminder"), (67, "reminder-alert"),
                            (69, "language"), (70, "date"), (71, "zone"), (72, "keys"),
                            (73, "quiet"), (74, "launcher"), (75, "search"),
                            (76, "games"), (77, "games-next"), (78, "game"),
                            (79, "settings"), (80, "display"), (81, "icons"), (82, "code"),
                            (83, "home-restored"), (85, "music"), (86, "album"),
                            (87, "music-playing"), (88, "music-paused"),
                            (89, "remote"), (90, "remote-pad"), (91, "remote-send"),
                            (92, "recorder"), (93, "recorder-start"), (94, "recorder-paused"),
                            (95, "recordings"), (96, "recorder-play"), (97, "tuner"),
                            (98, "tuner-mode"), (99, "tuner-reference"), (100, "passwords"),
                            (101, "passwords-repeat"), (102, "passwords-unlock"),
                            (103, "keyboard"), (104, "usb-connect"), (105, "usb-key"),
                            (106, "usb-mouse"), (107, "usb-slides"), (108, "usb-shortcuts"),
                            (110, "weather-offline"), (111, "news-offline"), (112, "nami-offline"),
                            (113, "chat-setup"), (114, "mail-offline"), (115, "ftp-offline"),
                            (116, "github-offline"), (117, "docker-offline"),
                            (118, "ssh-offline"), (119, "analyser"), (120, "synth")):
            preview(name, raw[index * W * H * 2:(index + 1) * W * H * 2])
        sys.exit(0)
    print("Reference CRC32", *(f"{crc:08x}" for crc in frames()))
    for name in ("settings-pl", "flash-pl", "rescue", "rescue-stopped"):
        preview(name, (OUT / f"{name}.rgb565").read_bytes())
