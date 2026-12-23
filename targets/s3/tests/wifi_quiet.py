"""Checks that a build without WIFI_MAC_TRANSMIT cannot transmit.

1. mac_tx.c compiles to nothing, for the host and, if the Xtensa
   toolchain is installed, for the device.
2. The receive driver linked with mac_tx.c holds none of its functions.
   For the device the linked image is the same, octet for octet, as one
   linked without that file.
3. radio.c, which joins the PHY, the receive driver and the manager, names
   no transmit function without its own switch, S3_WIFI_TX.
4. Nothing in the tree turns a switch on except the host tests.

Each check is also run on a build with the switch on, where it must
fail. test_wifi_mac.c checks the other half: which registers the
receive driver writes.

    python3 targets/s3/tests/wifi_quiet.py [tree]
"""
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile

ROOT = Path(sys.argv[1] if len(sys.argv) > 1 else Path(__file__).resolve().parents[3])
WIFI = ROOT / "targets/s3/wifi"
SWITCH = "WIFI_MAC_TRANSMIT"
RADIO_SWITCH = "S3_WIFI_TX"
# The driver itself, its papers and its host tests.
MAY_NAME = {"targets/s3/wifi/mac_tx.c", "targets/s3/wifi/mac_tx.h", "targets/s3/wifi/README.md",
            "targets/s3/radio/notes/wifi-mac.md", "targets/s3/tests/wifi_quiet.py",
            "targets/s3/tests/wifi_tx_mutants.py"}


def run(*cmd):
    return subprocess.run([str(c) for c in cmd], check=True, capture_output=True, text=True).stdout


def symbols(nm, path):
    """Names defined in an object, also local ones."""
    names = set()
    for line in run(nm, path).splitlines():
        parts = line.split()
        if len(parts) == 3 and parts[1] not in "Uu":
            names.add(parts[2].lstrip("_").split(".")[0])
    # Section labels that the macOS assembler adds.
    return {n for n in names if not n.startswith("ltmp")}


def xtensa(tool):
    name = f"xtensa-esp32s3-elf-{tool}"
    found = shutil.which(name)
    if found:
        return found
    pattern = f"esp/tools/tools/xtensa-esp-elf/*/xtensa-esp-elf/bin/{name}"
    return next((str(p) for p in sorted(Path.home().glob(pattern))), None)


def compile_all(cc, flags, tmp):
    out = {}
    for name, source, extra in (("mac", "mac.c", []), ("off", "mac_tx.c", []),
                                ("on", "mac_tx.c", [f"-D{SWITCH}=1"])):
        out[name] = tmp / f"{name}.o"
        run(cc, "-std=c17", *flags, *extra, "-c", WIFI / source, "-o", out[name])
    return out


def check_symbols(nm, objects):
    """-O0 keeps every static function visible."""
    transmit = symbols(nm, objects["on"]) - symbols(nm, objects["mac"])
    assert {"launch", "respond", "kick", "wifi_tx_arm"} <= transmit, "the control lost its symbols"
    assert symbols(nm, objects["off"]) == set(), "mac_tx.c is not empty without the switch"
    return transmit


def host(tmp):
    cc, nm = os.environ.get("CC", "cc"), os.environ.get("NM", "nm")
    objects = compile_all(cc, ["-O0"], tmp)
    transmit = check_symbols(nm, objects)
    for name in ("off", "on"):
        image = tmp / f"{name}.image"
        run(cc, "-r", "-nostdlib", "-o", image, objects["mac"], objects[name])
        held = symbols(nm, image) & transmit
        assert bool(held) == (name == "on"), (name, held)
    print(f"host: no trace of {len(transmit)} transmit symbols")


def device(tmp):
    gcc = xtensa("gcc")
    if not gcc:
        print("device: skipped, no Xtensa toolchain")
        return
    check_symbols(xtensa("nm"), compile_all(gcc, ["-O0", "-ffreestanding", "-mlongcalls"], tmp))
    objects = compile_all(gcc, ["-Os", "-ffreestanding", "-mlongcalls"], tmp)
    images = {}
    for name, parts in (("alone", ["mac"]), ("off", ["mac", "off"]), ("on", ["mac", "on"])):
        elf, raw = tmp / f"{name}.elf", tmp / f"{name}.bin"
        run(gcc, "-nostdlib", "-Wl,-e,wifi_mac_start", "-Wl,-Ttext=0x42000000", "-o", elf,
            *[objects[p] for p in parts], "-lc", "-lgcc")
        run(xtensa("objcopy"), "-O", "binary", "-j", ".text", "-j", ".rodata", elf, raw)
        images[name] = raw.read_bytes()
    assert len(images["alone"]) > 1000
    assert images["off"] == images["alone"], "mac_tx.c changes the receive-only image"
    assert images["on"] != images["alone"], "the control image holds no transmit code"
    print(f"device: receive-only image of {len(images['off'])} octets is unchanged by mac_tx.c")


