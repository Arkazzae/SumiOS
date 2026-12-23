"""Breaks the transmitting radio on purpose and expects a test to fail for
each: its driver, its place in the system and what a fault does with it. The
sources are copied to a temporary folder, so the working tree is never
changed. The quick tests come first, the whole path last.

    python3 targets/s3/tests/wifi_path_mutants.py [words of the ones to run]
"""
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[3]
RADIO, HEADER, SYSTEM, MANAGER = "wifi/radio.c", "wifi/radio.h", "wifi/system.c", "wifi/manager.c"
SILENCE = "radio/silence.h"
PROGRAMS = "test_s3_wifi_radio_on", "test_s3_wifi_system_on", "wifi_path_bridge"

FLAGS = "-fsanitize=address,undefined -fno-sanitize-recover=undefined -Wno-unused"

MUTANTS = [
    # The path is set up and let go.
    ("path not set up again after a line was cleared", RADIO,
     "        if (set_up && m->phy.tx != &m->path)\n            r->facts.path = (uint8_t)open_path(r);\n", ""),
    ("not released on a new channel", RADIO, "        if (!m->path.released)\n            release(r);\n    }\n#else",
     "    }\n#else"),
    ("not released after the start", RADIO,
     "    release(r);\n    if (cut(r)) {\n", "    if (cut(r)) {\n"),
    ("a refused channel counts as a failed tune", RADIO,
     "    if (s == PHY_TX_REFUSED || s == PHY_CAL_FAILED)\n        s = PHY_OK; /* It tuned, and stays held off. */\n", ""),
    ("cut in the start not seen", RADIO, "    return cut(r) ? PHY_TX_NOT_OFF : s;", "    return s;"),
    ("path left open at the stop", RADIO,
     "    if (m->path.phy && !cut(r))\n        phy_tx_off(&m->path);\n", ""),
    ("no goodbye at the stop", RADIO, "us < GOODBYE_US && m->tx.used", "0"),
    ("run left open at the stop", RADIO,
     "            wifi_tx_poll(&m->tx, 0);\n        }\n        wifi_tx_disarm(&m->tx);\n",
     "            wifi_tx_poll(&m->tx, 0);\n        }\n"),
    # After a cut.
    ("MAC read without power", RADIO, "    if (cut(context))\n        return 0;\n", ""),
    ("MAC written without power", RADIO, "    if (cut(context))\n        return;\n", ""),
    ("PHY stopped without power", RADIO, "    if (r->powered && !cut(r))", "    if (r->powered)"),
    ("a cut radio is on", RADIO, "return r->lent && r->listening && !cut(r);", "return r->lent && r->listening;"),
    ("a cut radio is not told", RADIO, "if (cut(r) || m->tx.broken)", "if (m->tx.broken)"),
    ("a broken driver is not told", RADIO, "if (cut(r) || m->tx.broken)", "if (cut(r))"),
    # The turn.
    ("temperature never read", RADIO, "        phy_temperature(&m->phy);\n", ""),
    ("temperature read under a frame", RADIO, "    if (!m->tx.flying &&\n", "    if (\n"),
    ("temperature read on every turn", HEADER, "S3_RADIO_WARM = 60000,", "S3_RADIO_WARM = 100,"),
    ("temperature read too seldom", HEADER, "S3_RADIO_WARM = 60000,", "S3_RADIO_WARM = 90000,"),
    ("a dead sensor asked on every turn", HEADER, "S3_RADIO_WARM_AGAIN = 10000,", "S3_RADIO_WARM_AGAIN = 100,"),
    ("an old temperature counts for ever", RADIO,
     "    if (now - r->warmed >= 2 * S3_RADIO_WARM)\n        m->phy.tsens_raw = 0;\n", ""),
    ("not released once it has cooled", RADIO, "        if (!m->path.released && !m->tx.responding)\n            release(r);\n", ""),
    ("run without the watchdog", RADIO, "if (!r->port.guarded || !r->port.guarded(r->port.context))", "if (0)"),
    ("run goes on when the watchdog stops", RADIO, "        wifi_tx_disarm(&m->tx);\n        return !m->tx.broken;\n",
     "        return !m->tx.broken;\n"),
    ("run never renewed", RADIO, "if (!wifi_tx_renew(&m->tx))", "if (!m->tx.armed)"),
    ("no run after one that ended", RADIO, "        wifi_tx_arm(&m->tx, &RUN);\n    }\n#endif", "    }\n#endif"),
    ("run renewed without a vouched power", RADIO, "power == WIFI_TX_NO_POWER || ", "0 && "),
    ("a lab run in the product", RADIO, "#if !WIFI_TX_PRODUCT\n    if (r->port.run)\n        wifi_tx_arm(&m->tx, r->port.run);",
     "#if 1\n    wifi_tx_arm(&m->tx, &(wifi_tx_run_t){9, 9, 9000});"),
    # The system and the manager.
    ("a lost radio stays on", SYSTEM, "        s3_wifi_broken();\n", ""),
    ("a lost radio is not in the log", SYSTEM, "        s.tell = s.failed = true;\n        s3_wifi_broken();", "        s3_wifi_broken();"),
    ("nobody takes the turn", SYSTEM, "if (!s3_radio_turn(&s.radio))", "if (0)"),
    ("the shipped data are not given", SYSTEM, "    if (!p.data)\n        p.data = &phy_tx_data;\n", "    p.data = NULL;\n"),
    ("a lost radio is not tried again", MANAGER, "    fail(LINK_NOT_STARTED, true);", "    fail(LINK_NOT_STARTED, false);"),
    ("a lost radio keeps the PHY", MANAGER, "        return;\n    power_off();\n    drop_target();\n    fail(LINK_NOT_STARTED",
     "        return;\n    w.phase = PHASE_OFF;\n    drop_target();\n    fail(LINK_NOT_STARTED"),
    # A fault.
    ("MAC not reset by a fault", SILENCE, "|= 1u << 2;", "|= 0;"),
    ("baseband left on by a fault", SILENCE, "&= ~(1u << 1);", "&= ~0u;"),
]


