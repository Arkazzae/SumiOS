"""Measures what Wi-Fi and Bluetooth cost in memory and time, turns both on and off 50 times with an
app's memory taken, and checks that they refuse to start without enough memory. It counts the networks
around, without keeping their names, and joins none.

Needs a device with CardOS in slot A and the ESP-IDF environment:
    python tests/device/radio/run.py /dev/ttyACM0
It overwrites slot B and leaves slot A running.
"""

import re
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parent))
from device import OTADATA, ROOT, SLOT_B, build, claim, flash, log_until, start_next

BUILD = ROOT / "build" / "radio"
BARE = ROOT / "build" / "radio-bare"
DONE = r"radio: done"
BACK = r"from system_a,"
TIMEOUT = 120


def run(port, out, title):
    """Runs one build from slot B and prints what it says."""
    print(title)
    flash(port, out, {SLOT_B: out / "radio.bin", OTADATA: start_next("b")})
    finished, text = log_until(port, DONE, timeout=TIMEOUT)
    for line in text.splitlines():
        if line.startswith("radio: ") and line != "radio: done":
            print("  " + line[7:].rstrip())
    if not finished:
        print(f"  the device did not finish in {TIMEOUT} s")
    return finished and "FAIL" not in text


def main():
    port = sys.argv[1]
    build(HERE, BUILD)
    build(HERE, BARE, "-DBARE=1")
    device = claim(port)  # Until the end of the program.
    ok = run(port, BARE, "Without the radios:") & run(port, BUILD, "With them:")
    flash(port, BUILD, {OTADATA: start_next("a")})
    log_until(port, BACK, timeout=TIMEOUT)
    sys.exit(not ok)


main()
