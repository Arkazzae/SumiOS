"""Fixtures for the QEMU store and update test, signed with the per-build key.

    fixtures.py package DIR   a test package for Level and its pin, pins.h
    fixtures.py update DIR    the signed update files for DIR/primary.bin

The key is DIR/key.pem from tests/device/svc_store/keys.py. Only the test
image and its loader trust it (SUMIOS_TEST_KEY). Nothing is committed.
"""
import hashlib
import json
from pathlib import Path
import re
import struct
import subprocess
import sys
import time

ROOT = Path(__file__).resolve().parents[3]
sys.path.insert(0, str(ROOT / "tools/release"))
sys.path.insert(0, str(ROOT / "tools"))
from native import describe
from public_keys import source_keys
from xtensa_elf import Elf

PACKAGE_SIZE = 8192
PACKAGE_VERSION = "1.0.0"
BOARD = "cardputer-adv-s3"
HOST = "https://raw.githubusercontent.com/Arkazzae/SumiOS/HEAD/"


def sign(key, message):
    der = subprocess.run(["openssl", "dgst", "-sha256", "-sign", str(key)], input=message,
                         check=True, stdout=subprocess.PIPE, stderr=subprocess.PIPE).stdout
    if der[0] != 48 or der[1] != len(der) - 2:
        raise ValueError("Expected a sequence of two short integers")
    result, pos = b"", 2
    for _ in range(2):
        tag, n = der[pos:pos + 2]
        if tag != 2 or not 1 <= n <= 33:
            raise ValueError("Expected an ECDSA integer")
        result += int.from_bytes(der[pos + 2:pos + 2 + n], "big").to_bytes(32, "big")
        pos += 2 + n
    return result


def package(out):
    body = bytearray((i * 13 + 5) & 255 for i in range(PACKAGE_SIZE))
    # os_package_t: magic, format, header, size, crc, api, needs, app, icon,
    # code, code_end, id, name, version.
    head = struct.pack("<IHHIIHHIIII16s32s16s", 0x50504143, 1, 100, PACKAGE_SIZE, 0, 4, 0, 0, 0,
                       0, 0, b"level", b"Level", PACKAGE_VERSION.encode())
    body[:len(head)] = head
    (out / "level.app").write_bytes(body)
    digest = hashlib.sha256(body).digest()
    words = ", ".join(f"0x{v:08x}" for v in struct.unpack(">8I", digest))
    (out / "pins.h").write_text(f"#define TEST_PIN {{{PACKAGE_SIZE}, {{{words}}}}}\n")
    version = {"version": PACKAGE_VERSION, "api": 4, "size": PACKAGE_SIZE,
               "sha256": digest.hex(), "file": f"store/level/{PACKAGE_VERSION}.app", "icon": []}
    index = {"format": 1, "name": "QEMU test", "apps": [
        {"id": "level", "name": "Level", "versions": [version]},
        {"id": "snake", "name": "Snake", "versions": [dict(version, sha256="0" * 64)]},
        {"id": "other", "name": "Other", "versions": [version]},
    ]}
    (out / "sumios.json").write_bytes(json.dumps(index).encode())


def newer(version):
    """The next version after version.txt, which the loader runs as A."""
    stage = re.fullmatch(r"(.*-(?:alpha|beta|rc)\.)([0-9]+)", version)
    if stage:
        return f"{stage[1]}{int(stage[2]) + 1}"
    major, minor, patch = map(int, version.split("."))
    return f"{major}.{minor}.{patch + 1}"


def update(out):
    raw = (out / "primary.bin").read_bytes()
    catalog = hashlib.sha256(Elf((out / "primary.elf").read_bytes()).constant("images")).digest()
    running = (ROOT / "version.txt").read_text().strip()
    version = newer(running)
    slot = len(source_keys())
    key = out / "key.pem"
    desc = describe(raw, catalog, version, slot)
    good = desc + sign(key, desc) + raw
    # The same signed header over an image with one changed byte: only the
    # native verifier's image digest can tell.
    bad = bytearray(good)
    bad[256 + len(raw) // 2] ^= 1
    expires = int(time.time()) + 30 * 86400
    for name, data in (("good", good), ("bad", bytes(bad))):
        (out / f"{name}.s3u").write_bytes(data)
        text = json.dumps({
            "format": 1, "version": version, "board": BOARD, "api_min": 1, "api_max": 4,
            "size": len(data), "sha256": hashlib.sha256(data).hexdigest(),
            "url": HOST + "updates/next.s3u", "notes": ["QEMU test update."], "expires": expires,
        }, separators=(",", ":")).encode()
        (out / f"{name}.json").write_bytes(text)
        (out / f"{name}.json.sig").write_bytes(bytes([1, slot]) + sign(key, text))
    (out / "next.txt").write_text(version + "\n")


if __name__ == "__main__":
    {"package": package, "update": update}[sys.argv[1]](Path(sys.argv[2]))
