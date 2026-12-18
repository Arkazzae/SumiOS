"""Installs updates that fail in different ways and checks that the previous system comes back.

Needs a device with SumiOS in slot A and the ESP-IDF environment:
    python tests/device/trial/run.py /dev/ttyACM0
It overwrites slot B and leaves slot A running.
"""

import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parent))
from device import NEW, OTADATA, ROOT, SLOT_B, build, claim, flash, log_until, start_next

BUILD = ROOT / "build" / "trial"

# What has to appear in the log, in this order.
TRIAL = r"from system_b on trial"
BACK = r"from system_a,"
CASES = {
    "crash": [TRIAL, r"IllegalInstruction", BACK],
    "late": [TRIAL, r"IllegalInstruction", BACK],
    "spin": [TRIAL, r"Task watchdog got triggered", BACK],
    "idle": [TRIAL, r"nothing on the screen in time", BACK],
    "restart": [TRIAL, r"restarting once this system is kept", r"this system stays",
                r"from system_b,"],
    "good": [TRIAL, r"this system stays"],
}
TIMEOUT = 60  # A good system is kept 20 s after its first frame.


def main():
    port = sys.argv[1]
    device = claim(port)  # Until the end of the program.
    failed = 0
    for name, expected in CASES.items():
        out = BUILD / name
        build(HERE, out, f"-DBEHAVIOUR={name}")
        flash(port, out, {SLOT_B: out / "trial.bin", OTADATA: start_next("b", NEW)})
        ok, log = log_until(port, *expected, timeout=TIMEOUT)
        if ok and name == "good":
            ok, log = log_until(port, r"from system_b,", timeout=TIMEOUT)
        (out / "log.txt").write_text(log)
        failed += not ok
        print("ok   " if ok else "FAIL ", name, flush=True)
    flash(port, BUILD, {OTADATA: start_next("a")})
    log_until(port, BACK, timeout=TIMEOUT)
    sys.exit(failed)


main()
