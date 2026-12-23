"""Checks that a build without PHY_TRANSMIT holds no transmit code.

1. txpower.c and txdata.c compile to nothing, for the host and, if the Xtensa
   toolchain is installed, for the device. The same check must fail on a
   build with the switch on, also through wifi/on.h, the product's switch.
2. Nothing in the tree names the switch except the code, its notes and its
   tests.

test_phy.c checks the other half: the receive PHY writes no transmit line.

    python3 targets/s3/tests/phy_quiet.py [tree]
"""
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile

ROOT = Path(sys.argv[1] if len(sys.argv) > 1 else Path(__file__).resolve().parents[3])
SWITCH = "PHY_TRANSMIT"
MAY_NAME = {"targets/s3/radio/phy/txpower.c", "targets/s3/radio/phy/txpower.h",
            "targets/s3/radio/phy/txdata.c", "targets/s3/radio/phy/txdata.h",
            "targets/s3/radio/notes/phy.md", "targets/s3/tests/phy_quiet.py",
            "targets/s3/tests/phy_tx_mutants.py", "targets/s3/tests/test_phy.c",
            "targets/s3/tests/test_phy_tx.c",
            "targets/s3/tests/wifi_quiet.py", "targets/s3/wifi/on.h", "Makefile"}
ON = ROOT / "targets/s3/wifi/on.h"


def run(*cmd):
    return subprocess.run([str(c) for c in cmd], check=True, capture_output=True, text=True).stdout


def symbols(nm, path):
    """Names defined in an object, also local ones."""
    rows = (line.split() for line in run(nm, path).splitlines())
    names = {r[2].lstrip("_") for r in rows if len(r) == 3 and r[1] not in "Uu"}
    return {n for n in names if not n.startswith("ltmp")}  # section labels on macOS


def xtensa(tool):
    name = f"xtensa-esp32s3-elf-{tool}"
    pattern = f"esp/tools/tools/xtensa-esp-elf/*/xtensa-esp-elf/bin/{name}"
    return shutil.which(name) or next((str(p) for p in sorted(Path.home().glob(pattern))), None)


def check(name, cc, nm, flags, tmp):
    ways = {"": ([], [f"-D{SWITCH}=1"])}
    if ON.exists():
        ways["product "] = tuple(["-include", ON, f"-DS3_WIFI_ON={v}"] for v in (0, 1))
    for way, switches in ways.items():
        held = {}
        for on in (0, 1):
            held[on] = set()
            for source in ("txpower", "txdata"):
                out = tmp / f"{name}{on}-{source}.o"
                run(cc, "-std=c17", "-O0", *flags, *switches[on], "-c",
                    ROOT / f"targets/s3/radio/phy/{source}.c", "-o", out)
                held[on] |= symbols(nm, out)
        assert {"phy_tx_open", "phy_tx_release", "hold", "phy_tx_data"} <= held[1], "the control lost its symbols"
        assert not held[0], f"{way}{name}: without the switch there is still {sorted(held[0])}"
    print(f"{name}: no trace of {len(held[1])} transmit symbols")


def main():
    with tempfile.TemporaryDirectory() as folder:
        check("host", os.environ.get("CC", "cc"), os.environ.get("NM", "nm"), [], Path(folder))
        if xtensa("gcc"):
            check("device", xtensa("gcc"), xtensa("nm"), ["-ffreestanding", "-mlongcalls"],
                  Path(folder))
        else:
            print("device: skipped, no Xtensa toolchain")
    if (ROOT / ".git").exists():
        named = set(run("git", "-C", ROOT, "grep", "-lI", "--untracked", SWITCH).split())
        assert named <= MAY_NAME, f"named outside its place: {sorted(named - MAY_NAME)}"
        rules = (ROOT / "Makefile").read_text().splitlines()
        used = [i for i, line in enumerate(rules) if SWITCH in line]
        # wifi_quiet.py looks at the users of S3_WIFI_PRODUCT.
        assert used and all("tests/" in rules[i - 2] or "tests/" in rules[i - 3] or
                            rules[i].startswith("S3_WIFI_PRODUCT := ") for i in used), \
            "Makefile: not only in tests"
        print("tree: the switch is on in on.h and the host test only")


main()
