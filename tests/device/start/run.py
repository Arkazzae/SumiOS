"""Times the start of SumiOS from a restart to its first picture, with images of three sizes.

Needs a device with SumiOS in slot A and the ESP-IDF environment:
    python tests/device/start/run.py /dev/ttyACM0
It overwrites slot B and leaves slot A running. The test restarts the device five times for each
size and stops each start at its first picture, before the screens touch the settings. Its image
refuses every write and erase of a partition, and one that was tried fails the test. The backlight
stays off and the sound chip is never switched on.
"""

import re
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parent))
from device import OTADATA, ROOT, SLOT_B, build, claim, flash, log_until, partition, start_next

PADS = [0, 480, 960]  # KB of unused constants. 1 MB more would not fit the slot.
DONE = r"start: done, \d+ rounds"
BACK = r"from system_a,"
TIMEOUT = 60
MB = 1 << 20


def mean_ms(lines, point):
    """The mean of a step in the lines of one image, None when it is missing."""
    for line in lines:
        match = re.match(rf"info start {re.escape(point)}: mean ([\d.]+) ms", line)
        if match:
            return float(match[1])
    return None


def printed(text):
    """Bytes and lines the device printed per start: those between two banners of the ROM, after
    the first start, which came from the USB port."""
    starts = text.split("ESP-ROM:")[2:-1]
    if not starts:
        return "no whole start in the log"
    size = sum(len(s.encode()) for s in starts) // len(starts)
    lines = sum(s.count("\n") for s in starts) // len(starts)
    return f"{size} bytes in {lines} lines printed per start"


def slope(sizes, times):
    """Milliseconds per MB of image, by least squares."""
    n = len(sizes)
    mx, my = sum(sizes) / n, sum(times) / n
    var = sum((x - mx) ** 2 for x in sizes)
    return sum((x - mx) * (y - my) for x, y in zip(sizes, times)) / var if var else 0.0


def main():
    port = sys.argv[1]
    outs = {pad: ROOT / "build" / f"start-{pad}" for pad in PADS}
    for pad, out in outs.items():
        build(HERE, out, f"-DSTART_PAD_KB={pad}")
        size, room = (out / "start.bin").stat().st_size, partition("system_b")[1]
        if size > room:  # Written as it is, it would run over what follows the slot.
            sys.exit(f"the image with {pad} KB of padding is {size} bytes, the slot holds {room}")
    device = claim(port)  # Until the end of the program.
    failed, results = 0, {}
    for pad, out in outs.items():
        image = out / "start.bin"
        flash(port, out, {SLOT_B: image, OTADATA: start_next("b")})
        finished, text = log_until(port, DONE, timeout=TIMEOUT)
        (out / "log.txt").write_text(text)
        lines = [line.strip() for line in text.splitlines() if line.startswith("info ")]
        refused = sorted({line.strip() for line in text.splitlines() if line.startswith("FAIL ")})
        size = image.stat().st_size
        print(f"info start image: {size} bytes, {pad} KB of it padding")
        print("\n".join(lines))
        print(f"info start log: {printed(text)}")
        if refused:
            print("\n".join(refused))
            failed += 1
        elif not finished:
            print(f"FAIL the device did not finish in {TIMEOUT} s, log in {out / 'log.txt'}")
            failed += 1
        else:
            results[size] = lines
    flash(port, outs[PADS[0]], {OTADATA: start_next("a")})
    back, _ = log_until(port, BACK, timeout=30)
    if not back:
        print("FAIL slot A did not start again")
        failed += 1

    if len(results) == len(PADS):
        sizes = [size / MB for size in results]
        for point in ["app entry", "app_main", "picture sent"]:
            times = [mean_ms(lines, point) for lines in results.values()]
            if None in times:
                continue
            print(f"info start per MB, {point}: {slope(sizes, times):.1f} ms per MB of image, "
                  f"{times[0]:.1f} ms at {sizes[0]:.2f} MB")
    print(f"{failed} failed")
    device.close()
    sys.exit(min(failed, 1))


main()
