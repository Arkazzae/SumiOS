"""Breaks the switch to a faster flash on purpose and expects its test to fail
for each change. The sources are copied to a temporary folder, so the working
tree is never changed.

    python3 targets/s3/tests/flash_mutants.py build/host/ram [--say]

--say also prints the first line that each change made the test say.
"""
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[3]
CC = os.environ.get("CC", "cc")
FLAGS = ["-std=c17", "-D_DEFAULT_SOURCE", "-O1", "-g", "-Wall", "-Wextra", "-Werror",
         "-Wno-unused-function", "-Wno-unused-variable", "-Wno-unused-but-set-variable",
         "-fsanitize=address,undefined", "-fno-sanitize-recover=undefined", f"-I{ROOT}/tests"]
FILES = ("flash_speed.c", "flash_speed.h", "flash.c", "flash.h", "ram_data.h", "runtime.c", "vendor/on.h",
         "update/official.h", "tests/test_flash_speed.c")

CLOCK = "    change(t, CLOCK, ~0u, UNDIVIDED);\n"
PLAN = "    bool quad = setting == S3_FLASH_QIO_80;\n"
KEPT = "    if (why != S3_SPEED_KEPT)\n        take_back(t);\n"
ROUND = "why = !s3_flash_speed_round(t, false) ? S3_SPEED_DIFFERS : "
COMPARE = "        for (unsigned j = 0; j < WORDS; ++j) {\n"
MUTANTS = [
    # The check.
    ("a difference is ignored", ROUND, "why = !s3_flash_speed_round(t, false) ? why : "),
    ("only the last round counts", ROUND,
     "why = !s3_flash_speed_round(t, false) && i == ROUNDS - 1 ? S3_SPEED_DIFFERS : "),
    ("the last round is not made", "i < ROUNDS; ++i", "i < ROUNDS - 1; ++i"),
    ("the last line is not read", "i < t->lines; ++i)\n" + COMPARE, "i + 1 < t->lines; ++i)\n" + COMPARE),
    ("the last word is not compared", COMPARE, COMPARE.replace("WORDS", "WORDS - 1")),
    ("differences cancel out", "wrong |= word", "wrong = word"),
    ("the cache is not emptied between rounds", "    disable_d();\n    return !wrong;", "    return !wrong;"),
    ("a cache that answers by itself passes", "t->last < t->least ? S3_SPEED_NOT_READ : why", "why"),
    ("not tried at the old speed first", "    if (!good)\n        return S3_SPEED_UNSURE;", "    (void)good;"),
    # The way back.
    ("stays fast after a failure", KEPT, ""),
    ("the clock comes down last", "for (unsigned i = t->changes; i--;)", "for (unsigned i = 0; i < t->changes; ++i)"),
    ("one register is not put back", "for (unsigned i = t->changes; i--;)", "for (unsigned i = t->changes; --i;)"),
    ("told as fast after a failure", "        if (t.why == S3_SPEED_KEPT)\n    ", ""),
    # The registers and their order.
    ("the clock goes up first", PLAN, PLAN + CLOCK),
    ("written with a cache on", "uint32_t i = disable_i(), d = disable_d();", "uint32_t i = 0, d = disable_d();"),
    ("a register is not read back", "        held = rd(t->change[i].at) == t->change[i].new;\n", ""),
    ("the controller is not waited for", "    bool held = idle();", "    bool held = true;"),
    ("wrong count of clocks before the data", "change(t, USER1, DUMMY, 5);", "change(t, USER1, DUMMY, 3);"),
    ("command of two lines", "change(t, USER2, COMMAND, 0xEB);", "change(t, USER2, COMMAND, 0xBB);"),
    ("mode bits not driven", "change(t, CTRL, MODES, QIO);", "change(t, CTRL, MODES | DRIVEN, QIO);"),
    ("inputs still by the matrix", "        change(t, HD_IN, BY_MATRIX, 0);\n", ""),
    ("pads still GPIO", "DRIVE | (pad < PAD_CS ? FUNCTION : 0)", "DRIVE"),
    ("pads that do not listen", "(pad < PAD_CS ? INPUT : 0)", "0"),
    ("the ROM's own controller is changed too", CLOCK, "    change(t, 0x60002014, ~0u, UNDIVIDED);\n" + CLOCK),
    ("the driver strength stays", "change(t, pad, DRIVE | (pad < PAD_CS ? FUNCTION : 0), DRIVE_1 | ",
     "change(t, pad, (pad < PAD_CS ? FUNCTION : 0), "),
    ("a trial that never ran passes", "        if (!switch_moved(&t)) {\n            s->why = S3_SPEED_NOT_MOVED;",
     "        t.why = 0;\n        if (!switch_moved(&t) && !t.lines) {\n            s->why = S3_SPEED_NOT_MOVED;"),
    # Two lines after four.
    ("no second try", "        setting = S3_FLASH_DIO_80;\n    }", "        break;\n    }"),
    ("two lines without a check", "        setting = S3_FLASH_DIO_80;\n    }",
     "        s->setting = S3_FLASH_DIO_80;\n        s->why = 0;\n        break;\n    }"),
    ("two lines on top of the registers for four", "        if (!is_back(&t)) {", "        if (0) {"),
    ("nobody says that four lines failed", "        s->quad = (uint8_t)t.why;\n", ""),
    ("the line leaves it out", "(uint32_t)s->quad << 12 | ", ""),
    ("the clock stays up for the second try", KEPT,
     "    if (why != S3_SPEED_KEPT) {\n        take_back(t);\n        if (t->changes > 6)\n            wr(CLOCK, UNDIVIDED);\n    }\n"),
    ("a second try where even the first reads differ", "t.why == S3_SPEED_UNSURE || ", ""),
    # Who may.
    ("four lines without the chip's switch", " || !(s->status & QUAD_ON)", ""),
    ("four lines without an answer", " || s->status == 0xff", ""),
    ("four lines on any chip", "!known(s->id) || ", ""),
    ("every chip of that maker", "(maker == 0x20 && type == 0x40)", "maker == 0x20"),
    ("no quad, no 80 MHz either", "== 0xff))\n        setting = S3_FLASH_DIO_80;", "== 0xff))\n        setting = S3_FLASH_AS_FOUND;"),
    ("a write to the status register", "rom_flash_status(&t->status, READ_STATUS_2);", "rom_flash_status(&t->status, 0x31);"),
    ("the crystal is fast enough", "mhz < 80 || ", "mhz < 40 || "),
    ("another core clock", " || rd(CORE_CLOCK) & 3", ""),
    ("eight lines", "rd(FUSE_TYPE) & EIGHT_LINES || ", ""),
    ("pads elsewhere", " || rd(FUSE_PADS + 4) & 0xfffff", ""),
    ("whatever the ROM left", "(rd(CTRL) & (MODES | DRIVEN)) != (DIO | DRIVEN) || ", ""),
    # The lines.
    ("read outside the image", "far + 32 <= bytes", "far <= bytes * 2"),
    ("two pairs of lines never change against each other", "0x3c, 0x3c, 0x3c, 0x3c, 0xc3, 0xc3, 0xc3, 0xc3",
     "0x5a, 0x5a, 0x5a, 0x5a, 0xa5, 0xa5, 0xa5, 0xa5"),
    ("no lines beside those with one bit set", "        if (far >= 128)\n", "        if (far >= 1u << 30)\n"),
    # The place in the start.
    ("before the CPU clock", "    unsigned mhz = s3_clock_start();\n",
     "    unsigned mhz = 240;\n    s3_flash_speed_t flash = {0};\n    s3_flash_speed_start(&flash, mhz);\n    mhz = s3_clock_start();\n"),
    ("never called", "    s3_flash_speed_start(&flash, mhz);\n", ""),
]
# Behind the switch: a write that a cache can get in between.
FLASH = [("a write with the caches on", "flash.c",
          "    uint32_t i = alone_i(), d = disable_d();\n    int result = rom_write(BASE + offset, data, size);",
          "    uint32_t i = 0, d = 0;\n    int result = rom_write(BASE + offset, data, size);")]


