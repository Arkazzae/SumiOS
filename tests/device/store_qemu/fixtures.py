"""Fixtures for the QEMU store and update test, signed with the per-build key.

    fixtures.py package DIR   the source's index and signed list for DIR/apps
    fixtures.py update DIR    the signed update files for DIR/primary.bin

The key is DIR/key.pem from tests/device/svc_store/keys.py. Only the test
image and its loader trust it (SUMIOS_TEST_KEY). Nothing is committed.
"""
import hashlib
import json
from pathlib import Path
import re
import subprocess
import sys
import time

ROOT = Path(__file__).resolve().parents[3]
sys.path.insert(0, str(ROOT / "tools/release"))
sys.path.insert(0, str(ROOT / "tools"))
sys.path.insert(0, str(ROOT / "tools/apps"))
from apps_list import render
from build import HEADER
from native import describe
from public_keys import source_keys

APP = "clock"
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


def listed(ident, version, data):
    return ("app", ident, version, len(data), hashlib.sha256(data).hexdigest())


def package(out):
    """What the source has: the app, one for a newer system, and two that the
    signed list and the index do not agree on."""
    raw = (out / f"apps/{APP}.app").read_bytes()
    version = HEADER.unpack_from(raw)[13].rstrip(b"\0").decode()
    later = bytearray(raw)
    later[-1] ^= 1
    entry = {"version": version, "api": 4, "size": len(raw), "sha256": hashlib.sha256(raw).hexdigest(),
             "file": f"store/{APP}/{version}.app", "icon": []}
    newer = dict(entry, api=5, sha256=hashlib.sha256(later).hexdigest(), file=f"store/later/{version}.app")
    index = {"format": 1, "name": "QEMU test", "apps": [
        {"id": APP, "name": APP.title(), "versions": [entry]},
        {"id": "later", "name": "Later", "versions": [newer]},
        {"id": "other", "name": "Other", "versions": [dict(entry, sha256="0" * 64)]},
        {"id": "unlisted", "name": "Unlisted", "versions": [entry]},
    ]}
    (out / "sumios.json").write_bytes(json.dumps(index).encode())
    names = render([listed(APP, version, raw), listed("later", version, bytes(later)),
                    listed("other", version, b"other")], 7)
    (out / "sumios-apps.list").write_bytes(names)
    (out / "sumios-apps.list.sig").write_bytes(
        bytes([1, len(source_keys())]) + sign(out / "key.pem", names))
    (out / "app.txt").write_text(f"{APP} {version}\n")


def newer(version):
    """The next version after version.txt, which the loader runs as A."""
    stage = re.fullmatch(r"(.*-(?:alpha|beta|rc)\.)([0-9]+)", version)
    if stage:
        return f"{stage[1]}{int(stage[2]) + 1}"
    major, minor, patch = map(int, version.split("."))
    return f"{major}.{minor}.{patch + 1}"


def update(out):
    raw = (out / "primary.bin").read_bytes()
    running = (ROOT / "version.txt").read_text().strip()
    version = newer(running)
    slot = len(source_keys())
    key = out / "key.pem"
    desc = describe(raw, version, slot)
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
