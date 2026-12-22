"""Read the probe's lines and decide pass or fail from the raw values.

    python3 results.py [--fast] LOG
"""
import re
import sys
from pathlib import Path

POINTS = ("tl", "tr", "bl", "br", "mid")
LOST = 2  # S3_DISPLAY_LOST, the answer to a DMA clock that went off
TRIVIAL_US = (13000, 16000)  # 240 x 136 x 16 bits at 40 MHz are 13,056 us
CPU_US = 26000  # at least: 240 x 136 x 16 bits at 20 MHz are 26,112 us
CPU_PERCENT = 105  # at most, of s3_panel_draw at the same clock: 135 rows and no window
BY_CPU = 20  # pictures timed by the CPU, and by s3_panel_draw
WINDOW_US = 250  # two readings of the scan line and three commands
LINE_US = (46.0, 52.0)  # 16,812 us / 344 lines
TEXT_KEYS = ("phase", "at", "what", "when", "reason")


# Bits of SPI_DMA_INT_RAW and of the channel's OUT_INT_RAW.
SPI_BITS = {1: "DMA out FIFO empty", 12: "transfer done", 18: "TX FIFO read empty"}
DMA_BITS = {0: "done", 1: "EOF", 2: "descriptor error", 3: "total EOF"}


def bits(value, names):
    set_bits = [f"{n} {names.get(n, '?')}" for n in range(32) if value >> n & 1]
    return f"{value:08x} ({', '.join(set_bits) or 'none'})"


class Bad(ValueError):
    pass


def parse(data):
    """The lines of one complete run, as dicts, without the `stage` lines."""
    text = data.decode("ascii", errors="replace") if isinstance(data, bytes) else data
    start = text.rfind("@display\n")
    if start < 0:
        raise Bad("no @display line")
    rows, total = [], 0
    last_stage = "start"
    for line in text[start:].split("\n")[1:-1]:  # the last piece is unterminated or empty
        line = line.rstrip("\r")
        end = re.fullmatch(r"@done lines=([0-9a-f]{8})", line)
        if end:
            if int(end[1], 16) != total:
                raise Bad(f"{total} lines received, {int(end[1], 16)} sent")
            break
        match = re.fullmatch(r"#([0-9a-f]{2}) (\w+)((?: [\w-]+=[\w-]+)*)", line)
        if not match:
            raise Bad(f"unreadable line {line!r}")
        if int(match[1], 16) != total:
            raise Bad(f"line {total:02x} is missing")
        total += 1
        row = {"tag": match[2]}
        for field in match[3].split():
            key, value = field.split("=")
            if key in TEXT_KEYS:
                row[key] = value
            elif re.fullmatch("[0-9a-f]{8}", value):
                row[key] = int(value, 16)
            else:
                raise Bad(f"unreadable value in {line!r}")
        if row["tag"] == "abort":
            raise Bad(f"the probe stopped: {row.get('reason')} after {last_stage}")
        if row["tag"] == "stage":
            last_stage = row.get("at")
        else:
            rows.append(row)
    else:
        raise Bad(f"truncated run, last step: {last_stage}")
    return rows


