"""Checks that a build without WIFI_MAC_TRANSMIT cannot transmit.

1. mac_tx.c compiles to nothing, for the host and, if the Xtensa
   toolchain is installed, for the device.
2. The receive driver linked with mac_tx.c holds none of its functions.
   For the device the linked image is the same, octet for octet, as one
   linked without that file.
3. radio.c, which joins the PHY, the receive driver and the manager, names
   no transmit function without its own switch, S3_WIFI_TX.
4. on.h, the product's one switch, is off. It turns on all the parts or
   none, and refuses a target build with only some of them.
5. Nothing in the tree turns a switch on except on.h and the host tests,
   and sources.sh compiles what sends only with the switch.
6. sources.sh compiles the board's files that ask for the services, Wi-Fi or
   Bluetooth once more with these switches. One that it left out would keep
   the half without them, and no host test sees that.

Each check is also run on a build with the switch on, where it must
fail. test_wifi_mac.c checks the other half: which registers the
receive driver writes.

    python3 targets/s3/tests/wifi_quiet.py [tree]

build.sh checks the linked product as well. Without the switch, the 0, the
image holds no function that sends. With Espressif's driver in place of ours,
the word closed, it holds nothing of our MAC, our PHY or our radio, sending or
not:

    python3 targets/s3/tests/wifi_quiet.py --image primary.elf 0|1|closed
"""
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tempfile

