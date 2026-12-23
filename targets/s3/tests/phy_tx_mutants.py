"""Breaks the transmit set-up of the PHY on purpose and expects a test to
fail for each change. It works on a copy in a temporary folder.

    python3 targets/s3/tests/phy_tx_mutants.py
"""
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[3]
CC = os.environ.get("CC", "cc")
FLAGS = ["-std=c17", "-O1", "-DPHY_TRANSMIT=1", "-DPHY_TX_PA=9", f"-I{ROOT}/tests"]

# Name, file, old text, new text. The old text must occur exactly once.
MUTANTS = [
    ("switch on by default", "txpower.h", "#define PHY_TRANSMIT 0", "#define PHY_TRANSMIT 1"),
    ("code outside the switch", "txpower.c", '#include "txpower.h"\n',
     '#include "txpower.h"\nint phy_tx_left(void);\nint phy_tx_left(void) { return 1; }\n'),
    # Refusals.
    ("power before release", "txpower.c", "!tx->released || channel", "channel"),
    ("release without evidence", "txpower.c",
     "if (vouched(tx, channel) == PHY_TX_NO_POWER) {", "if (false) {"),
    ("estimate accepted", "txpower.c", "if (!least || e->margin", "if (e->margin"),
    ("margin ignored", "txpower.c", "e->margin < least || ", ""),
    ("margin left out", "txpower.c", "e->measured + e->margin", "e->measured"),
    ("spread between boards left out", "txpower.c", "        bound += PHY_TX_SPREAD;\n", "        (void)0;\n"),
    ("other temperature left out", "txpower.c", "    if (beyond > 0) {", "    if (false) {"),
    ("cold not counted", "txpower.c", "(moved < 0 ? -moved : moved)", "moved"),
    ("slope by tens ended", "txpower.c", "(beyond + PHY_TX_SLOPE_STEP - 1)", "beyond"),
    ("measured board refused nowhere", "txpower.c",
     "        if (e->this_board)\n            return PHY_TX_NO_POWER;\n", ""),
    ("evidence without its data", "txdata.c", ".basis = PHY_TX_UNPROVEN", ".basis = PHY_TX_BY_RECEIVER"),
    ("data without its evidence", "txdata.c", "    .gain =", "    .cal = {.cap = {1}},\n    .gain ="),
    ("failed sensor accepted", "txpower.c", "!phy->tsens_raw || ", ""),
    ("evidence without a temperature", "txpower.c", " || !e->tsens_raw", ""),
    ("sensor without power", "phy.c", "TSENS_POWER, TSENS_POWER);", "TSENS_POWER, 0);"),
    ("sensor without the software's force", "phy.c", "TSENS_POWER, TSENS_POWER);", "TSENS_POWER, 1u << 22);"),
    ("sensor without a clock", "phy.c", "    field(phy, SENS_CLOCKS, TSENS_CLOCK, TSENS_CLOCK);\n", ""),
    ("sensor range left alone", "phy.c",
     "    analog_write_bits(&a, BLOCK_SAR, SAR_TSENS_DAC, 3, 0, TSENS_RANGE);\n", ""),
    ("sensor left on by another trusted", "phy.c", "phy->sensor_set && (rd(phy, SENS_TSENS)", "(rd(phy, SENS_TSENS)"),
    ("range changed with the power on", "phy.c",
     "    field(phy, SENS_TSENS, TSENS_POWER, 0);\n    field(phy, SENS_CLOCKS", "    field(phy, SENS_CLOCKS"),
    ("range not read back", "phy.c", " || range != TSENS_RANGE", ""),
    ("offset without its version", "phy.c", "!(v & 3u) ? 0 : ", ""),
    ("offset with the wrong sign", "phy.c", "? -size : size", "? size : -size"),
    ("sign of the offset lost", "phy.c", "v >> 12 & 1u ? -size : size", "size"),
    ("offset left out", "phy.c", " - sensor_offset(phy))", ")"),
    ("drift from the shown temperature", "txpower.c", "(phy->tsens_raw - e->tsens_raw) * 4386 / 1000", "phy->temperature_x10 - (e->tsens_raw * 4386 - 205200) / 1000"),
    # A start from a known state, and the one repeat.
    ("low-power Bluetooth part not reset", "phy.c", "0x00003E1Fu", "0x00002A1Fu"),
    ("reset without time", "phy.c", "    wait_us(phy, RESET_US);\n", ""),
    ("clocks left open", "phy.c", "    field(phy, SYSCON_WIFI_CLK_EN, CHIP_RESET_OFF, 0);\n", ""),
    ("clocks before the owner", "phy.c",
     "    field(phy, HOP_CHANNEL, HOP_SOFTWARE, HOP_SOFTWARE);\n    field(phy, SYSCON_WIFI_CLK_EN",
     "    field(phy, SYSCON_WIFI_CLK_EN"),
    ("owner lost in the hop reset", "phy.c",
     "    field(phy, HOP_CHANNEL, HOP_SOFTWARE, HOP_SOFTWARE); /* in case the reset cleared it */\n", ""),
    ("tune with the Bluetooth core as owner", "phy.c",
     "    field(phy, HOP_CHANNEL, HOP_SOFTWARE, HOP_SOFTWARE);\n    wait_us(phy, HOP_SOFTWARE_US);\n    phy->channel = 0;\n    phy->tx = NULL; /* any",
     "    phy->channel = 0;\n    phy->tx = NULL; /* any"),
    ("channel never handed back", "phy.c",
     "    field(phy, HOP_CHANNEL, HOP_SOFTWARE, 0);\n    phy->channel = channel;", "    phy->channel = channel;"),
    ("channel handed back before the PLL check", "phy.c",
     "    s = step_hop(phy, mhz, phy->cap[channel]);\n",
     "    field(phy, HOP_CHANNEL, HOP_SOFTWARE, 0);\n    s = step_hop(phy, mhz, phy->cap[channel]);\n"),
    ("hop start not repeated", "phy.c", "i < 2; i++", "i < 1; i++"),
    ("hop start repeated twice", "phy.c", "i < 2; i++", "i < 3; i++"),
    ("hop start repeated for any failure", "phy.c",
     "        if (s != PHY_NO_LOCK)\n            break;", "        if (s == PHY_OK)\n            break;"),
    ("repeated hop start not counted", "phy.c", "        phy->hop_repeats += i;\n", ""),
    ("repeated hop starts forgotten in a restart", "phy.c", " .hop_repeats = repeats,", ""),
    ("current read late", "phy.c", "        uint8_t current = analog_read(a, BLOCK_RFPLL, 6)",
     "        wait_us(phy, PLL_POLL_US);\n        uint8_t current = analog_read(a, BLOCK_RFPLL, 6)"),
    ("window walked with a free current", "phy.c", "return (uint8_t)(PLL_MANUAL | (cap", "return (uint8_t)((cap"),
    ("current read after a walk", "phy.c", "        uint8_t current = analog_read(a, BLOCK_RFPLL, 6)",
     "        cap_flags(a, phy, cap);\n        uint8_t current = analog_read(a, BLOCK_RFPLL, 6)"),
    ("current not written again for a repeat", "phy.c",
     "        analog_write(a, BLOCK_RFPLL, 2, pll_mode(phy, 0));\n",
     "        if (!i)\n            analog_write(a, BLOCK_RFPLL, 2, pll_mode(phy, 0));\n"),
    ("current asked for again in a repeat", "phy.c",
     "        phy_status_t s = pll_try(phy, a, mhz, w);\n",
     "        if (i)\n            analog_write_bits(a, BLOCK_RFPLL, 2, 7, 7, 0);\n        phy_status_t s = pll_try(phy, a, mhz, w);\n"),
    ("channel kept after filling the hop memory", "phy.c",
     "    field(phy, HOP_CHANNEL, HOP_SOFTWARE, 0);\n    return PHY_OK;", "    return PHY_OK;"),
    ("no second start", "phy.c", "s == PHY_TIMEOUT || s == PHY_NO_LOCK ||", "false && s == PHY_NO_LOCK ||"),
    ("second start not counted", "phy.c", ", .restarts = 1}", "}"),
    ("searches of the first start forgotten", "phy.c", ".pll_retries = retries, ", ""),
    ("second start with the bias on", "phy.c", "        phy_stop(phy);\n        field(phy, RTC_DIG_ISO", "        field(phy, RTC_DIG_ISO"),
    ("second start with the power on", "phy.c",
     "        field(phy, RTC_DIG_PWC, WIFI_POWER_OFF, WIFI_POWER_OFF);\n", ""),
    ("power off too short", "phy.c", "POWER_OFF_US = 5000", "POWER_OFF_US = 50"),
    ("start over a transmitter that is on", "phy.c",
     "|| s == PHY_CAL_FAILED) {", "|| s == PHY_CAL_FAILED || s == PHY_TX_NOT_OFF) {"),
    ("sensor not enabled", "phy.c", "    field(phy, SENS_TSENS2, TSENS_XPD, TSENS_XPD_ON);\n", ""),
    ("sensor read at once", "phy.c", "    wait_us(phy, TSENS_SETTLE_US);\n", ""),
    ("sensor bus failure ignored", "phy.c",
     "    if (a.timed_out || range != TSENS_RANGE)\n        return PHY_TIMEOUT;\n    field(phy, SENS_TSENS2", "    field(phy, SENS_TSENS2"),
    ("sensor left on", "phy.c", "    field(phy, SENS_TSENS, TSENS_POWER, 0);\n    apply_analog", "    apply_analog"),
    ("old temperature kept", "phy.c", "    phy->tsens_raw = 0;\n", ""),
    ("ceiling ignored", "txpower.c", "bound <= PHY_TX_CEILING ? bound : PHY_TX_NO_POWER", "bound"),
    ("ceiling off by one", "txpower.c", "bound <= PHY_TX_CEILING", "bound < PHY_TX_CEILING"),
    ("silence accepted", "txpower.c", " || e->measured < PHY_TX_FLOOR", ""),
    ("substitution margin too small", "txpower.h",
     "SUBSTITUTION_MARGIN = 24", "SUBSTITUTION_MARGIN = 23"),
    ("another setup", "txpower.c", "!e->same_setup || ", ""),
    ("one reference setting", "txpower.c", "e->references < PHY_TX_REFERENCES ||", ""),
    ("few positions", "txpower.c", "e->positions < PHY_TX_POSITIONS || ", ""),
    ("few frames", "txpower.c", " || e->frames < PHY_TX_FRAMES", ""),
    ("receiver taken for substitution", "txpower.c",
     "return PHY_TX_RECEIVER_MARGIN", "return PHY_TX_SUBSTITUTION_MARGIN"),
    ("other PA code", "txpower.c", "e->gain.pa != tx->gain.pa ||", ""),
    ("other setting", "txpower.c", "e->setting != tx->setting || ", ""),
    ("tuning not in the setting", "txpower.c", "c->cap[0] | (uint32_t)c->cap[1] << 8", "0"),
    ("tune keeps the power", "phy.c",
     "    phy->tx = NULL; /* any vouched power was for the channel before */\n", ""),
    ("other digital gain", "txpower.c", "e->gain.digital != tx->gain.digital", "false"),
    ("channel without evidence", "txpower.c", "||\n        !(e->channels >> channel & 1u)", ""),
    ("retune unnoticed", "txpower.c", "channel != tx->channel || ", ""),
    ("warmer", "txpower.c", "(moved < 0 ? -moved : moved)", "-moved"),
    ("restart unnoticed", "txpower.c", "phy->tx != tx || !phy->started)", "!phy->started)"),
    ("stop unnoticed", "txpower.c", "phy->tx != tx || !phy->started)", "phy->tx != tx)"),
    ("unknown rate", "txpower.c", "||\n        (rate > 3 && rate < 8)", ""),
    ("programs unchecked", "txpower.c", "|| !programs_ok(cal) ||", "||"),
    ("positive digital gain", "txpower.c", "tx->gain.digital > 0 || ", ""),
    ("any PA code", "txpower.c", "tx->gain.pa != PHY_TX_PA || ", ""),
    ("release without a check", "txpower.c", "if (!settings_hold(&a, tx) || !lines_zero(&a)) {",
     "if (false) {"),
    # One gain everywhere.
    ("Bluetooth entries left", "txpower.c", "TX_ENTRIES = 32", "TX_ENTRIES = 16"),
    ("one digital word left", "txpower.c", "DIGITAL_WORDS = 8", "DIGITAL_WORDS = 7"),
    ("receive IQ touched", "txpower.c", "IQ_TX = 0x7FFu", "IQ_TX = 0xFFFu"),
    # The way off.
    ("no hold", "txpower.c", "    field(a, FORCE, FORCE_TX, FORCE_TX_OFF);\n", ""),
    ("forced on", "txpower.c", "FORCE_TX_OFF = 2u << 10", "FORCE_TX_OFF = 3u << 10"),
    ("PA steps left", "txpower.c", "    field(a, PBUS_MODE, TX_STEPS, 0);\n", ""),
    ("still released", "txpower.c", "    tx->released = false;\n", ""),
    ("lines not read", "txpower.c", "    if (lines_zero(&a))\n        return PHY_OK;\n",
     "    return PHY_OK;\n"),
    ("PA line not read", "txpower.c", "(rd(a, LINES_5) & 0x3FFFFu)", "(rd(a, LINES_5) & 0x3FE00u)"),
    ("PA line not cleared", "txpower.c", "line_zero(&a, 5, 1) && ", ""),
    ("hang taken for done", "txpower.c", "    return done;\n}", "    return true;\n}"),
    ("no power cut", "txpower.c",
     "    field(&a, RTC_DIG_PWC, WIFI_POWER_OFF, WIFI_POWER_OFF);\n", ""),
    ("cut before isolation", "txpower.c",
     "    field(&a, RTC_DIG_ISO, WIFI_ISOLATE, WIFI_ISOLATE);\n", ""),
    ("manual mode left on", "txpower.c", "    field(&a, PBUS_MODE, PBUS_WORK, PBUS_WORK);\n", ""),
    ("access after the cut", "txpower.c", "if (tx->cut || !tx->phy)\n", "if (!tx->phy)\n"),
    ("set-up not held", "txpower.c",
     "    phy_status_t s = phy_tx_off(tx);\n    if (s != PHY_OK)\n        return s;\n"
     "    analog_t a = bus(phy);", "    phy_status_t s;\n    analog_t a = bus(phy);"),
    ("timeout ignored", "txpower.c", "    if (a->timed_out)\n        return PHY_TIMEOUT;\n", ""),
    ("retune while released", "txpower.c",
     "    phy_status_t s = phy_tx_off(tx);\n    if (s != PHY_OK)\n        return s;\n"
     "    void *owner", "    phy_status_t s;\n    void *owner"),
    ("power kept over a Bluetooth tune", "phy.c", "    phy->tx = NULL;\n    /* Before the PLL",
     "    /* Before the PLL"),
    ("retuned set-up lost", "txpower.c", "    tx->phy->tx = owner;\n", ""),
]


