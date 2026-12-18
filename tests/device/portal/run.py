"""Measures the web portal on the device before it goes into `next`: the free heap with the portal
built in and off, the frame rate of an app with the server linked in, and the portal turned on and
off 20 times with Wi-Fi off, in two ways.

Needs a device with SumiOS in slot A, with the official apps installed, and the ESP-IDF environment.
A device left in its first start is fine: the test takes it as past it, in RAM only. Run it as:
    python tests/device/portal/run.py /dev/ttyACM0 --next ../next
    python tests/device/portal/run.py /dev/ttyACM0 --next-heap FREE LARGEST
    python tests/device/portal/run.py /dev/ttyACM0
--next is a checkout of the branch without the portal, for example from
    git worktree add --detach ../next next
The same test is built from it and runs first, so both sides are measured in the same way.
--next-heap takes the idle line that an earlier run printed for next instead, to save the second
build. A figure from another test is not comparable: its firmware and its moment differ. With
neither, the figures are only printed.

It writes slot B and otadata and nothing else. Wi-Fi and Bluetooth stay off and the stored networks
are not even read, the speaker stays at volume 0, and on the device every write to flash outside
otadata is refused, so the settings and the apps stay as they were. Nothing in it uses the card. At
the end otadata is written back as it was, which starts slot A again. A run that was cut off may
leave otadata starting this test from slot B: run it again, which finds the copy it kept, or write
that copy back:
    python -m esptool --chip esp32s3 -p /dev/ttyACM0 write-flash 0x9000 \
        build/device-portal/otadata-before.bin
"""

import argparse
import re
import struct
import subprocess
import sys
import time
import zlib
from pathlib import Path

import serial

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parent))
from device import (OTADATA, ROOT, SLOT_B, build, claim, flash, log_until, restart,  # noqa: E402
                    start_next)

BUILD = ROOT / "build" / "device-portal"
NEXT_BUILD = ROOT / "build" / "device-portal-next"
KEPT = BUILD / "otadata-before.bin"
OTADATA_SIZE = 0x2000
VERSION = b"portal-test"  # PROJECT_VER in CMakeLists.txt.
ENTER, ESC, RIGHT = 13, 27, 0xF703
BACK = r"from system_a,"
CYCLES = 20

# The portal's static RAM: `idf.py size` gives this test 812 bytes more DIRAM than the same test
# built on `next` (764 for the system alone). Off, the portal takes nothing from the heap, so the
# free heap may be at most that much lower. 1 KB leaves room for where the heap regions start after
# alignment.
IDLE_FREE = 1024
# The largest block is counted in steps of 8 KB on this device (every figure so far is a multiple),
# so a few hundred bytes can cost one step and no more.
IDLE_LARGEST = 8192
# The Clock's stopwatch asks for a picture every hundredth of a second, more than the panel shows:
# it takes one picture per refresh, about 59.5 a second (docs/hardware.md), so every refresh gets
# one. The time counted starts at Enter in search, about 0.1 s before the stopwatch runs, out of
# 10 s. 55 is the apps test's bar for an app that draws every frame. Against `next`, the portal's
# check in every group sent may cost at most 2 %.
FRAMES = 55
FRAMES_OF_NEXT = 0.98
STOPWATCH_S = 10
# The first start of the server may keep something for good, such as the first socket's locks.
ONCE = 2048
# After that, 19 more cycles. A leak of 8 bytes a cycle would show as 152.
DRIFT = 128
# No browser asked anything, so the stacks have only started and waited. A request goes deeper, so a
# quarter of each must still be unused here.
STACK_SPARE = 0.25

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

    def key(self, code):
        self.send(f"p {code} 0")
        time.sleep(0.02)

    def type(self, text):
        for c in text:
            self.key(ord(c))

    def heap(self):
        self.send("heap")
        m = self.expect(r"heap (\d+) (\d+)")
        return (int(m[1]), int(m[2])) if m else (0, 0)


# --- Flash: what is there before anything is written ---

def read_flash(port, address, size, to):
    subprocess.run(
        [sys.executable, "-m", "esptool", "--chip", "esp32s3", "-p", port, "-b", "460800",
         "--after", "no-reset", "read-flash", hex(address), hex(size), str(to)],
        check=True, stdout=subprocess.DEVNULL)
    return to.read_bytes()


def started_slot(otadata):
    """The slot this otadata starts: the valid entry with the highest number, slot A if none."""
    best = 0
    for at in (0, 0x1000):
        sequence, state, crc = struct.unpack_from("<I20xII", otadata, at)
        valid = sequence != 0xFFFFFFFF and crc == zlib.crc32(struct.pack("<I", sequence),
                                                             0xFFFFFFFF)
        if valid and state not in (3, 4):  # Invalid or aborted.
            best = max(best, sequence)
    return "ab"[(best - 1) % 2] if best else "a"


