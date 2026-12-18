"""Checks on the device when the screen dims and goes dark, which keys wake it, and that an app with
a card that counts keeps it on. Silent, and about two and a half minutes.

Needs a device with SumiOS in slot A and the ESP-IDF environment:
    python tests/device/sleep/run.py /dev/ttyACM0
It overwrites slot B and the start choice, and leaves slot A running. The test app goes to the last
256 KB of slot B, which the test's own image does not reach, so the apps installed on the device
stay as they are. The screen goes off after 30 s in the test's memory only: the stored settings are
read and never written.
"""

import importlib.util
import re
import sys
import time
from pathlib import Path

import serial

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parent))
from device import OTADATA, ROOT, SLOT_B, build, claim, flash, log_until, partition, restart, \
    start_next

spec = importlib.util.spec_from_file_location("packer", ROOT / "tools" / "apps" / "build.py")
packer = importlib.util.module_from_spec(spec)
spec.loader.exec_module(packer)

BUILD = ROOT / "build" / "device-sleep"
SLOT_SIZE = partition("system_b")[1]
TAIL = packer.PAGES_MAX * packer.PAGE  # The most a package can take, at the end of slot B.
BACK = r"from system_a,"
ENTER, ESC = 13, 27
PRESS, REPEAT, RELEASE = 0, 1, 2
DIM_MS, DARK_MS = 20000, 30000  # After the last key, with the screen off after 30 s.
CARD_MS = 40000  # How long the test app's card counts.
SLACK_MS = 100  # The screen task may be this late.
failed = 0


def result(ok, name, text):
    global failed
    failed += not ok
    print(f"{'ok  ' if ok else 'FAIL'} {name}: {text}", flush=True)


class Console:
    """The device's log, and commands to it, over the one serial line."""

    def __init__(self, port):
        self.text, self.seen = "", 0
        self.line = restart(port)

    def read(self):
        self.text += self.line.read(4096).decode("utf-8", "replace")

    def expect(self, pattern, timeout=10):
        """The next match after the last one, or None."""
        end = time.time() + timeout
        while True:
            match = re.compile(pattern).search(self.text, self.seen)
            if match:
                self.seen = match.end()
                return match
            if time.time() > end:
                return None
            self.read()

    def wait(self, seconds):
        end = time.time() + seconds
        while time.time() < end:
            self.read()

    def key(self, code, kind):
        """Sends a key and returns the device's time of it in ms."""
        self.line.write(f"k {code} {kind}\n".encode())
        m = self.expect(rf"key {code} {kind} at (\d+)")
        return int(m[1]) if m else 0

    def tap(self, code):
        self.key(code, PRESS)
        return self.key(code, RELEASE)

    def app_keys(self, since):
        """The keys the app got in the log from `since` on."""
        return [(int(c), int(k)) for c, k in
                re.findall(r"app key (\d+) (\d+) at \d+", self.text[since:])]


def backlight(dev, timeout):
    """The next level of the backlight and when it was set, or (None, 0)."""
    m = dev.expect(r"backlight (\d+) at (\d+)", timeout)
    return (int(m[1]), int(m[2])) if m else (None, 0)


def timing(dev, name, since, full, dim):
    """Waits for the screen to dim and go dark after `since`, and says whether both came on time."""
    level, dimmed = backlight(dev, DIM_MS / 1000 + 5)
    ok = level == dim and abs(dimmed - since - DIM_MS) <= SLACK_MS
    off, dark = backlight(dev, (DARK_MS - DIM_MS) / 1000 + 5)
    ok &= off == 0 and abs(dark - since - DARK_MS) <= SLACK_MS
    result(ok, name, f"from {full} to {level} after {(dimmed - since) / 1000:.2f} s, "
           f"to {off} after {(dark - since) / 1000:.2f} s")


def test(dev):
    time.sleep(1)  # The screens are still starting.
    dev.read()
    m = re.search(r"brightness (\d+)", dev.text)
    full = (int(m[1]) * 255 + 5) // 10 if m else 0
    dim = max(full // 4, 1)
    for c in "sleepy":
        dev.tap(ord(c))
    seen = dev.seen
    last = dev.tap(ENTER)
    dev.seen = seen  # The app starts before the release of Enter.
    if not dev.expect(r"Sleepy: started"):
        result(False, "open", "the test app did not start")
        return
    timing(dev, "dark", last, full, dim)

    # The waking key with a repeat, another key while it is held, then its release.
    mark = len(dev.text)
    dev.key(ord("a"), PRESS)
    level, _ = backlight(dev, 2)
    dev.key(ord("a"), REPEAT)
    dev.key(ord("b"), PRESS)
    dev.key(ord("b"), RELEASE)
    dev.key(ord("a"), REPEAT)
    last = dev.key(ord("a"), RELEASE)
    dev.wait(0.5)
    got = dev.app_keys(mark)
    want = [(ord("b"), PRESS), (ord("b"), RELEASE)]
    result(level == full and got == want, "waking",
           f"lit to {level}; the app got {got}, wants {want}")

    # A key while dimmed reaches the app.
    level, dimmed = backlight(dev, DIM_MS / 1000 + 5)
    mark, seen = len(dev.text), dev.seen
    dev.tap(ord("c"))
    dev.seen = seen  # The backlight may come before the release.
    back, _ = backlight(dev, 2)
    dev.wait(0.5)
    got = dev.app_keys(mark)
    want = [(ord("c"), PRESS), (ord("c"), RELEASE)]
    result(level == dim and back == full and got == want, "dimmed",
           f"dimmed to {level} after {(dimmed - last) / 1000:.2f} s, back to {back}; "
           f"the app got {got}, wants {want}")

    # A card that counts keeps the screen on, and the time counts from its end.
    pressed = dev.key(ord("l"), PRESS)
    dev.key(ord("l"), RELEASE)
    level, at = backlight(dev, CARD_MS / 1000 - 1)
    result(level is None, "card", "the screen stayed lit while the card counted" if level is None
           else f"the backlight went to {level} after {(at - pressed) / 1000:.2f} s")
    timing(dev, "after the card", pressed + CARD_MS, full, dim)
    dev.tap(ESC)  # Wakes the screen.
    dev.tap(ESC)


def main():
    port = sys.argv[1]
    package = BUILD / "package"
    packer.build(HERE / "sleepy", package)
    app = (package / "sleepy.app").read_bytes()
    build(HERE, BUILD)
    image = (BUILD / "sleep.bin").stat().st_size
    if image > SLOT_SIZE - TAIL:
        sys.exit(f"the test image has {image} bytes and reaches the package at the end of slot B")
    device = claim(port)  # Until the end of the program.
    flash(port, BUILD, {SLOT_B: BUILD / "sleep.bin", SLOT_B + SLOT_SIZE - TAIL: app,
                        OTADATA: start_next("b")})
    dev = Console(port)
    if not dev.expect(r"sleep-test: ready", 60):
        m = re.search(r"sleep-test: package (.+)", dev.text)
        result(False, "start", m[1] if m else "the device did not get ready")
    else:
        try:
            test(dev)
        except (serial.SerialException, OSError) as why:
            result(False, "port", f"the device went away: {why}")
    dev.line.close()
    (BUILD / "log.txt").write_text(dev.text)
    flash(port, BUILD, {OTADATA: start_next("a")})
    back, _ = log_until(port, BACK, timeout=40)
    if not back:
        result(False, "back", "slot A did not start again")
    print(f"{failed} failed, whole log in {BUILD / 'log.txt'}")
    device.close()
    sys.exit(min(failed, 1))


if __name__ == "__main__":
    main()
