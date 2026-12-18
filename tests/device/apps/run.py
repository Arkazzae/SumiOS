"""Installs the official apps and some test apps, then opens, uses and closes them on the device.

Needs a device with SumiOS in slot A and the ESP-IDF environment:
    python tests/device/apps/run.py /dev/ttyACM0
It overwrites slot B, the apps partition and the values the apps saved, marks the first start as
done, and leaves slot A running.
Install the official apps again afterwards: python tools/apps/build.py --flash <port>
"""

import importlib.util
import re
import statistics
import struct
import sys
import time
import zlib
from pathlib import Path

import serial

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parent))
from device import OTADATA, ROOT, SLOT_B, build, claim, flash, log_until, restart, start_next

spec = importlib.util.spec_from_file_location("packer", ROOT / "tools" / "apps" / "build.py")
packer = importlib.util.module_from_spec(spec)
spec.loader.exec_module(packer)

BUILD = ROOT / "build" / "device-apps"
APPS_AT, APPS_SIZE = packer.partition()
ENTER, ESC, UP, DOWN, LEFT, RIGHT = 13, 27, 0xF700, 0xF701, 0xF702, 0xF703
CYCLES = 100
BACK = r"from system_a,"
failed = 0


def result(ok, name, text):
    global failed
    failed += not ok
    print(f"{'ok  ' if ok else 'FAIL'} {name}: {text}", flush=True)


class Console:
    """The device's log, and commands to it, over the one serial line."""

    def __init__(self, port):
        self.port, self.text, self.seen = port, "", 0
        self.line = restart(port)

    def read(self):
        try:
            self.text += self.line.read(4096).decode("utf-8", "replace")
        except (serial.SerialException, OSError) as why:
            # The device restarted and the port went away for a moment. What came meanwhile is
            # lost, so the log says where.
            self.text += f"\n[port opened again: {why}]\n"
            self.line.close()
            time.sleep(0.5)
            self.line = serial.Serial(self.port, 115200, timeout=0.1)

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

    def send(self, command):
        self.line.write(command.encode() + b"\n")

    def key(self, code, held=0):
        self.send(f"p {code} {held}")
        time.sleep(0.02)

    def type(self, text):
        for c in text:
            self.key(ord(c))

    def heap(self):
        self.send("heap")
        m = self.expect(r"heap (\d+) (\d+)")
        return (int(m[1]), int(m[2])) if m else (0, 0)


def variant(package, ident, name, api=None, damage=False):
    """A copy of a package with another id, interface or a broken checksum."""
    data = bytearray(package)
    head = list(packer.HEADER.unpack_from(data))
    head[5] = api or head[5]
    head[11], head[12] = ident.encode(), name.encode()
    data[:packer.HEADER.size] = packer.HEADER.pack(*head)
    struct.pack_into("<I", data, 12, zlib.crc32(data[16:]) ^ damage)
    return bytes(data)


def bundle(out):
    folders = sorted(p.parent for p in (ROOT / "apps").glob("*/app.json"))
    folders += [HERE / name for name in ("busy", "moving", "stuck", "crash")]
    packages, names = [], {}
    for folder in folders:
        info = packer.build(folder, out)
        package = (out / f"{info['id']}.app").read_bytes()
        packages.append(package)
        names[info["id"]] = packer.HEADER.unpack_from(package)[12].rstrip(b"\0").decode()
    moving = packages[-3]
    # Level as 0.1.0-alpha.1 built it, for interface 1 with the shorter header, under another id,
    # and as 0.1.0-alpha.2 built it, for interface 2, without its other names.
    packages.append((HERE / "older.app").read_bytes())
    names["older"] = "Older"
    packages.append((HERE / "second.app").read_bytes())
    names["second"] = "Second"
    packages += [variant(moving, "newer", "Newer", api=99),
                 variant(moving, "broken", "Broken", damage=True)]
    data = b"".join(struct.pack("<I", len(p)) + p + bytes(-len(p) % 4) for p in packages)
    (out.parent / "bundle.bin").write_bytes(data + bytes(4))
    return names


