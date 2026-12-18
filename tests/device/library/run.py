"""Opens apps from the microSD card on the device: copied to flash at the first open, not at the
next, replaced by a newer version, opened from flash without the card, and given room only by apps
whose exact copy is on the card. Also an app that a system from before the shelf left in its page.
Silent: the test app plays nothing and the volume is 0.

Needs a device with SumiOS in slot A, a microSD card in it, and the ESP-IDF environment:
    python tests/device/library/run.py /dev/ttyACM0
It overwrites slot B with the test, and of the rest only the apps and settings partitions, which it
reads first and writes back at the end. On the card it works in /sumios-test/apps alone and removes
/sumios-test at the end, or says so when it could not. Slot A is left running.
"""

import re
import struct
import subprocess
import sys
import time
import zlib
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parent))
from device import (OTADATA, ROOT, SLOT_B, build, claim, flash, log_until, partition, restart,
                    start_next)

sys.path.insert(0, str(ROOT / "tools" / "apps"))
import build as packer  # noqa: E402

BUILD = ROOT / "build" / "device-library"
APPS_AT, APPS_SIZE = packer.partition()
SETTINGS_AT, SETTINGS_SIZE = partition("settings")
PAGES = APPS_SIZE // packer.PAGE
ENTER, ESC = 13, 27
BACK = r"from system_a,"
FULL = 3  # LIBRARY_FULL
failed = 0


def result(ok, name, text):
    global failed
    failed += not ok
    print(f"{'ok  ' if ok else 'FAIL'} {name}: {text}", flush=True)


class Console:
    def __init__(self, port):
        self.text, self.seen = "", 0
        self.line = restart(port)

    def expect(self, pattern, timeout=20):
        """The next match after the last one, or None."""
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

    def key(self, code):
        self.send(f"p {code} 0")
        time.sleep(0.02)

    def put(self, name, data):
        self.send(f"put {name} {len(data)}", data)
        m = self.expect(r"put: (\w+)")
        return bool(m) and m[1] == "ok"

    def say(self, command):
        """A command that answers "<command>: ok"."""
        self.send(command)
        m = self.expect(rf"{command.split()[0]}: (\w+)")
        return bool(m) and m[1] == "ok"

    def refresh(self):
        self.send("refresh")
        m = self.expect(r"card (read|not read), (\d+) listed in (\d+) ms", 60)
        return bool(m) and m[1] == "read"

    def flash(self):
        """The apps in flash: (id, version, first page) each."""
        self.send("list")
        end = self.expect(r"list: (\d+) apps")
        if not end or not int(end[1]):
            return []
        found = re.findall(r"flash (\S+) (\S+) (\d+)", self.text[:end.start()])
        return [(i, v, int(p)) for i, v, p in found[-int(end[1]):]]

    def open(self, name):
        """Opens an app from search and closes it with Esc. Whether it ran, and what the line about
        the card said: (why, bytes copied), or None when the app opened without the card."""
        start = len(self.text)
        self.type(name.lower())
        self.key(ENTER)
        ran = self.expect(rf"{name}: (started in|does not fit)|from the card did not open", 60)
        card = re.search(r"from the card: (\d+), (\d+) bytes copied", self.text[start:])
        if ran and ran[1] == "started in":
            self.key(ESC)
            ran = self.expect(rf"{name}: closed")
        else:
            ran = None
            self.key(ENTER)  # The dialog that says why.
        self.key(ESC)  # Out of search.
        return bool(ran), (int(card[1]), int(card[2])) if card else None

    def type(self, text):
        for c in text:
            self.key(ord(c))


def variant(package, ident, name, version="1.0.0", build=0):
    """A copy of a package as another app, version, or build of the same version."""
    data = bytearray(package)
    head = list(packer.HEADER.unpack_from(data))
    head[11], head[12], head[13] = ident.encode(), name.encode(), version.encode()
    if build:  # Another build: the same app with a word more at its end.
        data += bytes(-len(data) % 4) + struct.pack("<I", build)
        head[3] = len(data)
    data[:packer.HEADER.size] = packer.HEADER.pack(*head)
    struct.pack_into("<I", data, packer.CRC_END - 4, zlib.crc32(data[packer.CRC_END:]))
    return bytes(data)


def read(port, at, size, file):
    subprocess.run([sys.executable, "-m", "esptool", "--chip", "esp32s3", "-p", port, "-b",
                    "460800", "--after", "no-reset", "read-flash", hex(at), hex(size), str(file)],
                   check=True, stdout=subprocess.DEVNULL)
    return file


def boot(port, apps):
    """Starts the test with `apps` as the whole apps partition."""
    flash(port, BUILD, {SLOT_B: BUILD / "library.bin", OTADATA: start_next("b"), APPS_AT: apps})
    dev = Console(port)
    if not dev.expect(r"library-test: ready", 60):
        result(False, "start", "the device did not get ready")
        return dev, False
    # The screens read the folder after their first frame.
    if not dev.expect(r"card (read|not read), \d+ listed in", 30) or not dev.refresh():
        result(False, "start", "no card, or the card did not answer")
        return dev, False
    return dev, True


