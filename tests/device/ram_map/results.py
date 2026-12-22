"""Read the probe's lines and decide each range again from the raw values.

    python3 results.py LOG
"""
import re
import sys
from pathlib import Path

RANGES = ("sram0", "low", "rom-stack", "high")
# Cache phase: instruction and data cache size in KiB.
MODES = {"set": (16, 32), "switch-up": (32, 64), "switch-back": (16, 32), "data64": (16, 64),
         "data64-back": (16, 32), "instr32": (32, 32), "instr32-back": (16, 32)}
# Work phase: lines of the data cache at that time.
WORK = {"work-a": 1024, "work-b": 1024, "data64": 2048, "instr32": 1024, "restored": 1024}


def expected():
    """Every line but the `stage` ones, in order."""
    def row(tag, phase=None, r=None, kind=None):
        return (tag, phase, r, kind)

    def stress(phase):
        return [row("stress", phase, r) for r in RANGES]

    out = [row("chip"), row("spi"), row("left"), row("own"), row("cache", "set"), row("flash")]
    out += [row("mem", r=r, kind=k) for r in RANGES for k in range(3)]
    out += [row("alias"), row("funcs")]
    out += stress("filled") + [row("work", "work-a")] + stress("worked")
    out += [row("work", "work-b")] + stress("inverted")
    out += [row("time", "data"), row("time", "instr")]
    out += [row("cache", "switch-up"), row("cache", "switch-back")] + stress("switch")
    for control in ("data64", "instr32"):
        out += [row("cache", control), row("work", control), row("cache", control + "-back")]
        out += stress(control)
    out += [row("work", "restored")] + stress("restored")
    return out + [row("self"), row("verdict")]


class Bad(ValueError):
    pass


def parse(data):
    """The lines of one complete run, as dicts, without the `stage` lines."""
    text = data.decode("ascii", errors="replace") if isinstance(data, bytes) else data
    start = text.rfind("@ram-map\n")
    if start < 0:
        raise Bad("no @ram-map line")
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
            text_value = key in ("phase", "r", "what", "at", "reason") or match[2] == "verdict"
            if not text_value and not re.fullmatch("[0-9a-f]{8}", value):
                raise Bad(f"unreadable value in {line!r}")
            row[key] = value if text_value else int(value, 16)
        if row["tag"] == "abort":
            raise Bad(f"the probe stopped: {row.get('reason')} after {last_stage}")
        if row["tag"] == "stage":
            last_stage = row.get("at")
        else:
            rows.append(row)
    else:
        raise Bad(f"truncated run, last step: {last_stage}")
    keys = [(r["tag"], r.get("phase", r.get("what")), r.get("r"), r.get("kind")) for r in rows]
    want = expected()
    if keys != want:
        missing = [k for k in want if k not in keys]
        raise Bad(f"missing lines {missing[:4]}" if missing else "lines out of order or repeated")
    return rows


def judge(rows):
    """Range name to "passed" or a list of reasons."""
    def all_of(tag, phase=None):
        return [r for r in rows if r["tag"] == tag and (phase is None or r.get("phase") == phase)]

    def one(tag, phase=None):
        return all_of(tag, phase)[0]

    common = []
    if one("own")["overlap"]:
        common.append("the probe overlaps a range")
    if one("self")["before"] != one("self")["after"]:
        common.append("the probe's own code or constants changed")
    for row in all_of("cache"):
        d, i = row["dctrl"], row["ictrl"]
        mode = (32 if i & 4 else 16, 64 if d & 4 else 32)
        # Enabled, 32-byte lines.
        if mode != MODES[row["phase"]] or not d & 1 or not i & 1 or d >> 3 & 3 != 1 or not i & 8:
            common.append(f"cache mode wrong in {row['phase']}")
    for row in all_of("work"):
        phase = row["phase"]
        if (row["dmiss"] < 4 * WORK[phase] or not row["preloads"] or
                row["done"] != row["preloads"] or row["refused"]):
            common.append(f"too little cache work in {phase}")

    def errors(phase, name):
        return next(r["errors"] for r in all_of("stress", phase) if r["r"] == name)

    if not errors("data64", "high"):
        common.append("the data cache control damaged nothing: the check proves little")

    verdict = {}
    for name in RANGES:
        why = list(common)
        if any(r["errors"] for r in all_of("mem") if r["r"] == name):
            why.append("memory test")
        if name == "low" and one("alias")["errors"]:
            why.append("alias")
        for phase in ("filled", "worked", "inverted", "switch", "restored"):
            if errors(phase, name):
                why.append(f"changed: {phase}")
        for control, target in (("data64", "high"), ("instr32", "sram0")):
            if name == target and not errors(control, name):
                why.append(f"its control {control} damaged nothing")
            if name != target and errors(control, name):
                why.append(f"changed by the other control, {control}")
        verdict[name] = why or "passed"
    device = one("verdict")
    for name in RANGES:
        said = device.get(name)
        if said != ("passed" if verdict[name] == "passed" else "failed"):
            why = [] if verdict[name] == "passed" else verdict[name]
            verdict[name] = why + [f"the probe said {said}, the host disagrees"]
    return verdict


def report(data):
    """Print the verdict. Raise if a range did not pass."""
    rows = parse(data)
    for row in rows:
        if row["tag"] == "funcs" and not row["enough"]:
            print(f"Too few empty functions to fill the instruction cache by calls alone "
                  f"({row['found']} found, {row['sets16']} of 64 sets): the preload carries it")
        if row["tag"] == "time":
            print(f"{row['what']}: {row['n']} samples, cold median {row['cmed']} max {row['cmax']}, "
                  f"warm median {row['wmed']} max {row['wmax']}, empty {row['base']} cycles")
        if row["tag"] == "chip":
            print(f"CPU {row['mhz']} MHz in download mode, reset reason {row['reset']}")
        if row["tag"] == "spi":
            print(f"SPI0 clock {row['clock']:08x} core clock select {row['coreclk'] & 3}")
    verdict = judge(rows)
    for name, why in verdict.items():
        print(f"{name}: " + ("passed" if why == "passed" else "failed: " + "; ".join(why)))
    if any(why != "passed" for why in verdict.values()):
        raise RuntimeError("Not every range passed")


if __name__ == "__main__":
    try:
        report(Path(sys.argv[1]).read_bytes())
    except (Bad, RuntimeError) as error:
        sys.exit(str(error))
