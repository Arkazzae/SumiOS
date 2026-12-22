"""Create signed native fixtures with a fresh, disposable P-256 key."""
import argparse
import hashlib
from pathlib import Path
import struct
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[3]
sys.path.insert(0, str(ROOT / "tools/release"))
from native import describe
from image import DRAM, IRAM, MAPPED_OFFSET, Segment, header, mapped_pin, trailer
from public_keys import source_keys


def run(*args, data=b""):
    return subprocess.run(["openssl", *args], input=data, check=True,
                          stdout=subprocess.PIPE, stderr=subprocess.PIPE).stdout


def sign(key, message):
    der = run("dgst", "-sha256", "-sign", key, data=message)
    if der[0] != 48 or der[1] != len(der) - 2:
        raise ValueError("Expected a sequence of two short integers")
    result = b""
    pos = 2
    for _ in range(2):
        tag, n = der[pos:pos + 2]
        if tag != 2 or not 1 <= n <= 33:
            raise ValueError("Expected an ECDSA integer")
        pos += 2
        value = int.from_bytes(der[pos:pos + n], "big", signed=True)
        result += value.to_bytes(32, "big")
        pos += n
    if pos != len(der):
        raise ValueError("Trailing signature bytes")
    return result


def synthetic(seed):
    payload = bytes((seed + 37 * i) % 256 for i in range(4144))
    data = mapped_pin(payload) + bytes(4)
    # The two differ in where their data lies, so that an update from one layout
    # to the other and back goes through the loader.
    at = DRAM if seed == 1 else DRAM - 0xA000
    code = struct.pack("<IIII", at + 0x3080, at + 48, at + 64, seed)
    parts = [Segment(at, data), Segment(IRAM, code)]
    body = header(False) + b"".join(struct.pack("<II", addr, len(s)) + s for addr, s in parts)
    return (body + trailer(body, parts)).ljust(MAPPED_OFFSET, b"\xff") + payload


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("directory", type=Path)
    parser.add_argument("--board", type=Path)
    args = parser.parse_args()
    out = args.directory
    out.mkdir(parents=True, exist_ok=True)
    if args.board:
        raw = (args.board / "primary.bin").read_bytes()
        apps = None
    else:
        raw = synthetic(1)
        apps = hashlib.sha256(b"fixture").digest()
    with tempfile.TemporaryDirectory() as work:
        key = Path(work) / "key.pem"
        key.write_bytes(run("ecparam", "-name", "prime256v1", "-genkey", "-noout"))
        point = run("ec", "-in", key, "-pubout", "-outform", "DER")[-65:]
        if len(point) != 65 or point[0] != 4 or point in source_keys():
            raise ValueError("Unexpected test key")

        def emit(name, image, version):
            desc = describe(image, version, len(source_keys()), apps)
            (out / name).write_bytes(desc + sign(key, desc) + image)

        emit("first.s3u", raw, "1.2.3-beta.9")
        emit("second.s3u", raw if args.board else synthetic(2), "1.2.3-rc.1")
        (out / "key.h").write_text("#define SUMIOS_TEST_KEY " + ",".join(map(str, point)) + "\n")


if __name__ == "__main__":
    main()
