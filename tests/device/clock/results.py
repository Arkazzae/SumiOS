"""Read the probe's lines and judge the clock start. The rule was written
before the first run. See README.md.

    python3 results.py [--fresh] LOG
"""
import argparse
import hashlib
from pathlib import Path
import re
import struct
import sys

SEEDS = (0x13579BDF, 0xECA86420)
WORK = 64 * 1024
LOOP_MS = 60000
# What the release left at 240 MHz in 47 earlier runs on this board.
CODES = 0x1F1A
SUPPLY = {"r4": 0x9F, "r6": 0x9A}
PLL = {"r2": 0x50, "r3": 0x08, "r4": 0x6B, "r6": 0x73}
STATES = ("start", "fast", "after", "back")


class Bad(Exception):
    pass


def expected(loops):
    """Every line in order."""
    def state(at):
        return [(tag, at) for tag in ("clock", "pll", "supply", "bandgap")]

    return ([("chip", None), *state("start"), ("efuse", None), ("rate", "start"), ("frames", "start"),
             ("answer", None), ("answer", None), ("lower", None), ("switch", None), *state("fast"),
             ("rate", "fast"), ("frames", "fast"), ("again", None)] + [("loop", None)] * loops +
            [*state("after"), ("rate", "after"), ("back", None), ("rate", "back"), ("frames", "back"),
             *state("back")])


def read(data, name):
    """The numbered lines of one complete run after `name`."""
    text = data.decode("ascii", errors="replace")
    start = text.rfind(name + "\n")
    if start < 0:
        raise Bad(f"no {name} line")
    rows = []
    for line in text[start:].split("\n")[1:-1]:
        line = line.rstrip("\r")
        done = re.fullmatch(r"@done lines=([0-9a-f]{8})", line)
        if done:
            if int(done[1], 16) != len(rows):
                raise Bad(f"{len(rows)} lines received, {int(done[1], 16)} sent")
            break
        match = re.fullmatch(r"#([0-9a-f]{2}) (\w+)(?: at=(\w+))?((?: \w+=[0-9a-f]{8})*)", line)
        if not match or int(match[1], 16) != len(rows):
            raise Bad(f"unreadable or missing line before {line!r}")
        row = {key: int(value, 16) for key, value in (f.split("=") for f in match[4].split())}
        rows.append(dict(row, tag=match[2], at=match[3]))
    else:
        raise Bad(f"the run stopped after {len(rows)} lines, the last is {rows[-1]['tag'] if rows else 'none'}")
    return rows


def parse(data):
    rows = read(data, "@clock")
    if rows[-1]["tag"] == "differs":
        raise Bad(f"band-gap trim {rows[-1]['found']:02x} is in force, the eFuse says {rows[-1]['efuse']:02x}: "
                  "nothing was changed")
    keys = [(r["tag"], r["at"]) for r in rows]
    if keys != expected(sum(k == ("loop", None) for k in keys)):
        raise Bad("lines out of order, missing or repeated")
    return rows


