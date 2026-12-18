"""Installs, updates and removes an app on the device as the store does, with the index and the
packages sent over USB in place of a download. Measures the heap, the time per KB and late sound
blocks, with the sound chip off and its volume at 0.

Needs a device with SumiOS in slot A and the ESP-IDF environment:
    python tests/device/store/run.py /dev/ttyACM0
It overwrites slot B with the test, and of the rest only the apps partition, which it reads first
and writes back at the end. Slot A is left running.
"""

import hashlib
import json
import re
import struct
import subprocess
import sys
import time
import zlib
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parent))
from device import OTADATA, ROOT, SLOT_B, build, claim, flash, log_until, restart, start_next

sys.path.insert(0, str(ROOT / "tools" / "apps"))
import publish  # noqa: E402

packer = publish.build

BUILD = ROOT / "build" / "device-store"
APPS_AT, APPS_SIZE = packer.partition()
BACK = r"from system_a,"
IDENT, NAME = "storetest", "Store test"
# Writes erase 4 KB at a time, which the sound queue covers. As in the player test, one late block
# in a hundred erases is allowed.
SECTOR = 4096
failed = 0


def result(ok, name, text):
    global failed
    failed += not ok
    print(f"{'ok  ' if ok else 'FAIL'} {name}: {text}", flush=True)


class Console:
    def __init__(self, port):
        self.text, self.seen = "", 0
        self.line = restart(port)
        self.line.timeout = 0.1

    def expect(self, pattern, timeout=20):
        end = time.time() + timeout
        while True:
            match = re.compile(pattern).search(self.text, self.seen)
            if match:
                self.seen = match.end()
                return match
            if time.time() > end:
                return None
            self.text += self.line.read(4096).decode("utf-8", "replace")

    def send(self, command, data=b""):
        """The device reads 4 KB ahead at most, so 2 KB go at a time, each once it took the last."""
        self.line.write(command.encode() + b"\n")
        for at in range(0, len(data), 2048):
            self.line.write(data[at:at + 2048])
            self.line.flush()
            if not self.expect(rf"got {min(at + 2048, len(data))}\b"):
                return False
        return True


def version_of(package, version):
    """A copy of a package as another app at `version`."""
    data = bytearray(package)
    head = list(packer.HEADER.unpack_from(data))
    head[11], head[12], head[13] = IDENT.encode(), NAME.encode(), version.encode()
    data[:packer.HEADER.size] = packer.HEADER.pack(*head)
    struct.pack_into("<I", data, packer.CRC_END - 4, zlib.crc32(data[packer.CRC_END:]))
    return bytes(data)


def index(packages):
    """The index publish.py would write for these versions, newest first."""
    versions = []
    for version, data in packages:
        info = publish.package(data, version)
        versions.append({"version": version, "api": info["api"], "size": len(data),
                         "sha256": hashlib.sha256(data).hexdigest(),
                         "file": f"store/{IDENT}/{version}.app",
                         "icon": publish.icon_text(info["icon"])})
    app = {"id": IDENT, "name": NAME, "names": {}, "summary": "An app of the store test",
           "group": "none", "versions": versions}
    return json.dumps({"format": 1, "name": "Test", "apps": [app]}).encode()


def read_apps(port, out):
    """The apps partition as it is, to write back at the end."""
    file = out / "apps-before.bin"
    subprocess.run([sys.executable, "-m", "esptool", "--chip", "esp32s3", "-p", port, "-b",
                    "460800", "--after", "no-reset", "read-flash", hex(APPS_AT), hex(APPS_SIZE),
                    str(file)], check=True, stdout=subprocess.DEVNULL)
    return file


def install(dev, data, size=None, wrong=False):
    if wrong:
        dev.send("wrong")
    size = len(data) if size is None else size
    dev.send(f"install 0 {size}", data[:size])
    m = dev.expect(rf"install {IDENT}: ([^,\n]*)(?:, (\d+) bytes in (\d+) ms, writing (\d+) us "
                   r"per KB, late (\d+), heap (\d+) then (\d+), (\d+) apps)?", 60)
    return m