def radio(tmp):
    """radio.o refers to nothing that sends, for the host and the device."""
    include = [f"-I{ROOT / d}" for d in ("components/shell/include", "components/ui/include",
                                         "sdk/include", "components/gfx/include")]
    on = [f"-D{x}=1" for x in (RADIO_SWITCH, SWITCH, "PHY_TRANSMIT")]
    tools = [(os.environ.get("CC", "cc"), os.environ.get("NM", "nm"), [])]
    if xtensa("gcc"):
        tools.append((xtensa("gcc"), xtensa("nm"), ["-ffreestanding", "-mlongcalls"]))
    for cc, nm, flags in tools:
        for extra in ([], on):
            out = tmp / "radio.o"
            run(cc, "-std=c17", *flags, *include, *extra, "-c", WIFI / "radio.c", "-o", out)
            words = run(nm, out).split()
            sends = {w for w in words if w.lstrip("_").startswith(("wifi_tx_", "phy_tx_"))}
            assert bool(sends) == bool(extra), sends
    print("radio: names no transmit function without its switch")


def for_tests(lines, i):
    """The line belongs to a rule or a variable of a host test."""
    if lines[i].startswith(("S3_WIFI_PRODUCT := $(S3_WIFI_TX) ", "S3_WIFI_PATH := $(S3_WIFI_PRODUCT) ")):
        return True  # Its users are looked at as well.
    while lines[i].startswith("\t"):
        i -= 1
    while lines[i - 1].endswith("\\"):
        i -= 1
    return lines[i].startswith(("$(BUILD)/test_s3_wifi_", "$(BUILD)/wifi_tx_bridge:",
                                "$(BUILD)/wifi_path_bridge:"))


def tree():
    header = (WIFI / "mac_tx.h").read_text()
    assert header.count(f"#define {SWITCH} ") == 1 and f"#define {SWITCH} 0\n" in header
    named = []
    for top in sorted(ROOT.iterdir()):
        if top.name in (".git", "build"):
            continue
        for path in [top] if top.is_file() else sorted(top.rglob("*")):
            if not path.is_file() or path.is_symlink():
                continue
            if SWITCH.encode() in path.read_bytes():
                named.append(path.relative_to(ROOT).as_posix())
    extra = set(named) - MAY_NAME
    if "Makefile" in extra:
        extra.remove("Makefile")
        lines = (ROOT / "Makefile").read_text().splitlines()
        assert [x for x in lines if SWITCH in x] == \
            [f"S3_WIFI_TX := $(CFLAGS) $(SAN) -D{SWITCH}=1"], "Makefile uses the switch elsewhere"
        users = [i for i, x in enumerate(lines)
                 if any(f"$({v})" in x for v in ("S3_WIFI_TX", "S3_WIFI_PRODUCT", "S3_WIFI_PATH"))]
        assert users and all(for_tests(lines, i) for i in users), "Makefile: not only in tests"
    assert not extra, f"the transmit switch is named in {sorted(extra)}"
    header = (WIFI / "radio.h").read_text()
    assert header.count(f"#define {RADIO_SWITCH} ") == 1 and f"#define {RADIO_SWITCH} 0\n" in header
    flag = f"-D{RADIO_SWITCH}"
    for path in sorted(p for p in ROOT.rglob("*") if p.is_file() and not p.is_symlink()):
        name = path.relative_to(ROOT).as_posix()
        if name.startswith((".git/", "build/", "targets/s3/wifi/", "targets/s3/radio/notes/")) or \
                name in ("Makefile", "targets/s3/tests/wifi_quiet.py"):
            continue
        assert flag.encode() not in path.read_bytes(), f"{name} switches {RADIO_SWITCH} on"
    lines = (ROOT / "Makefile").read_text().splitlines()
    used = [i for i, x in enumerate(lines) if flag in x]
    assert used and all(for_tests(lines, i) for i in used), "Makefile: not only in tests"
    print("tree: the switch is used by host tests only")


def main():
    with tempfile.TemporaryDirectory() as tmp:
        host(Path(tmp))
        device(Path(tmp))
        radio(Path(tmp))
    tree()


if __name__ == "__main__":
    main()