IMAGE = sys.argv[2:] if sys.argv[1:2] == ["--image"] else None
ROOT = Path(sys.argv[1] if len(sys.argv) > 1 and not IMAGE else Path(__file__).resolve().parents[3])
WIFI = ROOT / "targets/s3/wifi"
SWITCH = "WIFI_MAC_TRANSMIT"
RADIO_SWITCH = "S3_WIFI_TX"
PHY_SWITCH = "PHY_TRANSMIT"
PRODUCT = "S3_WIFI_ON"
PARTS = ("S3_WIFI", "S3_WIFI_SHOWN", RADIO_SWITCH, SWITCH, PHY_SWITCH, "WIFI_TX_PRODUCT")
# Of our receiver, where a prefix would also catch Espressif's names.
OWN = {"phy_start", "phy_stop", "phy_tune", "rxcal_dc", "s3_radio_init"}
# The driver itself, its papers and its host tests.
MAY_NAME = {"targets/s3/wifi/mac_tx.c", "targets/s3/wifi/mac_tx.h", "targets/s3/wifi/README.md",
            "targets/s3/wifi/on.h",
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
    on = [f"-D{x}=1" for x in (RADIO_SWITCH, SWITCH, PHY_SWITCH)]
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


def switched(cc, *flags):
    """The parts that on.h leaves on, or None where it refuses."""
    done = subprocess.run([cc, "-E", "-dM", "-x", "c", *flags, str(WIFI / "on.h")],
                          capture_output=True, text=True)
    if done.returncode:
        assert "#error" in done.stderr or "error:" in done.stderr, done.stderr
        return None
    lines = (line.split(None, 2) for line in done.stdout.splitlines())
    values = {x[1]: x[2] if len(x) > 2 else "" for x in lines}
    return {p for p in PARTS if values.get(p, "0") != "0"}


def guarded(script):
    """sources.sh gives every file the switch, and compiles what sends only with it."""
    flags = f" -D{PRODUCT}=$wifi_on -include vendor/on.h -include wifi/on.h "
    guard = 'if [ "$wifi_on" = 1 ]; then sends="wifi/mac_tx.c radio/phy/txpower.c radio/phy/txdata.c"; fi'
    return script.count(flags) == script.count(f"-D{PRODUCT}") == script.count(guard) == 1 and \
        all(script.count(name) == 1 for name in ("wifi/mac_tx.c", "phy/txpower.c", "phy/txdata.c"))


def forgotten(script):
    """The files of interactive_objects() that ask for a switch which only the
    services have, and that services_objects() does not compile again."""
    values = {}
    for name, quoted, plain in re.findall(r'^ *(\w+)=(?:"([^"]*)"|(\S*))(?: ;;)?$', script, re.M):
        values.setdefault(name, []).append(quoted or plain)

    def words(text):
        for _ in range(9):
            text = re.sub(r"\$(\w+)", lambda m: " ".join(values.get(m[1], [])[:1]), text)
        return {w for w in text.split() if w.endswith(".c") and not w.startswith("-")}

    board = words(re.search(r"interactive_objects\(\).*?for arg in (.*?); do", script, re.S)[1])
    assert {"runtime.c", "lock_view.c", "net/portal.c", "usb/hid.c"} <= board, "the board's list has moved"
    again = words(" ".join(values["served"] + values["ble_again"])) | {"guard.c"}
    asks = re.compile(r"^\s*#\s*(?:el)?if.*\b(?:S3_SERVICES|S3_WIFI|S3_BLE|S3_VENDOR_(?!ON\b))|\bWIFI_SCAN_MAX\b", re.M)
    files = {w: ROOT / "targets/s3" / w for w in board if not w.startswith("$")}
    return sorted(w for w, path in files.items() if path.exists() and asks.search(path.read_text()) and w not in again)


def rebuilt():
    script = (ROOT / "targets/s3/sources.sh").read_text()
    assert not forgotten(script), f"sources.sh: $served lacks {forgotten(script)}"
    served = re.search(r'^served="(.*)"$', script, re.M)[1]
    for name in served.split():
        less = script.replace(f'served="{served}"', f'served="{served.replace(name, "")}"')
        assert forgotten(less) == [name], f"nobody misses {name}"
    print(f"board: {len(served.split())} files know the services")


def product():
    """The switch in on.h, and what sources.sh compiles with it."""
    cc = os.environ.get("CC", "cc")
    header = (WIFI / "on.h").read_text()
    assert header.count(f"#define {PRODUCT} ") == 1 and f"#define {PRODUCT} 0\n" in header, \
        f"on.h must leave {PRODUCT} off"
    chip = "-D__XTENSA__=1"
    board = [chip, "-DS3_WIFI"]  # as sources.sh does
    assert switched(cc) == set() and switched(cc, *board) == {"S3_WIFI"}
    assert switched(cc, *board, f"-D{PRODUCT}=0") == {"S3_WIFI"}
    assert switched(cc, *board, f"-D{PRODUCT}=1") == set(PARTS)
    for part in PARTS[1:]:
        assert switched(cc, chip, f"-D{part}") is None, f"{part} alone passes in a target build"
        if part != "S3_WIFI_SHOWN":
            assert switched(cc, *board, f"-D{PRODUCT}=1", f"-D{part}=0") is None, f"{part} may be off"
            assert switched(cc, chip, f"-D{part}=0") == set()
    script = (ROOT / "targets/s3/sources.sh").read_text()
    assert guarded(script), "sources.sh compiles what sends without the switch"
    for old, new in (("=$wifi_on -include", "=1 -include"), ("-include wifi/on.h ", ""),
                     ('if [ "$wifi_on" = 1 ]; then sends=', "if true; then sends="),
                     ("wifi/mac.c", "wifi/mac.c wifi/mac_tx.c")):
        assert old in script and not guarded(script.replace(old, new, 1)), f"nobody sees {new}"
    for radio in ("0", "1"):  # the closed driver's switch goes with ours off only
        both = switched(cc, *board, f"-D{PRODUCT}={radio}", "-DS3_VENDOR_ON=1", "-include", str(WIFI / "../vendor/on.h"))
        assert both == (None if radio == "1" else {"S3_WIFI", "S3_WIFI_SHOWN"})
    print("switch: off, and all or nothing")


def image(path, on):
    """The linked product. Every function that sends starts with one of these."""
    names = symbols(xtensa("nm"), path)
    if on == "closed":
        assert {"s3_wifi_run", "esp_wifi_init_internal"} <= names, f"{path} holds no Wi-Fi at all"
        held = {n for n in names if n.startswith(("wifi_mac_", "wifi_tx_", "wifi_radio_", "phy_tx_")) or n in OWN}
        assert not held, f"{path} holds {sorted(held)} of our own radio"
        print(f"{path}: nothing of our own radio")
        return
    assert {"s3_wifi_run", "wifi_mac_start"} <= names, f"{path} holds no Wi-Fi at all"
    held = {n for n in names if n.startswith(("wifi_tx_", "phy_tx_", "wifi_radio_power"))}
    assert bool(held) == (on == "1"), f"{path} with {PRODUCT}={on} holds {sorted(held)}"
    print(f"{path}: {len(held)} functions that send")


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
    # The product's switch: no script, workflow or makefile sets it.
    for path in sorted(p for p in ROOT.rglob("*") if p.is_file() and not p.is_symlink()):
        name = path.relative_to(ROOT).as_posix()
        if name.startswith((".git/", "build/")) or name.endswith(".md") or \
                name in ("targets/s3/wifi/on.h", "targets/s3/tests/wifi_quiet.py",
                         "targets/s3/tests/phy_quiet.py"):
            continue
        assert f"{PRODUCT}=1".encode() not in path.read_bytes(), f"{name} switches {PRODUCT} on"
    print("tree: the switches are used by host tests only")


def main():
    with tempfile.TemporaryDirectory() as tmp:
        host(Path(tmp))
        device(Path(tmp))
        radio(Path(tmp))
    product()
    rebuilt()
    tree()


if __name__ == "__main__":
    image(*IMAGE) if IMAGE else main()
