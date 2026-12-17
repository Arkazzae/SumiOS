"""Measures the player on the device without a sound: decoding, late buffers, memory, stacks and
times, through the app interface.

Needs a device with SumiOS in slot A and the ESP-IDF environment:
    python tests/device/player/run.py /dev/ttyACM0
It overwrites slot B and leaves slot A running. The sound chip stays off. With a microSD card in, it
writes only in /sumios-test, which must not exist before, and removes it again. Streams use the
networks stored on the device. It erases the last 64 KB of slot B, which the test's own image does
not reach, and writes and removes one key of its own in the settings. It takes about 20 minutes.
"""

import re
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parent))
from device import OTADATA, ROOT, SLOT_B, build, claim, flash, log_until, start_next

BUILD = ROOT / "build" / "player"
DONE = r"player: done, \d+ failed"
BACK = r"from system_a,"
TIMEOUT = 40 * 60


def main():
    port = sys.argv[1]
    build(HERE, BUILD)
    device = claim(port)  # Until the end of the program.
    flash(port, BUILD, {SLOT_B: BUILD / "player.bin", OTADATA: start_next("b")})
    finished, text = log_until(port, DONE, timeout=TIMEOUT)
    (BUILD / "log.txt").write_text(text)
    flash(port, BUILD, {OTADATA: start_next("a")})
    back, _ = log_until(port, BACK, timeout=30)

    results = [line.strip() for line in text.splitlines() if re.match(r"(ok  |FAIL|info) ", line)]
    print("\n".join(results))
    failed = sum(line.startswith("FAIL") for line in results)
    if not finished:
        print(f"FAIL the device did not finish in {TIMEOUT} s")
        failed += 1
    if not back:
        print("FAIL slot A did not start again")
        failed += 1
    print(f"{failed} failed, whole log in {BUILD / 'log.txt'}")
    device.close()
    sys.exit(min(failed, 1))


main()
