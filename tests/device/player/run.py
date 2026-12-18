"""Measures the player on the device without a sound: decoding and its stages, late buffers, memory,
stacks and times, through the app interface.

Needs a device with SumiOS in slot A and the ESP-IDF environment:
    python tests/device/player/run.py /dev/ttyACM0            files from the card, 9 minutes
    python tests/device/player/run.py /dev/ttyACM0 streams    streams, 12 minutes
It overwrites slot B and leaves slot A running. The sound chip stays off. With a microSD card in, it
writes only in /sumios-test, which must not exist before or must be one an earlier run left, and
removes it again. Streams use the networks stored on the device. It erases the last 64 KB of slot B,
which the test's own image does not reach, and writes and removes one key of its own in the
settings. A restart that the test did not ask for ends it at once.
"""

import re
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parent))
from device import OTADATA, ROOT, SLOT_B, build, claim, flash, log_until, start_next

DONE = r"player: done, \d+ failed"
# The log starts with the restart that log_until asks for. Any later one ends the test.
RESTART = r"(?s:rst:.*?\nrst:)"
BACK = r"from system_a,"
TIMEOUT = 15 * 60


def main():
    port, streams = sys.argv[1], sys.argv[2:] == ["streams"]
    if sys.argv[2:] and not streams:
        sys.exit(f"usage: {sys.argv[0]} PORT [streams]")
    out = ROOT / "build" / ("player-streams" if streams else "player")
    build(HERE, out, *(["-DPLAYER_STREAMS=1"] if streams else []))
    device = claim(port)  # Until the end of the program.
    flash(port, out, {SLOT_B: out / "player.bin", OTADATA: start_next("b")})
    finished, text = log_until(port, f"{DONE}|{RESTART}", timeout=TIMEOUT)
    (out / "log.txt").write_text(text)
    flash(port, out, {OTADATA: start_next("a")})
    back, _ = log_until(port, BACK, timeout=30)

    results = [line.strip() for line in text.splitlines() if re.match(r"(ok  |FAIL|info) ", line)]
    print("\n".join(results))
    failed = sum(line.startswith("FAIL") for line in results)
    if not re.search(DONE, text):
        why = [line.strip() for line in text.splitlines()
               if re.match(r"(abort\(\)|Guru|Backtrace|rst:|E \()", line.strip())]
        print("FAIL " + ("the device restarted by itself:" if finished else
                         f"the device did not finish in {TIMEOUT} s"))
        print("\n".join(why[-6:]))
        failed += 1
    if not back:
        print("FAIL slot A did not start again")
        failed += 1
    print(f"{failed} failed, whole log in {out / 'log.txt'}")
    device.close()
    sys.exit(min(failed, 1))


main()