def look(dev, data):
    dev.send(f"index {len(data)}", data)
    m = dev.expect(r"index: (-?\d+) apps")
    app = dev.expect(rf"app {IDENT} (\S+) (\d) (\S+)")
    return (int(m[1]) if m else -1), (app.groups() if app else None)


def late_ok(m):
    erases = -(-int(m[2]) // SECTOR)
    return int(m[5]) * 100 <= erases


def steps(dev, old, new):
    both = index([("1.1.0", new), ("1.0.0", old)])
    count, app = look(dev, both)
    result(count == 1 and app == ("1.1.0", "0", "-"), "index",
           f"{count} app, offered as {app}")
    first = index([("1.0.0", old)])
    look(dev, first)
    for name, kw, want in (("cut", {"size": len(old) // 2}, "cut short"),
                           ("wrong sha", {"wrong": True}, "not the file the index names")):
        m = install(dev, old, **kw)
        result(bool(m) and m[1] == want, name, m[1] if m else "no answer")
    m = install(dev, old)
    ok = bool(m) and m[1] == "ok"
    result(ok and late_ok(m), "install",
           f"{m[2]} bytes in {m[3]} ms, writing {m[4]} us per KB, {m[5]} late blocks, heap "
           f"{m[6]} then {m[7]}" if ok else (m[1] if m else "no answer"))
    count, app = look(dev, both)
    result(app == ("1.1.0", "1", "1.0.0"), "update offered", f"{app}")
    m = install(dev, new)
    ok = bool(m) and m[1] == "ok"
    result(ok and late_ok(m), "update",
           f"{m[2]} bytes in {m[3]} ms, writing {m[4]} us per KB, {m[5]} late blocks, heap "
           f"{m[6]} then {m[7]}, {m[8]} apps" if ok else (m[1] if m else "no answer"))
    count, app = look(dev, both)
    result(app == ("1.1.0", "2", "1.1.0"), "installed", f"{app}")
    dev.send(f"remove {IDENT}")
    m = dev.expect(rf"remove {IDENT}: (\S+), (\d+) apps")
    count, app = look(dev, both)
    result(bool(m) and m[1] == "ok" and app == ("1.1.0", "0", "-"), "remove",
           f"{m[1] if m else 'no answer'}, then offered as {app}")


def main():
    port = sys.argv[1]
    (BUILD / "packages").mkdir(parents=True, exist_ok=True)
    # The largest official app, so that an install erases many sectors.
    largest = b""
    for folder in sorted(p.parent for p in (ROOT / "apps").glob("*/app.json")):
        info = packer.build(folder, BUILD / "packages")
        data = (BUILD / "packages" / f"{info['id']}.app").read_bytes()
        largest = data if len(data) > len(largest) else largest
    old, new = version_of(largest, "1.0.0"), version_of(largest, "1.1.0")
    build(HERE, BUILD)
    device = claim(port)  # Until the end of the program.
    before = read_apps(port, BUILD)
    dev = None
    try:
        flash(port, BUILD, {SLOT_B: BUILD / "store.bin", OTADATA: start_next("b")})
        dev = Console(port)
        if not dev.expect(r"store-test: ready", 60):
            result(False, "start", "the device did not get ready")
        else:
            dev.send("heap")
            start = dev.expect(r"heap (\d+) (\d+)")
            steps(dev, old, new)
            dev.send("heap")
            end = dev.expect(r"heap (\d+) (\d+)")
            # The first hash may keep a little for the crypto library.
            result(bool(start and end) and int(end[1]) >= int(start[1]) - 1024, "heap",
                   f"{start[1]} free, largest {start[2]}; after {end[1]}, {end[2]}"
                   if start and end else "no answer")
    finally:
        if dev:
            dev.line.close()
            (BUILD / "log.txt").write_text(dev.text)
        flash(port, BUILD, {APPS_AT: before, OTADATA: start_next("a")})
    log_until(port, BACK, timeout=40)
    print(f"{failed} failed, whole log in {BUILD / 'log.txt'}")
    device.close()
    sys.exit(min(failed, 1))


main()
