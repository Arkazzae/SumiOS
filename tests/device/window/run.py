"""Runs a test app straight from flash and reports which checks passed.

Needs a device with SumiOS in slot A and the ESP-IDF environment:
    python tests/device/window/run.py /dev/ttyACM0
It overwrites slot B, the crash record and the first pages of `apps`, and leaves slot A running.
"""

import os
import re
import subprocess
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parent))
from device import OTADATA, ROOT, SLOT_B, build, claim, flash, log_until, partition, start_next

BUILD = ROOT / "build" / "window"
CRASH = partition("crash")[0]
TOKEN = sum(partition("apps")) - 0x1000  # last sector of apps
RAM, RAM_SIZE = 0x3FCE5000, 0x4000
CHECKS = ["pages", "window", "header", "strings", "table", "pointer", "global", "bss", "division",
          "memcpy", "calls", "time", "flash", "replace", "stop", "crash"]
DONE = r"window: done, \d+ failed"
BACK = r"from system_a,"
TIMEOUT = 120


def heap_outside_window(text):
    """The heap regions the system reports at start must leave the globals window alone."""
    regions = [(int(a, 16), int(n, 16))
               for a, n in re.findall(r"heap_init: At ([0-9A-F]+) len ([0-9A-F]+)", text)]
    clash = [f"{a:08X}+{n:X}" for a, n in regions if a < RAM + RAM_SIZE and RAM < a + n]
    ok = bool(regions) and not clash
    listed = ", ".join(f"{a:08X} len {n:X}" for a, n in regions) or "none in the log"
    return ok, f"{'ok  ' if ok else 'FAIL'} heap: regions {listed}" + (
        f"; overlapping the window: {', '.join(clash)}" if clash else "")


def name_crash(line):
    """Names the code of each app address in the crash line from the first build's ELF."""
    elf = BUILD / "esp-idf" / "main" / "app_A.elf"
    addresses = re.findall(r"\b(43[0-9a-f]{6})\b", line)
    if not addresses:
        return False, "FAIL addr2line: no app addresses in the crash line"
    names = subprocess.run(
        ["xtensa-esp32s3-elf-addr2line", "-pfiC", "-e", str(elf), *("0x" + a for a in addresses)],
        stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True).stdout.strip()
    ok = "fault" in names and "app.c" in names
    names = "\n".join("     " + n for n in names.splitlines())
    return ok, f"{'ok  ' if ok else 'FAIL'} addr2line:\n{names}"


def main():
    port = sys.argv[1]
    for line in build(HERE, BUILD).splitlines():
        if "relocations checked" in line:
            print(line)
    device = claim(port)  # Until the end of the program.
    flash(port, BUILD, {SLOT_B: BUILD / "window.bin", OTADATA: start_next("b"),
                        CRASH: b"\xff" * 0x10000, TOKEN: os.urandom(4).ljust(4096, b"\xff")})
    finished, text = log_until(port, DONE, timeout=TIMEOUT)
    (BUILD / "log.txt").write_text(text)

    failed = 0
    if not finished:
        print(f"FAIL the device did not finish in {TIMEOUT} s")
        failed += 1
    lines = [line.strip() for line in text.splitlines()]
    results = [line for line in lines if re.match(r"(ok  |FAIL|info) ", line)]
    print("\n".join(results))
    failed += sum(line.startswith("FAIL") for line in results)
    for name in CHECKS:
        if not any(re.match(rf"ok   {name}:", line) for line in results):
            if not any(re.match(rf"FAIL {name}:", line) for line in results):
                print(f"FAIL {name}: missing from the log")
                failed += 1

    ok, line = heap_outside_window(text)
    print(line)
    failed += not ok
    crash = next((line for line in results if re.match(r"(ok  |FAIL) crash: crash", line)), "")
    ok, line = name_crash(crash)
    print(line)
    failed += not ok

    flash(port, BUILD, {OTADATA: start_next("a")})
    log_until(port, BACK, timeout=TIMEOUT)
    print(f"{failed} failed, whole log in {BUILD / 'log.txt'}")
    sys.exit(min(failed, 1))


main()
