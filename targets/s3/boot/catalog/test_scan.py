"""Compare the C scanner with a known apps.bin and inject faults into disposable copies."""
from pathlib import Path
import struct
import subprocess
import sys
import tempfile
import zlib

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[3]
PAGE = 65536


def packages(raw):
    if len(raw) != 0x2D0000:
        raise ValueError("Expected the complete apps partition")
    offset = 0
    while offset < len(raw):
        if raw[offset:offset+4] != b"CAPP":
            offset += PAGE
            continue
        size, crc = struct.unpack_from("<II", raw, offset + 8)
        if not 128 <= size <= 4 * PAGE or size > len(raw) - offset:
            raise ValueError("Invalid reference size")
        if zlib.crc32(raw[offset+16:offset+size]) != crc:
            raise ValueError("Invalid reference CRC")
        name = raw[offset+36:offset+52].split(b"\0")[0].decode("ascii")
        yield offset, size, f"@app {name} {crc:08x}"
        offset += ((size + PAGE - 1) // PAGE) * PAGE


def test(path, folder):
    binary = folder / "test_scan"
    subprocess.run(["cc", "-std=c17", "-D_DEFAULT_SOURCE", "-O2", "-Wall", "-Wextra", "-Werror",
                    "-fsanitize=address,undefined", "-fno-sanitize-recover=undefined",
                    "-Icomponents/gfx/include", "-Icomponents/system/include", "-Isdk",
                    HERE / "scan.c", HERE / "test_scan.c", "components/system/src/catalog.c",
                    "-o", binary], cwd=ROOT, check=True)
    data = path.read_bytes()
    entries = list(packages(data))
    if not entries:
        raise ValueError("Expected at least one package")

    def check(file, skip=None, *args):
        lines = [text for at, _, text in entries if at != skip]
        lines.append(f"@apps {len(lines)}")
        for name in ("qr", "level", "absent"):
            matches = [at + 0x530000 for at, _, text in entries
                       if at != skip and text.startswith(f"@app {name} ")]
            lines.append(f"{name} {matches[0] if len(matches) == 1 else 0:x}")
        got = subprocess.check_output([binary, file, *args], text=True).splitlines()
        if got != lines:
            raise ValueError(f"Expected {lines}, got {got}")

    check(path)
    broken = folder / "copy.bin"
    for at, size, _ in entries:
        sample = bytearray(data)
        sample[at + size - 1] ^= 1
        broken.write_bytes(sample)
        check(broken, at)
        check(path, at, str(at + size - 1))

    sample = bytearray(data)
    struct.pack_into("<I", sample, entries[0][0] + 8, 0xFFFFFFFF)
    broken.write_bytes(sample)
    check(broken, entries[0][0])
    # A duplicate in the last (normally erased) page must make lookup ambiguous.
    qr = path.with_name("qr.app").read_bytes()
    if len(qr) > PAGE or data[-PAGE:] != b"\xff" * PAGE:
        raise ValueError("Expected one-page QR and a spare page")
    sample = data[:-PAGE] + qr.ljust(PAGE, b"\xff")
    entries = list(packages(sample))
    broken.write_bytes(sample)
    check(broken)
    print("Verified package lookup, individual corruption and read faults, oversized header and duplicate QR")


if __name__ == "__main__":
    with tempfile.TemporaryDirectory() as work:
        test(Path(sys.argv[1]).resolve(), Path(work))
