"""Times the drawing code on the device and prints one line per case.

Needs a device with SumiOS in slot A and the ESP-IDF environment:
    python tests/device/bench/run.py /dev/ttyACM0
It overwrites slot B and leaves slot A running.
"""

import re
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parent))
from device import OTADATA, ROOT, SLOT_B, build, claim, flash, log_until, start_next

BUILD = ROOT / "build" / "bench"
DONE = r"bench: done"
BACK = r"from system_a,"
TIMEOUT = 120


def main():
    port = sys.argv[1]
    build(HERE, BUILD)
    device = claim(port)  # Until the end of the program.
    flash(port, BUILD, {SLOT_B: BUILD / "bench.bin", OTADATA: start_next("b")})
    finished, text = log_until(port, DONE, timeout=TIMEOUT)
    for line in text.splitlines():
        if line.startswith("bench: ") and line != "bench: done":
            print(line[7:].rstrip())
    if not finished:
        print(f"the device did not finish in {TIMEOUT} s")
    flash(port, BUILD, {OTADATA: start_next("a")})
    log_until(port, BACK, timeout=TIMEOUT)
    sys.exit(not finished or "FAIL" in text)


main()