def judge(rows, mhz=40):
    """The reasons to fail. Empty means passed. The probe counts cycles, `mhz`
    a microsecond: 40 in download mode, 240 after the clock start."""
    why = []

    def all_of(tag, **match):
        return [r for r in rows if r["tag"] == tag and all(r.get(k) == v for k, v in match.items())]

    def exactly(tag, count, **match):
        found = all_of(tag, **match)
        if len(found) != count:
            why.append(f"{len(found)} {tag} lines {match or ''} instead of {count}".replace("  ", " "))
        return found

    for row in exactly("chip", 1):
        if row["mhz"] != mhz:
            why.append(f"the CPU runs at {row['mhz']} MHz")

    panel = exactly("panel", 3)
    for row, madctl in zip(panel, (0x6c, 0x48, 0x6c)):
        if row["id"] != 0x8181b3 or row["madctl"] != madctl:
            why.append(f"panel {row['id']:06x} MADCTL {row['madctl']:02x}, want 8181b3 {madctl:02x}")

    def pixels(phase):
        return {r["at"]: r["raw"] for r in exactly("pixel", len(POINTS), phase=phase)}

    reference = pixels("reference")
    if reference:
        if reference.get("tl") != 0xfcfcfc or reference.get("mid") != 0:
            why.append("the reference picture does not read back as white and black")
        if len({reference.get(p) for p in POINTS}) != len(POINTS):
            why.append("the reference corners do not differ: RAMRD proves nothing")
    for phase in ("strips", "recovered", "cpu"):
        got = pixels(phase)
        for point in POINTS:
            if point in got and got[point] != reference.get(point):
                why.append(f"{phase}: {point} reads {got[point]:06x}, "
                           f"s3_panel_draw left {reference.get(point, 0):06x}")
    for row in exactly("corners", 1):
        if row["errors"]:
            why.append(f"the first picture in strips failed, error {row['error']:x}")

    for row in exactly("part", 1):
        if (row["errors"] or row["before"] or row["after"] or row["first"] != 0xfcfcfc
                or row["last"] != 0xfcfcfc):
            why.append("a part of the picture did not land in its own columns")

    for row in exactly("scan", 1):
        if row["bad"] or row["min"] > row["max"] or row["max"] - row["min"] < 200:
            why.append(f"scan line: {row['bad']} impossible values, {row['min']} to {row['max']}")
    rates = all_of("rate")
    if not rates:
        why.append("no scan line rate")
    for row in rates:
        us = row["cycles"] / mhz / row["lines"] if row["lines"] else 0
        if not LINE_US[0] <= us <= LINE_US[1]:
            why.append(f"a scan line takes {us:.1f} us, sweep.c expects 48.9")

    for what in ("trivial", "real"):
        for row in exactly("time", 3, what=what):
            name = f"{what} with {row['strips']} strips"
            if row["errors"]:
                why.append(f"{name}: error {row['error']:x}")
                continue
            if row["n"] != 60:
                why.append(f"{name}: {row['n']} pictures instead of 60")
                continue
            average = row["total"] / row["n"] / mhz
            if what == "trivial" and not TRIVIAL_US[0] <= average <= TRIVIAL_US[1]:
                why.append(f"{name}: {average:.0f} us a picture, outside {TRIVIAL_US}")
            if row["window"] / mhz > WINDOW_US:
                why.append(f"{name}: window took {row['window'] / mhz:.0f} us")

    idle = exactly("loss", 1, when="idle")
    for row in idle:
        if row["errors"]:
            why.append(f"a DMA clock switched off between pictures was not survived, error {row['error']:x}")
    for row in exactly("loss", 1, when="flight"):
        if row["errors"] != 1 or row["error"] != LOST or row["us"] > 12000:
            why.append(f"a DMA clock switched off under a strip: failed={row['errors']} "
                       f"error {row['error']:x} after {row['us']} us")
    for row in exactly("loss", 1, when="after"):
        if row["errors"]:
            why.append(f"no picture after the loss, error {row['error']:x}")

    # Everything before the last stage is about the DMA, also if the driver
    # changed late.
    exactly("way", 1, at="first")
    last = exactly("way", 1, at="last")
    if last:
        before = rows[:next(i for i, r in enumerate(rows) if r is last[0]) + 1]
        early = [r["at"] for r in before if r["tag"] == "way" and r["cpu"]]
        if early:
            why.append(f"the DMA's way was left before the last stage ({', '.join(early)})")

    for row in exactly("cpu", 1):
        for key, want, reason in (
                ("lost1", LOST, "the first loss was not reported as LOST"),
                ("again1", 1, "s3_display_again refused after one loss"),
                ("early", 0, "one loss was enough for the CPU's way"),
                ("lost2", LOST, "the second loss was not reported as LOST"),
                ("again2", 1, "s3_display_again refused after two losses"),
                ("bycpu", 1, "two losses did not lead to the CPU's way"),
                ("errors", 0, "the first picture by the CPU failed")):
            if row[key] != want:
                why.append(f"{reason} ({key}={row[key]:x})")
    draw = None
    for row in exactly("time", 1, what="draw"):
        if row["errors"]:
            why.append(f"s3_panel_draw: {row['errors']} errors")
        elif row["n"] != BY_CPU:
            why.append(f"s3_panel_draw: {row['n']} pictures instead of {BY_CPU}")
        else:
            draw = row
    for row in exactly("time", 1, what="cpu"):
        average = row["total"] / row["n"] / mhz if row["n"] else 0
        if row["errors"]:
            why.append(f"by the CPU: error {row['error']:x}")
        elif row["n"] != BY_CPU:
            why.append(f"by the CPU: {row['n']} pictures instead of {BY_CPU}")
        elif average < CPU_US:
            why.append(f"by the CPU: {average:.0f} us a picture, faster than the wire")
        elif draw and row["total"] * 100 > draw["total"] * CPU_PERCENT:
            why.append(f"by the CPU: {row['total'] / draw['total']:.3f} times s3_panel_draw")
    return why


