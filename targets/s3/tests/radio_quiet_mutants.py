"""Changes the order in which the receive PHY and the MAC driver silence the
radio, and expects a test to fail for each change: transmitter held, address
filters closed, then the baseband. It works on a copy in a temporary folder.

    python3 targets/s3/tests/radio_quiet_mutants.py
"""
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[3]
CC = os.environ.get("CC", "cc")
PHY, MAC = "radio/phy/phy.c", "wifi/mac.c"

HOLD = ("    field(phy, TX_FORCE, TX_FORCE_MASK, TX_FORCE_OFF);\n"
        "    field(phy, TX_STEPS, TX_STEPS_PA, 0);\n")
QUIET = "    s = step_quiet(phy);\n    if (s != PHY_OK)\n        return s;\n"
BB_OFF = "    field(phy, SYSCON_WIFI_BB_CFG, BB_ENABLE, 0);\n"
BB_BACK = "        field(phy, SYSCON_WIFI_BB_CFG, BB_ENABLE, on);\n"
FILTERS = ("    for (unsigned i = 0; i < FILTER_SLOTS; i++) {\n"
           "        wr(m, ADDR_MASK_HIGH + 8 * i, rd(m, ADDR_MASK_HIGH + 8 * i) & ~FILTER_ON);\n"
           "        wr(m, BSSID_MASK_HIGH + 8 * i, rd(m, BSSID_MASK_HIGH + 8 * i) & ~FILTER_ON);\n"
           "    }\n")
OPEN = "    field(phy, SYSCON_WIFI_CLK_EN, WIFI_CLOCKS, WIFI_CLOCKS);\n"
HELD = "    hold_transmitter(phy);\n"
HOP = "    field(phy, HOP_RESETN, HOP_RESETN_BIT, 0);\n"
POWER = "    /* Leave MAC sleep"
POLLED = "    /* Polled: no MAC interrupt"

# Name, file, then pairs of old and new text. An old text occurs exactly once.
MUTANTS = [
    ("start without the hold", PHY, (QUIET, "")),
    ("hold after the calibration", PHY, (QUIET, ""),
     ("    phy_temperature(phy);\n    s =", QUIET + "    phy_temperature(phy);\n    s =")),
    ("no hold after the modem's reset", PHY, (OPEN + HELD, OPEN)),
    ("hold before the clocks", PHY, (OPEN + HELD, HELD + OPEN)),
    ("hold after the hop module's reset", PHY, (OPEN + HELD + HOP, OPEN + HOP + HELD)),
    ("PA steps left open", PHY, (HOLD, HOLD.splitlines(True)[0])),
    ("transmitter left on automatic", PHY, (HOLD, HOLD.splitlines(True)[1])),
    ("filter closed before the hold", PHY,
     (HOLD, "    field(phy, ADDRESS_MASK, FILTER_ON, 0);\n" + HOLD)),
    ("hold not read back", PHY, ("(rd(phy, TX_FORCE) & TX_FORCE_MASK) != TX_FORCE_OFF", "false")),
    ("filters not read back", PHY, ("if (rd(phy, filter) & FILTER_ON)", "if (false)")),
    ("filter 0 forgotten", PHY, ("unsigned i = 0; i < 2 * FILTERS", "unsigned i = 1; i < 2 * FILTERS")),
    ("BSSID filters forgotten", PHY, ("i < 2 * FILTERS", "i < FILTERS")),
    ("second start with the baseband on", PHY,
     (BB_OFF + "    field(phy, SYSCON_WIFI_CLK_EN", "    field(phy, SYSCON_WIFI_CLK_EN")),
    ("MAC reset with the baseband on", PHY,
     (BB_OFF + "    field(phy, SYSCON_WIFI_RST_EN", "    field(phy, SYSCON_WIFI_RST_EN")),
    ("baseband back before the hold", PHY,
     ("    phy_status_t s = step_quiet(phy);\n", BB_BACK + "    phy_status_t s = step_quiet(phy);\n")),
    ("baseband back after a failure", PHY, ("    if (s == PHY_OK)\n" + BB_BACK, BB_BACK)),
    ("baseband on after every MAC reset", PHY, (BB_BACK, BB_BACK.replace("on)", "on | BB_ENABLE)"))),
    ("MAC filters after RX off", MAC, (FILTERS, ""), (POWER, FILTERS + POWER)),
    ("MAC filters after the ready handshake", MAC, (FILTERS, ""), (POLLED, FILTERS + POLLED)),
]


def caught(tree):
    """The test that fails, or "". A broken build is an error."""
    s3 = tree / "targets/s3"
    for name, sources in (("test_phy", (s3 / "radio/phy").glob("*.c")),
                          ("test_wifi_mac", [s3 / "wifi/mac.c"])):
        subprocess.run([CC, "-std=c17", "-D_DEFAULT_SOURCE", "-O1", f"-I{ROOT}/tests", "-o",
                        tree / name, s3 / f"tests/{name}.c", *sorted(sources)], check=True)
        if subprocess.run([tree / name], capture_output=True, timeout=60).returncode:
            return name
    return ""


def main():
    missed = 0
    with tempfile.TemporaryDirectory() as folder:
        tree = Path(folder)
        s3 = tree / "targets/s3"
        for part in ("radio", "wifi", "tests"):
            shutil.copytree(ROOT / "targets/s3" / part, s3 / part)
        assert not caught(tree), "the unchanged code fails"
        for name, file, *changes in MUTANTS:
            before = text = (s3 / file).read_text()
            for old, new in changes:
                assert text.count(old) == 1, f"{name}: text found {text.count(old)} times"
                text = text.replace(old, new)
            (s3 / file).write_text(text)
            by = caught(tree)
            (s3 / file).write_text(before)
            print(f"{'ok  ' if by else 'MISS'}  {name}: {by or 'nothing failed'}")
            missed += not by
    print(f"{len(MUTANTS) - missed} of {len(MUTANTS)} changes caught")
    return 1 if missed else 0


sys.exit(main())