def tests(tree):
    """The name of the first test that fails, or None."""
    for program in PROGRAMS:
        built = tree / "build/host" / program
        if built.exists():
            built.unlink()
        made = subprocess.run(["make", "-C", str(tree), f"build/host/{program}", f"SAN={FLAGS}"],
                              stdout=subprocess.DEVNULL, stderr=subprocess.PIPE, text=True)
        if made.returncode:
            sys.exit(f"{program} does not build\n{made.stderr[-2000:]}")
        command = [str(built)]
        if program == "wifi_path_bridge":
            command = [sys.executable, "-BS", str(tree / "targets/s3/tests/test_wifi_path.py"), str(built), "-f"]
        try:
            result = subprocess.run(command, stdout=subprocess.DEVNULL, stderr=subprocess.PIPE,
                                    text=True, timeout=600)
        except subprocess.TimeoutExpired:
            return f"{program} (timeout)"
        if result.returncode:
            failed = [line for line in result.stderr.splitlines() if line[:5] in ("FAIL:", "ERROR")]
            return failed[0].split()[1] if failed else program
    return None


def main():
    survivors = 0
    chosen = [m for m in MUTANTS if not sys.argv[1:] or any(a in m[0] for a in sys.argv[1:])]
    with tempfile.TemporaryDirectory() as folder:
        tree = Path(folder)
        shutil.copytree(ROOT / "targets", tree / "targets")
        shutil.copy(ROOT / "Makefile", tree)
        for name in ("apps", "components", "sdk", "tests", "tools", "examples", "store", "updates",
                     "version.txt"):
            (tree / name).symlink_to(ROOT / name)
        by = tests(tree)
        assert by is None, f"unmutated: fails in {by}"
        print("unmutated: passes", flush=True)
        for what, name, old, new in chosen:
            path = tree / "targets/s3" / name
            text = path.read_text()
            assert text.count(old) == 1, (what, text.count(old))
            path.write_text(text.replace(old, new))
            by = tests(tree)
            path.write_text(text)
            print(f"{what}: {'caught by ' + by if by else 'NOT CAUGHT'}", flush=True)
            survivors += by is None
    print(f"{len(chosen) - survivors} of {len(chosen)} caught")
    sys.exit(1 if survivors else 0)


if __name__ == "__main__":
    main()