def digest(seed):
    """The probe's work in Python: xorshift words through SHA-256."""
    x, words = seed, []
    for _ in range(WORK // 4):
        x ^= x << 13 & 0xFFFFFFFF
        x ^= x >> 17
        x ^= x << 5 & 0xFFFFFFFF
        words.append(x)
    return struct.unpack(">8I", hashlib.sha256(struct.pack(f"<{len(words)}I", *words)).digest())


def megahertz(row, key):
    return row[key] / (row["ticks"] / 16) if row["ticks"] else 0


def reachable(rows):
    """The clock that the start may reach from the state it found, in MHz:
    240 needs regulators that follow their codes and a trimmed band gap."""
    found = {r["tag"]: r for r in rows if r["at"] == "start"}
    follow = found["supply"]["r4"] & found["supply"]["r6"] & 0x80
    trimmed = rows[0]["trims"] or found["bandgap"]["r5"] & 0x40
    return 240 if follow and trimmed else 80


def judge(rows, fresh=False):
    """A list of what is wrong. `fresh`: after a power-on, with no earlier
    firmware, so the state at the start is news and not a condition."""
    wrong = []
    mhz = reachable(rows)

    def check(good, text):
        if not good:
            wrong.append(text)

    def one(tag, at=None):
        return next(r for r in rows if r["tag"] == tag and r["at"] == at)

    def speed(at, cpu, apb):
        row = one("rate", at)
        # Both sides come from the crystal, so only the reading differs.
        for key, want in (("cpu", cpu), ("apb", apb)):
            got = megahertz(row, key)
            check(abs(got - want) <= want * 2e-4, f"{at}: {key} at {got:.3f} MHz, not {want}")

    def by_host(at, cpu):
        row = one("frames", at)
        got = row["cpu"] / row["seen"] / 1000 if row["seen"] else 0
        check(1000 <= row["seen"] <= 1002 and abs(got - cpu) <= cpu * 2e-3,
              f"{at}: {got:.3f} MHz by {row['seen']} frames of the host, not {cpu}")

    def locked(at):
        pll = one("pll", at)
        check(all(pll[k] == v for k, v in PLL.items()) and not pll["r5"] & 0x77 and pll["r9"] & 3 == 3,
              f"{at}: PLL settings")
        check(pll["r8"] & 0xF0 == 0xC0, f"{at}: PLL state {pll['r8']:02x}")

    def full(at):
        clock, supply = one("clock", at), one("supply", at)
        check(clock["sysclk"] & 0xFFF == 0x400 and clock["period"] & 7 == (6 if mhz == 240 else 4),
              f"{at}: clock registers")
        check(clock["conf"] & 12 == 4, f"{at}: the PLL calibration is not held")
        if mhz == 240:
            check(not clock["slaves"] & 0x7E000, f"{at}: regulator slaves off")
            check(all(supply[k] == v for k, v in SUPPLY.items()) and not supply["rd"] & 12,
                  f"{at}: regulator codes")
        else:
            first = one("supply", "start")
            check(all(supply[k] == first[k] for k in ("r4", "r6", "rd")) and
                  clock["slaves"] == one("clock", "start")["slaves"], f"{at}: the supply was touched")
        locked(at)

    chip, efuse, lower = one("chip"), one("efuse"), one("lower")
    check(chip["reset"] == 0x15, f"start: reset {chip['reset']:02x}, not the one by USB")
    check(chip["mhz"] == 40, "start: not the 40 MHz of download mode")
    check(efuse["codes"] == CODES, f"the eFuse record gives {efuse['codes']:04x}, not {CODES:04x}")
    if not fresh:
        check(mhz == 240, "start: no band-gap trim in force, or regulators that do not follow")
        supply = one("supply", "start")
        check(all(supply[k] == v for k, v in SUPPLY.items()), "start: not the release's regulator codes")
        locked("start")
    if not fresh or lower["done"]:
        check(lower["done"] and lower["good"] and lower["rtc"] == 0x9E and lower["digital"] == 0x99,
              "the codes one lower were not seen")
    speed("start", 40, 40)
    by_host("start", 40)
    for row, seed in zip((r for r in rows if r["tag"] == "answer"), SEEDS):
        check(row["seed"] == seed and tuple(row[f"d{i}"] for i in range(8)) == digest(seed),
              f"wrong answer at 40 MHz for {seed:08x}")

    # The build that sets the band gap must show the eFuse value from then on.
    # The other one must not have moved it.
    first = one("bandgap", "start")
    for at in STATES[1:]:
        gap = one("bandgap", at)
        if chip["trims"] and mhz == 240:
            check(gap["r6"] == efuse["bandgap"] and gap["r5"] == first["r5"] | 0x40, f"{at}: band gap not trimmed")
        else:
            check(gap["r6"] == first["r6"] and gap["r5"] == first["r5"], f"{at}: the band gap moved")

    switch, again = one("switch"), one("again")
    check(switch["mhz"] == mhz, f"the clock start ended at {switch['mhz']} MHz, not {mhz}")
    check(switch["ticks"] < 16000 * 10, "the clock start took 10 ms or more")
    before, fast = one("clock", "start"), one("clock", "fast")
    check(before["gate"] == fast["gate"] and before["enable"] == fast["enable"], "analog gates not put back")
    full("fast")
    speed("fast", mhz, 80)
    by_host("fast", mhz)
    check(again["mhz"] == mhz, "the second call ended elsewhere")
    if mhz == 240:
        check(again["cycles"] < 2400, "the second call did something")

    loops = [r for r in rows if r["tag"] == "loop"]
    if mhz == 240:
        check(loops and loops[-1]["ms"] >= LOOP_MS, "the loop is too short")
    for row in loops:
        check(not row["bad"], f"{row['bad']} wrong results after {row['ms']} ms")
        check(row["pll"] < 256 and row["pll"] & 0xF0 == 0xC0, f"PLL state {row['pll']:x} after {row['ms']} ms")
    if loops:
        # Nothing else runs, so each round takes the same cycles, and the
        # rounds fill the time but for a few prints.
        last = loops[-1]
        check(last["most"] <= last["least"] * 1.01, "rounds of different length")
        check(last["least"] * last["rounds"] <= last["ms"] * 240000 * 1.001 and
              last["most"] * last["rounds"] >= last["ms"] * 240000 * 0.98, "the rounds do not fill the time")
    full("after")
    speed("after", mhz, 80)

    back = one("back")
    check(back["good"] and back["mhz"] == 40, "no way back to the crystal")
    check(one("clock", "back")["sysclk"] & 0xFFF == 0, "back: clock registers")
    speed("back", 40, 40)
    by_host("back", 40)
    locked("back")
    return wrong


def table(rows):
    """The registers in each state, with a mark where one changed."""
    for tag in ("clock", "pll", "supply", "bandgap"):
        states = [next(r for r in rows if r["tag"] == tag and r["at"] == at) for at in STATES]
        print(f"{tag:10}" + "".join(f"{at:>10}" for at in STATES))
        for key in states[0]:
            if key in ("tag", "at"):
                continue
            values = [s[key] for s in states]
            print(f"  {key:8}" + "".join(f"{v:>10x}" for v in values) + ("" if len(set(values)) == 1 else "  *"))


def report(data, fresh=False):
    """Print what the run shows. Raise if it did not pass."""
    rows = parse(data)
    table(rows)
    for row in rows:
        if row["tag"] == "rate":
            print(f"{row['at']}: CPU {megahertz(row, 'cpu'):.3f} MHz, APB {megahertz(row, 'apb'):.3f} MHz")
        if row["tag"] == "frames" and row["seen"]:
            print(f"{row['at']}: CPU {row['cpu'] / row['seen'] / 1000:.3f} MHz by the host's frames")
        if row["tag"] == "efuse":
            print("eFuse: " + " ".join(f"{k}={v:x}" for k, v in row.items() if k not in ("tag", "at")))
        if row["tag"] == "switch":
            print(f"clock start: {row['mhz']} MHz after {row['ticks'] / 16:.0f} us")
        if row["tag"] == "loop":
            print(f"{row['ms'] / 1000:.0f} s: {row['rounds']} rounds, {row['bad']} wrong, "
                  f"{row['least']} to {row['most']} cycles, PLL {row['pll']:02x}")
    trim, efuse = (next(r for r in rows if r["tag"] == tag) for tag in ("bandgap", "efuse"))
    forced = "forced" if trim["r5"] >> 6 & 1 else "not forced"
    if loops := [r for r in rows if r["tag"] == "loop"]:
        print(f"{loops[-1]['least'] / WORK:.1f} cycles a byte for pattern, memory and SHA-256")
    if fresh and reachable(rows) == 80:
        print("80 MHz is as far as it may go from this state: no band-gap trim, or regulators that do not follow")
    print(f"band gap: register {trim['r6']:02x} ({forced}), eFuse {efuse['bandgap']:02x}")
    wrong = judge(rows, fresh)
    print("PASSED" if not wrong else "FAILED:\n  " + "\n  ".join(wrong))
    if wrong:
        raise RuntimeError("The clock start did not pass")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--fresh", action="store_true")
    parser.add_argument("log", type=Path)
    args = parser.parse_args()
    try:
        report(args.log.read_bytes(), args.fresh)
    except (Bad, RuntimeError) as error:
        sys.exit(str(error))