def open_close(dev, name, keys=(UP, DOWN)):
    """Opens an app from search and closes it with Esc. The time to start, the time to the first
    picture, and the heap and its largest block after closing; or None. Up comes first, because Esc
    in a list first goes back to its end. Now and then a whole line of the log never arrives. When
    the closing line is the one, the device is asked without the log whether the app is still open:
    a closed one counts, without the heap."""
    dev.type(name.lower())
    dev.key(ENTER)
    started = dev.expect(rf"{name}: started in (\d+) us, first picture (\d+) us after Enter")
    for k in keys:
        dev.key(k)
    dev.key(ESC)
    closed = dev.expect(rf"{name}: closed, (\d+) pictures in (\d+) ms, heap (\d+) free, "
                        r"largest block (\d+)")
    heap = (int(closed[3]), int(closed[4])) if closed else None
    if started and not closed:
        dev.send("app")
        state = dev.expect(r"app: (open|none)")
        closed = state and state[1] == "none"
    dev.key(ESC)  # Out of search.
    if not started or not closed:
        return None
    return (int(started[1]), int(started[2])) + (heap or (None, None))


# Keys an app gets before Esc, other than Up and Down. Esc in Paint first goes to its pictures, and
# an arrow would start a game of Snake, which plays sounds.
KEYS = {"paint": (UP, DOWN, ESC), "snake": ()}


def cycles(dev, names):
    # The first use of the card keeps 200 bytes until the device is turned off.
    for ident, name in names.items():
        open_close(dev, name, KEYS.get(ident, (UP, DOWN)))
    before = dev.heap()
    for ident, name in names.items():
        runs = [open_close(dev, name, KEYS.get(ident, (UP, DOWN))) for _ in range(CYCLES)]
        done = [r for r in runs if r]
        heaps = [r for r in done if r[2] is not None]
        if not heaps:
            result(False, f"open {ident}", f"{len(done)} of {CYCLES}, no closing line received")
            continue
        firsts = sorted(r[1] for r in done)
        start = statistics.median(r[0] for r in done)
        lost = len(done) - len(heaps)
        # NVS keeps a little more bookkeeping as the apps save values: a namespace, a new page.
        result(len(done) == CYCLES and heaps[0][2] - heaps[-1][2] <= 512, f"open {ident}",
               f"{len(done)} of {CYCLES}; start {start / 1000:.1f} ms, "
               f"Enter to first picture median {statistics.median(firsts) / 1000:.1f} ms, "
               f"slowest {firsts[-1] / 1000:.1f} ms; after closing heap {heaps[0][2]} then "
               f"{heaps[-1][2]}, largest {heaps[0][3]} then {heaps[-1][3]}"
               + (f"; {lost} closing lines not received, the app was closed" if lost else ""))
    after = dev.heap()
    # The first sound keeps 2.5 KB for its queue.
    result(after[1] == before[1] and before[0] - after[0] <= 4096, "heap",
           f"after each app once {before[0]} free, largest {before[1]}; after all the rest "
           f"{after[0]}, {after[1]}")


def moving(dev):
    dev.type("moving")
    dev.key(ENTER)
    dev.expect(r"Moving: started")
    time.sleep(3)
    dev.key(ESC)
    m = dev.expect(r"Moving: closed, (\d+) pictures in (\d+) ms")
    dev.key(ESC)
    fps = int(m[1]) * 1000 / int(m[2]) if m else 0
    result(fps > 55, "frames", f"{fps:.1f} full pictures per second from an app that moves")
    dev.send("cycles")
    m = dev.expect(r"cycles system (\d+) app (\d+) direct (\d+) .*after (\d+) opens (\d+) wrong")
    system, stub, direct, opened, wrong = map(int, m.groups()) if m else (0, 0, 0, 0, 1)
    result(stub > 0, "stub",
           f"1000 calls of gfx_grey take {system} cycles in the system, {stub} from an app "
           f"through the stub and {direct} straight through the table: the stub costs "
           f"{(stub - direct) / 1000:.1f} cycles a call")
    result(opened > CYCLES and not wrong, "values",
           f"a value saved, then forgotten from flash, {opened} times with {wrong} wrong")