def shelf(port, kiwi, plum):
    """Plum lies in the last page, as a system from before the shelf may have left it."""
    apps = bytearray(b"\xff" * APPS_SIZE)
    apps[(PAGES - 1) * packer.PAGE:][:len(plum)] = plum
    dev, ready = boot(port, bytes(apps))
    if not ready:
        return dev
    waited = re.search(r"the shelf waits for its page", dev.text)
    where = next((p for i, v, p in dev.flash() if i == "plum"), -1)
    ran, _ = dev.open("Plum")
    result(bool(waited) and 0 <= where < PAGES - 1 and ran, "upgrade",
           f"the shelf waited, then Plum moved from page {PAGES - 1} to {where} and opens"
           if waited else "the shelf did not wait for its page")

    v1, v2 = kiwi
    ok = dev.put("kiwi.app", v1) and dev.refresh()
    ran, card = dev.open("Kiwi")
    result(ok and ran and card and card[0] == 0 and card[1] == len(v1), "first open",
           f"copied {card[1] if card else 0} bytes of {len(v1)}, then it ran and closed")
    ran, card = dev.open("Kiwi")
    result(ran and card is None, "second open", "it opened without the card"
           if card is None else f"it went to the card again: {card}")

    # Another name, as a newer version copied onto the card would have; the old file goes.
    ok = dev.put("kiwi-1.1.app", v2) and dev.say("remove kiwi.app") and dev.refresh()
    ran, card = dev.open("Kiwi")
    kiwis = [v for i, v, p in dev.flash() if i == "kiwi"]
    result(ok and ran and card and card[0] == 0 and kiwis == ["1.1.0"], "newer",
           f"copied {card[1] if card else 0} bytes, flash has Kiwi {kiwis}")

    ok = dev.say("hide") and dev.refresh()
    ran, card = dev.open("Kiwi")
    result(ok and ran and card is None, "no card", "without the folder, the copy in flash opens")
    ok = dev.say("show") and dev.refresh()
    result(ok, "card back", "the folder is there again")
    return dev


def full(port, fills, mango):
    """Every page holds an app. Only fill-03 and fill-04 have exact copies on the card; fill-06 has
    another build of its version there."""
    dev, ready = boot(port, packer.image(fills, APPS_SIZE))
    if not ready:
        return dev
    ran, card = dev.open("Kiwi")
    result(not ran and card and card[0] == FULL, "full",
           f"with no copy to let go, it says there is no room: {card}")
    ok = (dev.put("fill-03.app", fills[3]) and dev.put("fill-04.app", fills[4])
          and dev.put("fill-06.app", variant(fills[6], "fill-06", "Fill 06", build=6))
          and dev.put("mango.app", mango) and dev.refresh())
    opened = [dev.open("Kiwi"), dev.open("Mango")]
    apps = [i for i, v, p in dev.flash()]
    gone = sorted(f"fill-{i:02}" for i in range(len(fills)) if f"fill-{i:02}" not in apps)
    result(ok and all(r and c and c[0] == 0 for r, c in opened) and gone == ["fill-03", "fill-04"]
           and "kiwi" in apps and "mango" in apps, "room",
           f"Kiwi and Mango took the pages of {', '.join(gone) or 'nothing'}")
    return dev


def main():
    port = sys.argv[1]
    out = BUILD / "packages"
    out.mkdir(parents=True, exist_ok=True)
    packer.build(HERE / "kiwi", out)
    base = (out / "kiwi.app").read_bytes()
    kiwi = variant(base, "kiwi", "Kiwi"), variant(base, "kiwi", "Kiwi", "1.1.0")
    plum = variant(base, "plum", "Plum")
    mango = variant(base, "mango", "Mango")
    fills = [variant(base, f"fill-{i:02}", f"Fill {i:02}") for i in range(PAGES - 1)]
    build(HERE, BUILD)
    device = claim(port)  # Until the end of the program.
    apps_before = read(port, APPS_AT, APPS_SIZE, BUILD / "apps-before.bin")
    settings_before = read(port, SETTINGS_AT, SETTINGS_SIZE, BUILD / "settings-before.bin")
    devs = []
    try:
        devs.append(shelf(port, kiwi, plum))
        devs[-1].line.close()
        devs.append(full(port, fills, mango))
    finally:
        # Also after a failure, as long as the test still answers.
        try:
            left = bool(devs) and devs[-1].say("leave")
        except Exception:  # noqa: BLE001
            left = False
        result(left, "leave", "/sumios-test is gone from the card" if left else
               "remove /sumios-test from the card by hand")
        for dev in devs:
            dev.line.close()
        (BUILD / "log.txt").write_text("".join(dev.text for dev in devs))
        flash(port, BUILD, {APPS_AT: apps_before, SETTINGS_AT: settings_before,
                            OTADATA: start_next("a")})
        # The settings may hold Wi-Fi passwords.
        settings_before.unlink()
    log_until(port, BACK, timeout=40)
    print(f"library: done, {failed} failed, whole log in {BUILD / 'log.txt'}")
    device.close()
    sys.exit(min(failed, 1))


main()