def report(data, mhz=40):
    """Print the numbers and the verdict. Raise if it did not pass."""
    rows = parse(data)
    for row in rows:
        if row["tag"] == "scan":
            print(f"scan line read: {row['read'] / mhz:.1f} us, longest {row['longest'] / mhz:.1f} us, "
                  f"lines {row['min']} to {row['max']}, {row['ones']} of {row['n']} in the pause")
        if row["tag"] == "time" and row["what"] in ("draw", "cpu") and row["n"]:
            name = "s3_panel_draw" if row["what"] == "draw" else "by the CPU"
            print(f"{name}: {row['total'] / row['n'] / mhz:.0f} us a picture "
                  f"(longest {row['longest'] / mhz:.0f}), {row['n']} pictures, errors {row['errors']}")
        elif row["tag"] == "time" and row["n"]:
            n = row["n"]
            print(f"{row['what']}, {row['strips']} strips: {row['total'] / n / mhz:.0f} us a picture "
                  f"(longest {row['longest'] / mhz:.0f}), waiting for strips {row['waited'] / n / mhz:.0f} us, "
                  f"composing {row['composed'] / n / mhz:.0f} us, for the refresh "
                  f"{row['refresh'] / n / mhz:.0f} us, window at once {row['atonce']}/{n}, "
                  f"window call {row['window'] / mhz:.0f} us, errors {row['errors']}")
        if row["tag"] == "int":
            print(f"  after {row['what']}: SPI_DMA_INT_RAW {row['spi']:08x}, OUT_INT_RAW {row['dma']:08x}")
        if row["tag"] == "fault":
            print(f"  fault at {row['at']}, code {row['code']:x}, transfer "
                  f"{'still on the wire' if row['wire'] else 'over'}: "
                  f"SPI_DMA_INT_RAW {bits(row['spi'], SPI_BITS)}, OUT_INT_RAW {bits(row['dma'], DMA_BITS)}")
        if row["tag"] == "way":
            print(f"way, {row['at']}: {'CPU' if row['cpu'] else 'DMA'}")
        if row["tag"] == "loss":
            print(f"DMA clock off, {row['when']}: errors {row['errors']}, code {row['error']:x}, "
                  f"{row['us']} us")
    timed = {r["what"]: r["total"] / r["n"] for r in rows if r["tag"] == "time" and r["n"]}
    if "draw" in timed and "cpu" in timed:
        print(f"by the CPU / s3_panel_draw: {timed['cpu'] / timed['draw']:.3f}")
    why = judge(rows, mhz)
    for reason in why:
        print("failed: " + reason)
    if why:
        raise RuntimeError("The display probe did not pass")
    print("passed")


if __name__ == "__main__":
    try:
        report(Path(sys.argv[-1]).read_bytes(), 240 if "--fast" in sys.argv else 40)
    except (Bad, RuntimeError) as error:
        sys.exit(str(error))
