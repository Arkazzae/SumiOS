"""Breaks the clock start on purpose and expects its test to fail for each
change. Most of these are a wrong order that ends in the right registers.
The sources are copied to a temporary folder, so the working tree is never
changed.

    python3 targets/s3/tests/clock_mutants.py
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

HOLD = "    wr(ANALOG_CONF, rd(ANALOG_CONF) & ~(uint32_t)CAL_RUN);\n    wr(ANALOG_CONF, rd(ANALOG_CONF) | CAL_HOLD);\n"
DONE = """    while (!(rd(ANALOG_CONF) & CAL_DONE)) {
        if (++us > LIMIT_US)
            return false;
        wait_us(1);
    }
"""
SOURCE = "        wr(SYSCLK, rd(SYSCLK) | FROM_PLL);\n"
SPEED = "        wr(CPU_PERIOD, (rd(CPU_PERIOD) & ~(uint32_t)PERIOD) | (mhz == 240 ? 2 : 0));\n"
SUPPLY = "    unsigned mhz = supply(code) ? 240 : 80;\n    bool good = pll();\n"
SLAVES = "    wr(RTC_DATE, rd(RTC_DATE) & ~(uint32_t)SLAVES_OFF);\n"
TRIM = "        !set(BAND_GAP, BAND_GAP_CODE, 255, code >> 16) || !set(BAND_GAP, BAND_GAP_FORCE, 64, 64) ||\n"
CRYSTAL = "    wr(SYSCLK, v & ~(uint32_t)DIVIDER);\n"
MUTANTS = [
    ("divider of the ROM kept", "clock.c", CRYSTAL, ""),
    ("the PLL set under the CPU", "clock.c", "    uint32_t v = rd(SYSCLK) & ~(uint32_t)SOURCE;\n    wr(SYSCLK, v);\n",
     "    uint32_t v = rd(SYSCLK);\n"),
    ("goes on when the source does not move", "clock.c", "if (!crystal() || rescue)", "crystal();\n    if (rescue)"),
    ("rescue takes the PLL", "clock.c", "if (!crystal() || rescue)", "if (!crystal())"),
    ("forced off PLL left off", "clock.c",
     "    wr(RTC_OPTIONS, rd(RTC_OPTIONS) & ~(uint32_t)PLL_OFF);\n", ""),
    ("PLL switched off after a failure", "clock.c", "    if (good) {",
     "    if (!good)\n        wr(RTC_OPTIONS, rd(RTC_OPTIONS) | PLL_OFF);\n    if (good) {"),
    ("480 MHz not selected", "clock.c", "    wr(CPU_PERIOD, rd(CPU_PERIOD) | PLL_480);\n", ""),
    ("calibration not opened", "clock.c",
     "    wr(ANALOG_CONF, rd(ANALOG_CONF) & ~(uint32_t)CAL_HOLD);\n    wr(ANALOG_CONF, rd(ANALOG_CONF) | CAL_RUN);\n", ""),
    ("calibration not held after", "clock.c", HOLD, ""),
    ("calibration held before the lock", "clock.c", DONE, HOLD + DONE),
    ("done not waited for", "clock.c", DONE, ""),
    ("no limit for done", "clock.c", DONE, DONE.replace("            return false;\n", "            break;\n")),
    ("lock not looked at", "clock.c", "(state & 0xf0) != PLL_GOOD;) {", "false;) {"),
    ("a range error passes", "clock.c", "(state & 0xf0) != PLL_GOOD", "(state & 0xc0) != PLL_GOOD"),
    ("one setting forgotten", "clock.c", "!set(PLL, 5, 0x77, 0) || ", ""),
    ("whole register taken for a field", "clock.c", "set(PLL, 5, 0x77, 0)", "set(PLL, 5, 0xff, 0)"),
    ("wrong gate", "clock.c", "wr(ANALOG_GATE, ~gate(block));", "wr(ANALOG_GATE, 0);"),
    ("gates not put back", "clock.c", "    wr(ANALOG_GATE, open);\n", ""),
    ("bus enable not put back", "clock.c", "    wr(ANALOG_ENABLE, enable);\n", ""),
    ("source before the speed", "clock.c", SPEED + SOURCE, SOURCE + SPEED),
    ("switched without a PLL", "clock.c", "    if (good) {", "    {"),
    ("stays between two clocks", "clock.c", "        if (now() != mhz)\n            crystal();\n", ""),
    ("answer not read back", "clock.c", "            crystal();\n    }\n    return now();",
     "            crystal();\n        return mhz;\n    }\n    return now();"),
    # The supply.
    ("clock before the supply", "clock.c", SUPPLY + "    wr(ANALOG_GATE, open);\n    wr(ANALOG_ENABLE, enable);\n",
     "    unsigned mhz = code ? 240 : 80;\n    bool good = pll();\n"
     "    if (!good || mhz == 80)\n        supply(code);\n    wr(ANALOG_GATE, open);\n    wr(ANALOG_ENABLE, enable);\n"),
    ("no time for the supply", "clock.c", "    wait_us(40);\n", ""),
    ("slaves before the codes settled", "clock.c", "    wait_us(40);\n" + SLAVES, SLAVES + "    wait_us(40);\n"),
    ("slaves left off", "clock.c", SLAVES, ""),
    ("240 MHz without a record", "clock.c", "    if (!code)\n        return false;\n",
     "    if (!code)\n        return true;\n"),
    ("a guess without a record", "clock.c", "    if (!code)\n        return false;\n",
     "    if (!code)\n        code = 73u << 16 | 28 << 8 | 28;\n"),
    ("codes that are not in force", "clock.c", " || !(rtc & digital & 0x80)", ""),
    ("a code not seen back", "clock.c", "return seen >= 0 && ((unsigned)seen & mask) == value;", "return seen >= 0;"),
    ("regulator power as it was", "clock.c", "        !set(REGULATORS, REGULATOR_POWER, 0x0c, 0) ||\n", ""),
    ("far above the tested code", "clock.c", "digital = tested + ABOVE_TESTED;", "digital = tested + ABOVE_TESTED + 1;"),
    ("tested code ignored", "clock.c", "digital > tested + ABOVE_TESTED", "false"),
    ("a step too high", "clock.c", "(code - 20) * step < voltage", "(code - 20) * step <= voltage + 211"),
    ("code below the model's range", "clock.c", "digital < CODE_LOW", "!tested"),
    ("RTC as high as the digital domain", "clock.c", "voltage - RTC_BELOW", "voltage"),
    ("RTC voltage cut to five bits", "clock.c", "offset(k >> 27 | v << 5, 0, 8)", "offset(k >> 27, 0, 8)"),
    ("size taken for two's complement", "clock.c", "? -size : size;", "? size - (1 << (bits - 1)) : size;"),
    ("major version ignored", "clock.c", "(rd(0x6000706C) & 3) != 1 || ", ""),
    ("minor version ignored", "clock.c", "!(rd(0x60007050) >> 24 & 7) || ", ""),
    ("a record without its trim", "clock.c", " || !trim)", ")"),
    # The band gap.
    ("codes before the trim", "clock.c", TRIM, "        !set(REGULATORS, RTC_CODE, 31, code >> 8 & 31) ||\n" + TRIM),
    ("no trim", "clock.c", TRIM, ""),
    ("trim not put in force", "clock.c", " || !set(BAND_GAP, BAND_GAP_FORCE, 64, 64)", ""),
    ("trim in force before it is right", "clock.c", TRIM,
     "        !set(BAND_GAP, BAND_GAP_FORCE, 64, 64) || !set(BAND_GAP, BAND_GAP_CODE, 255, code >> 16) ||\n"),
    ("whole register for the force bit", "clock.c", "BAND_GAP_FORCE, 64, 64)", "BAND_GAP_FORCE, 255, 64)"),
    ("trim from the wrong bits", "clock.c", "rd(0x6000706C) >> 13 & 255", "rd(0x6000706C) >> 12 & 255"),
    ("probe decides by the registers alone", "runtime.c", "mhz = s3_clock_start();",
     "mhz = s3_clock_mhz(REG(0x600c0060), REG(0x600c0010));"),
]


def run(folder):
    """Whether the test passes, or None when it does not build."""
    test = folder / "targets/s3/tests/test_clock.c"
    program = folder / "test"
    built = subprocess.run([CC, *FLAGS, str(test), "-o", str(program)], capture_output=True, text=True)
    if built.returncode:
        print(built.stderr)
        return None
    try:
        return subprocess.run([str(program)], cwd=folder, capture_output=True, timeout=60).returncode == 0
    except subprocess.TimeoutExpired:
        return False


def main():
    bad = 0
    with tempfile.TemporaryDirectory(prefix="sumi-clock-") as work:
        work = Path(work)
        base = work / "targets/s3"
        (base / "tests").mkdir(parents=True)
        names = ("clock.c", "clock.h", "runtime.c")
        for name in names:
            shutil.copyfile(ROOT / "targets/s3" / name, base / name)
        shutil.copyfile(ROOT / "targets/s3/tests/test_clock.c", base / "tests/test_clock.c")
        if run(work) is not True:
            sys.exit("The test fails without a change")
        for what, name, old, new in MUTANTS:
            source = (ROOT / "targets/s3" / name).read_text()
            if source.count(old) != 1:
                print(f"STALE  {what}: found {source.count(old)} times")
                bad += 1
                continue
            (base / name).write_text(source.replace(old, new))
            passed = run(work)
            (base / name).write_text(source)
            if passed is not False:
                print(f"{'MISSED' if passed else 'BROKEN'}  {what}")
                bad += 1
    print(f"{len(MUTANTS) - bad} of {len(MUTANTS)} changes to the clock start were noticed")
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())