def refusals(dev, installed):
    ok = all(re.search(rf"install {i}: ok", dev.text) for i in installed)
    damaged = re.search(r"install broken: damaged", dev.text)
    result(ok and bool(damaged), "install", f"{len(installed)} installed, the damaged one refused"
           if ok and damaged else "see the log")
    dev.type("newer")
    dev.key(ENTER)
    m = dev.expect(r"Newer needs a newer SumiOS")
    dev.key(ENTER)
    dev.key(ESC)
    result(bool(m), "interface", "an app for interface 99 says it needs a newer SumiOS")
    dev.send("hog")
    dev.expect(r"hog taken")
    dev.type("moving")
    dev.key(ENTER)
    m = dev.expect(r"Moving does not fit")
    dev.key(ENTER)
    dev.key(ESC)
    dev.send("unhog")
    dev.expect(r"hog given back")
    result(bool(m), "memory", "with the heap taken, opening says it does not fit")


def stuck(dev, name):
    before = dev.heap()
    times, ok, stopped = [], True, 0
    for i in range(5):
        dev.type(name.lower())
        dev.key(ENTER)
        ok &= bool(dev.expect(rf"{name}: started"))
        dev.key(ENTER)
        start = time.time()
        ok &= bool(dev.expect(rf"{name} does not answer", 6))
        times.append(time.time() - start)
        if i == 0:  # Wait gives it another 3 s.
            dev.key(LEFT)
            dev.key(ENTER)
            start = time.time()
            ok &= bool(dev.expect(rf"{name} does not answer", 6))
            times.append(time.time() - start)
            dev.key(RIGHT)
        dev.key(ENTER)
        stopped += bool(dev.expect(rf"{name}: closed"))
        dev.key(ESC)
    after = dev.heap()
    # The order of use is saved when the app closes, and a new entry in the settings partition may
    # take a block of NVS's list of its entries: 128 bytes and the heap's own 4.
    kept = before[1] == after[1] and 0 <= before[0] - after[0] <= 512
    result(ok and stopped == 5 and kept, name.lower(),
           f"asked after {min(times):.1f} to {max(times):.1f} s, stopped {stopped} of 5; heap "
           f"{before} then {after}")


def crash(dev):
    dev.type("crash")
    dev.key(ENTER)
    dev.expect(r"Crash: started")
    dev.key(ENTER)
    panic = dev.expect(r"Guru Meditation Error", 10)
    dialog = dev.expect(r"Crash stopped working", 30)
    time.sleep(1)
    ready = panic and "apps-test: ready" in dev.text[panic.end():]
    dev.key(ENTER)  # Reopen is selected.
    reopened = dev.expect(r"Crash: started")
    dev.key(ESC)
    closed = dev.expect(r"Crash: closed")
    result(bool(dialog and ready and reopened and closed), "crash",
           "restarted, said it stopped working, reopened and closed")


def main():
    port = sys.argv[1]
    (BUILD / "packages").mkdir(parents=True, exist_ok=True)
    names = bundle(BUILD / "packages")
    build(HERE, BUILD, f"-DBUNDLE={BUILD / 'bundle.bin'}")
    device = claim(port)  # Until the end of the program.
    flash(port, BUILD, {SLOT_B: BUILD / "apps.bin", OTADATA: start_next("b"),
                        APPS_AT: b"\xff" * APPS_SIZE})
    dev = Console(port)
    if not dev.expect(r"apps-test: ready", 60):
        result(False, "start", "the device did not get ready")
    else:
        time.sleep(1)  # The screens are still starting.
        refusals(dev, list(names) + ["newer"])
        cycles(dev, {i: n for i, n in names.items() if i not in ("busy", "stuck", "crash")})
        moving(dev)
        stuck(dev, "Stuck")
        stuck(dev, "Busy")
        crash(dev)
        dev.send("card")
        m = dev.expect(r"card: (.+)")
        result(bool(m) and "came back" in m[1], "card",
               m[1] if m else "no answer: a call of the system stopped after apps closed")
    dev.line.close()
    (BUILD / "log.txt").write_text(dev.text)
    flash(port, BUILD, {OTADATA: start_next("a")})
    log_until(port, BACK, timeout=40)
    print(f"{failed} failed, whole log in {BUILD / 'log.txt'}")
    sys.exit(min(failed, 1))


main()