def fails(tree):
    """The check that fails, if any; a broken build is an error."""
    phy = tree / "targets/s3/radio/phy"
    tests = tree / "targets/s3/tests"
    exe = tree / "test"
    for name in ("test_phy_tx", "test_phy"):
        subprocess.run([CC, *FLAGS, "-o", exe, tests / f"{name}.c", *sorted(phy.glob("*.c"))],
                       check=True)
        if subprocess.run([exe], capture_output=True, timeout=60).returncode:
            return name
    data = ["-DPHY_TRANSMIT=1", "-DPHY_TX_DATA"]
    subprocess.run([CC, *(f for f in FLAGS if "PHY_T" not in f), *data, "-o", exe,
                    tests / "test_phy_tx.c", *sorted(phy.glob("*.c"))], check=True)
    if subprocess.run([exe], capture_output=True, timeout=60).returncode:
        return "test_phy_txdata"
    quiet = [sys.executable, ROOT / "targets/s3/tests/phy_quiet.py", tree]
    return "phy_quiet" if subprocess.run(quiet, capture_output=True).returncode else ""


def main():
    missed = 0
    with tempfile.TemporaryDirectory() as folder:
        tree = Path(folder)
        phy = tree / "targets/s3/radio/phy"
        shutil.copytree(ROOT / "targets/s3/radio/phy", phy)
        (tree / "targets/s3/tests").mkdir()
        for name in ("test_phy_tx.c", "test_phy.c"):
            shutil.copy(ROOT / "targets/s3/tests" / name, tree / "targets/s3/tests")
        assert not fails(tree), "the unchanged code fails"
        for name, file, old, new in MUTANTS:
            text = (phy / file).read_text()
            assert text.count(old) == 1, f"{name}: text found {text.count(old)} times"
            (phy / file).write_text(text.replace(old, new))
            caught = fails(tree)
            (phy / file).write_text(text)
            print(f"{'ok  ' if caught else 'MISS'}  {name}: {caught or 'nothing failed'}")
            missed += not caught
    print(f"{len(MUTANTS) - missed} of {len(MUTANTS)} changes caught")
    return 1 if missed else 0


sys.exit(main())