def otadata_to_keep(port):
    """The otadata to write back at the end. A device that starts slot B runs its system from there,
    and this test would overwrite it, unless what is in slot B is this test from a run cut off."""
    BUILD.mkdir(parents=True, exist_ok=True)
    now = read_flash(port, OTADATA, OTADATA_SIZE, BUILD / "otadata-now.bin")
    if started_slot(now) == "a":
        KEPT.write_bytes(now)
        return now
    head = read_flash(port, SLOT_B, 0x100, BUILD / "slot-b-head.bin")
    if head[0x30:0x50].split(b"\0")[0] == VERSION and KEPT.exists() and \
            started_slot(KEPT.read_bytes()) == "a":
        print(f"Slot B holds this test from a run that was cut off: {KEPT} is written back at the "
              "end.", flush=True)
        return KEPT.read_bytes()
    sys.exit("The device starts its system from slot B, which this test would overwrite. Nothing "
             "was written.")


# --- The steps ---

def started(dev):
    m = dev.expect(r"portal-test: (not set up|ready, (with|without) the portal, clock (\w+))", 60)
    if not m:
        result(False, "start", "the device did not get ready")
    elif m[1] == "not set up":
        result(False, "start", "the settings partition did not open")
    elif m[3] != "installed":
        result(False, "start", "the Clock is not installed: python tools/apps/build.py --flash "
               "<port>, then run this again")
    return bool(m) and m[1] != "not set up", bool(m) and m[3] == "installed"


def idle(dev):
    """The heap once the home screen has settled, before any app or the portal has run."""
    time.sleep(5)
    readings = []
    for _ in range(3):
        readings.append(dev.heap())
        time.sleep(1)
    return readings[-1]


def frames(dev):
    """Pictures per second from the Clock's running stopwatch, or 0."""
    dev.type("clock")
    dev.key(ENTER)
    if not dev.expect(r"Clock: started in"):
        dev.key(ESC)
        return 0
    dev.key(RIGHT)  # The world clock first, as on a new device, then the timer,
    dev.key(RIGHT)  # then the stopwatch,
    dev.key(ENTER)  # which starts.
    time.sleep(STOPWATCH_S)
    dev.key(ESC)
    m = dev.expect(r"Clock: closed, (\d+) pictures in (\d+) ms")
    dev.key(ESC)  # Out of search.
    time.sleep(1)
    return int(m[1]) * 1000 / int(m[2]) if m else 0


CYCLE_LINE = (r"cycles (\w+): (\d+) of (\d+) started, server ran (\d+), stopped by itself for "
              r"Wi-Fi off (\d+), turned off by hand (\d+), ended (\d+), "
              r"on to gone (\d+) to (\d+) ms; "
              r"heap before (\d+) (\d+), after the first (\d+) (\d+), after the last (\d+) (\d+); "
              r"unused stack server (\d+) of (\d+), portal (\d+) of (\d+)")


def cycles(dev, how):
    dev.send(f"cycles {CYCLES} {how}")
    m = dev.expect(CYCLE_LINE, CYCLES * 5)
    if not m:
        result(False, f"cycles {how}", "no answer")
        return None
    (on, n, server, wifi_off, hand, ended, fastest, slowest, free0, big0, free1, big1, free2,
     big2) = map(int, m.groups()[1:15])
    stopped = wifi_off if how == "wait" else hand
    reason = "stopped by itself for Wi-Fi off" if how == "wait" else "turned off by hand"
    result(on == n and server == n and ended == n and stopped == n, f"cycles {how}",
           f"{on} of {n} started, the server ran {server} times, {reason} {stopped} times, "
           f"{ended} ended; on to its task gone {fastest} to {slowest} ms")
    once, drift = free0 - free1, free1 - free2
    # The first may also split the largest block by one step, but not for more.
    result(once <= ONCE and big0 - big1 <= IDLE_LARGEST and abs(drift) <= DRIFT and big2 >= big1,
           f"heap {how}",
           f"before the first {free0} free, largest {big0}; after the first {free1}, {big1}; "
           f"after the last {free2}, {big2}. Kept by the first {once} B (at most {ONCE}), then "
           f"{drift} B over {n - 1} cycles (at most {DRIFT})")
    return [int(g) for g in m.groups()[15:19]]


def stacks(found):
    if not found:
        return
    server, server_size, portal, portal_size = found
    if server > server_size or portal > portal_size:  # Never seen.
        result(False, "stacks", "the server's task was never seen running")
        return
    result(server >= server_size * STACK_SPARE and portal >= portal_size * STACK_SPARE, "stacks",
           f"server task used {server_size - server} of {server_size} B, portal task "
           f"{portal_size - portal} of {portal_size} B, with no request served (at least "
           f"{STACK_SPARE:.0%} must stay unused). mDNS starts only once Wi-Fi has an address, so "
           "its task never ran here")


