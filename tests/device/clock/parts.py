"""Judge the reads of parts.c at 40 MHz and at full speed. The rule was
written before the first run. See README.md.

    python3 parts.py LOG
    python3 parts.py --image ELF    # what the image must not contain
"""
import argparse
from pathlib import Path
import subprocess
import sys

from results import Bad, read

# The least there can be: 200 times three register reads of four bytes, nine
# bits each, 10 us a bit.
BUS_US = 200 * 3 * 36 * 10
FORBIDDEN = ("sd_write", "blocks_write", "rom_write", "rom_erase_sector", "s3_speaker", "s3_i2s")


def expected():
    part = lambda at: [("bus", at), ("card", at), ("flash", at), ("flash", at), ("random", at)]
    return [("chip", None), *part("slow"), ("switch", None), *part("fast"), ("flash", "wire"), ("flash", "wire")]


def parse(data):
    rows = [r for r in read(data, "@parts") if r["tag"] != "stage"]
    keys = [(r["tag"], r["at"]) for r in rows]
    if len(keys) < len(expected()) and ("switch", None) in keys:
        raise Bad(f"the clock start ended at {next(r for r in rows if r['tag'] == 'switch')['mhz']} MHz")
    if keys != expected():
        raise Bad("lines out of order, missing or repeated")
    return rows


def judge(rows):
    wrong = []

    def check(good, text):
        if not good:
            wrong.append(text)

    def pair(tag):
        return [next(r for r in rows if r["tag"] == tag and r["at"] == at) for at in ("slow", "fast")]

    check(rows[0]["mhz"] == 40, "start: not the 40 MHz of download mode")
    switch = next(r for r in rows if r["tag"] == "switch")
    check(switch["mhz"] == 240 and switch["sysclk"] & 0xFFF == 0x400 and switch["period"] & 7 == 6,
          "the clock did not start")
    for row in pair("bus"):
        check(row["keys"] == 1, f"{row['at']}: the keyboard did not take its settings")
        check(not row["bad"], f"{row['at']}: {row['bad']} of 200 rounds on the bus failed or changed")
        check(row["codec"] == 0x8311 and row["sensor"] == 0x24,
              f"{row['at']}: codec {row['codec']:04x}, sensor {row['sensor']:02x}")
        check(BUS_US <= row["us"] <= BUS_US * 2, f"{row['at']}: the bus took {row['us']} us")
    slow, fast = pair("card")
    if slow["sectors"] or fast["sectors"]:
        check(slow["sectors"] == fast["sectors"], "the card has another size at full speed")
        for row in (slow, fast):
            check(not row["bad"], f"{row['at']}: {row['bad']} sectors not read")
            # 4096 bits at 10 MHz each, whatever the CPU does.
            check(row["us"] >= 512 * 409, f"{row['at']}: the card was read faster than its clock")
        check((slow["d0"], slow["d1"]) == (fast["d0"], fast["d1"]), "the card reads differently")
    flash = [r for r in rows if r["tag"] == "flash"]
    check(len({(r["d0"], r["d1"]) for r in flash}) == 1, "the flash reads differently")
    check(not any(r["bad"] for r in flash), "the ROM could not read the flash")
    for row in flash:
        if row["at"] == "wire":
            check(row["clock"] == 0x10001, "the flash clock was not set")
            before = next(r for r in flash if r["at"] == "fast" and r["cache"] == row["cache"])
            check(row["us"] < before["us"], "the flash is not faster at half the divider")
    for row in pair("random"):
        check(row["good"] and row["differ"], f"{row['at']}: no entropy")
    return wrong


def report(data):
    rows = parse(data)
    for row in rows:
        fields = " ".join(f"{k}={v}" if k in ("us", "sectors", "bad", "mhz") else f"{k}={v:x}"
                          for k, v in row.items() if k not in ("tag", "at"))
        print(f"{row['tag']:7}{row['at'] or '':5} {fields}")
    if not any(r["tag"] == "card" and r["sectors"] for r in rows):
        print("no card: its reads were not checked")
    wrong = judge(rows)
    print("PASSED" if not wrong else "FAILED:\n  " + "\n  ".join(wrong))
    if wrong:
        raise RuntimeError("The parts did not pass")


def image(path):
    """No way to write to the card or the flash, and nothing that sounds."""
    symbols = subprocess.run(["xtensa-esp32s3-elf-nm", path], check=True, capture_output=True, text=True).stdout
    names = {line.split()[-1] for line in symbols.splitlines()}
    if "blocks_read" not in names:
        sys.exit("the symbol table shows no card reader: the check saw nothing")
    if found := [n for n in sorted(names) if n.startswith(FORBIDDEN)]:
        sys.exit("must not be in the image: " + ", ".join(found))
    print("contents ok")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--image", action="store_true")
    parser.add_argument("path")
    args = parser.parse_args()
    try:
        image(args.path) if args.image else report(Path(args.path).read_bytes())
    except (Bad, RuntimeError) as error:
        sys.exit(str(error))
