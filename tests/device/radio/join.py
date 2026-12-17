"""Joins a Wi-Fi network and measures each step: the owner types its name and password on the device's
own keyboard, and they stay in its RAM. Then it sets the clock, downloads the first megabyte of a
public GitHub release and goes off and online again 50 times. The log says "joined" and times, never
anything that names the network.

Needs a device with SumiOS in slot A and the ESP-IDF environment:
    python tests/device/radio/join.py /dev/ttyACM0
It overwrites slot B and leaves slot A running. Type within five minutes of the start.
"""

import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parent))
from device import OTADATA, ROOT, SLOT_B, build, claim, flash, log_until, start_next

BUILD = ROOT / "build" / "radio-join"
DONE = r"radio: done"
BACK = r"from system_a,"
TIMEOUT = 600


def main():
    port = sys.argv[1]
    build(HERE / "join", BUILD)
    device = claim(port)  # Until the end of the program.
    flash(port, BUILD, {SLOT_B: BUILD / "join.bin", OTADATA: start_next("b")})
    print("Type the network's name and password on the device.")
    finished, text = log_until(port, DONE, timeout=TIMEOUT)
    for line in text.splitlines():
        if line.startswith("radio: ") and line != "radio: done":
            print(line[7:].rstrip())
    if not finished:
        print(f"the device did not finish in {TIMEOUT} s")
    flash(port, BUILD, {OTADATA: start_next("a")})
    log_until(port, BACK, timeout=60)
    sys.exit(not finished or "not joined" in text)


main()
