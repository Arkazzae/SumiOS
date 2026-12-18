"""Times raw reads from the microSD card in calls of 1, 8, 32 and 128 sectors.

Needs a device with SumiOS in slot A, a microSD card in it, and the ESP-IDF environment:
    python tests/device/card/run.py /dev/ttyACM0
It overwrites slot B and leaves slot A running. On the card it writes only one file of 1 MB in
/sumios-test, which must not exist before or must be one an earlier run left, and removes it
again. The sound chip stays off.
"""

import re
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parent))
from device import OTADATA, ROOT, SLOT_B, build, claim, flash, log_until, start_next

BUILD = ROOT / "build" / "card"
DONE = r"card: done, \d+ failed"
BACK = r"from system_a,"
TIMEOUT = 120


def main():
    port = sys.argv[1]
    build(HERE, BUILD)
    device = claim(port)  # Until the end of the program.
    flash(port, BUILD, {SLOT_B: BUILD / "card.bin", OTADATA: start_next("b")})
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