def run(folder, plan):
    """What the test says, None when it does not build, "" when it passes."""
    program = folder / "test"
    built = subprocess.run([CC, *FLAGS, f"-I{plan}", str(folder / "targets/s3/tests/test_flash_speed.c"),
                            "-o", str(program)], capture_output=True, text=True)
    if built.returncode:
        print(built.stderr)
        return None
    try:
        done = subprocess.run([str(program)], cwd=folder, capture_output=True, text=True, timeout=60)
    except subprocess.TimeoutExpired:
        return "it does not end"
    if not done.returncode:
        return ""
    return next((line for line in (done.stdout + done.stderr).splitlines() if line.strip()), "it stops")


def main():
    plan, say = Path(sys.argv[1]).resolve(), "--say" in sys.argv
    bad, mutants = 0, [(what, "runtime.c" if "s3_clock_start" in old or "start(&flash" in old else "flash_speed.c", old, new)
                       for what, old, new in MUTANTS] + FLASH
    with tempfile.TemporaryDirectory(prefix="sumi-flash-") as work:
        work = Path(work)
        base = work / "targets/s3"
        for name in FILES:
            (base / name).parent.mkdir(parents=True, exist_ok=True)
            shutil.copyfile(ROOT / "targets/s3" / name, base / name)
        if run(work, plan) != "":
            sys.exit("The test fails without a change")
        for what, name, old, new in mutants:
            source = (ROOT / "targets/s3" / name).read_text()
            if source.count(old) != 1:
                print(f"STALE  {what}: found {source.count(old)} times")
                bad += 1
                continue
            (base / name).write_text(source.replace(old, new))
            said = run(work, plan)
            (base / name).write_text(source)
            if not said:
                print(f"{'MISSED' if said == '' else 'BROKEN'}  {what}")
                bad += 1
            elif say:
                print(f"{what}: {said}")
    print(f"{len(mutants) - bad} of {len(mutants)} changes to the flash speed were noticed")
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())