def guard(dev):
    dev.send("guard")
    m = dev.expect(r"guard: (\d+) opens for writing made read-only, (\d+) flash writes refused"
                   r"(?:, first (\S+))?; Wi-Fi in settings (\w+), known (-?\d+), joins (-?\d+), "
                   r"state (-?\d+); main task unused stack (\d+)")
    if not m:
        result(False, "guard", "no answer")
        return
    opened, refused, first, setting, known, joins, state, stack = m.groups()
    result(known == "0" and joins == "0" and state != "3", "no Wi-Fi",
           f"Wi-Fi is {setting} in the owner's settings; the test knew {known} networks, began "
           f"{joins} joins, and the radio's state is {state} (3 would be online)")
    print(f"     the settings were opened for writing {opened} times, read-only instead; "
          f"{refused} writes to flash refused" + (f", the first to {first}" if first else "")
          + f"; {stack} B of the main task's stack unused", flush=True)


def run(port, out, title, portal):
    """Runs one build from slot B. Returns the idle heap and the frame rate, or None for each."""
    print(title, flush=True)
    flash(port, out, {SLOT_B: out / "portal.bin", OTADATA: start_next("b")})
    dev = Console(port)
    heap = rate = None
    try:
        ready, clock = started(dev)
        if ready:
            heap = idle(dev)
            print(f"     idle: {heap[0]} B free, largest block {heap[1]}", flush=True)
            if clock:
                rate = frames(dev)
                print(f"     Clock's stopwatch: {rate:.1f} pictures a second", flush=True)
            if portal:
                found = cycles(dev, "wait")
                cycles(dev, "hand")
                stacks(found)
            guard(dev)
    finally:
        dev.line.close()
        (out / "log.txt").write_text(dev.text)
    return heap, rate


def compare(heap, rate, next_heap, next_rate):
    if heap and next_heap:
        free, largest = next_heap[0] - heap[0], next_heap[1] - heap[1]
        result(free <= IDLE_FREE and largest <= IDLE_LARGEST, "idle heap",
               f"{heap[0]} free, largest {heap[1]}; next {next_heap[0]}, {next_heap[1]}: "
               f"{free} B less free (at most {IDLE_FREE}), largest {largest} B smaller (at most "
               f"{IDLE_LARGEST})")
    elif heap:
        print(f"     idle heap {heap[0]} free, largest {heap[1]}; no figure of next to compare "
              "with", flush=True)
    if rate is not None:
        ok = rate >= FRAMES and (not next_rate or rate >= next_rate * FRAMES_OF_NEXT)
        result(ok, "frames", f"{rate:.1f} pictures a second from the Clock's stopwatch (at least "
               f"{FRAMES}" + (f", and {FRAMES_OF_NEXT:.0%} of next's {next_rate:.1f}"
                              if next_rate else "") + ")")


def main():
    parser = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    parser.add_argument("port")
    parser.add_argument("--next", type=Path, help="a checkout of the branch without the portal")
    parser.add_argument("--next-heap", type=int, nargs=2, metavar=("FREE", "LARGEST"),
                        help="the idle heap of next, measured elsewhere")
    args = parser.parse_args()
    if args.next and not (args.next / "components" / "system").is_dir():
        sys.exit(f"{args.next} is not a SumiOS tree")
    if args.next and (args.next / "components" / "portal").is_dir():
        sys.exit(f"{args.next} has the portal already: give a checkout of next")
    build(HERE, BUILD)
    if args.next:
        build(HERE, NEXT_BUILD, f"-DROOT={args.next.resolve()}")
    device = claim(args.port)  # Until the end of the program.
    kept = otadata_to_keep(args.port)
    next_heap, next_rate = (tuple(args.next_heap) if args.next_heap else None), None
    heap = rate = None
    try:
        if args.next:
            next_heap, next_rate = run(args.port, NEXT_BUILD, "next, without the portal:", False)
        heap, rate = run(args.port, BUILD, "This branch, with the portal:", True)
    finally:
        try:
            flash(args.port, BUILD, {OTADATA: kept})
        except subprocess.CalledProcessError:
            print(f"otadata was not written back. Write it with:\n    python -m esptool --chip "
                  f"esp32s3 -p {args.port} write-flash {hex(OTADATA)} {KEPT}", flush=True)
            raise
    compare(heap, rate, next_heap, next_rate)
    back, _ = log_until(args.port, BACK, timeout=40)
    result(back, "slot A", "starts again" if back else "did not start in 40 s")
    print(f"{failed} failed, whole log in {BUILD / 'log.txt'}")
    device.close()
    sys.exit(min(failed, 1))


main()
