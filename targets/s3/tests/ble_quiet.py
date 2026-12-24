"""Checks that a build without S3_BLE_TX cannot transmit Bluetooth LE.

1. core.c needs nothing but the C library's memory functions, and scan.c
   only core.c besides: no link layer, no library, no ROM routine. For the
   host and, if the Xtensa toolchain is installed, for the device.
2. They include no header of the link layer or of a transmitting driver.
3. test_ble_core.c, whose model counts everything that could transmit,
   passes on both as they are and fails on every broken copy below. In
   the "blind" copies the driver's own check is removed too, so that the
   model has to notice.
4. peripheral.c, the driver that can transmit, compiles without S3_BLE_TX
   to the very object an empty file gives: no function, no register
   address, nothing it calls. A build with the switch must show all of
   it, or this check sees nothing.
5. Linked with it, core.c and scan.c give the same image as without, and
   neither names a function of it or of the link layer.
6. Nothing in the tree turns the switch on except on.h and host tests, and
   the driver's receive side is set up word for word as in scan.c.
7. on.h, the product's one switch, is off. It turns on all the parts or
   none, and refuses a build for the chip with only some of them. The closed
   controller's switch, S3_VENDOR_BLE of vendor/on.h, gets the host and none of
   our radio. Without either sources.sh compiles no file of this folder and adds no flag, and the
   files of the system that know the interrupt have no word of it left.
8. guard.c takes Bluetooth off the air first in both s3_fault and
   s3_restart.

    python3 targets/s3/tests/ble_quiet.py

build.sh checks the linked product as well. Without the switch, the 0, the
image holds nothing of our Bluetooth. vendor_quiet.py looks for Espressif's:

    python3 targets/s3/tests/ble_quiet.py --image primary.elf 0|1
"""
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[3]
CORE = ROOT / "targets/s3/ble/core.c"
SCAN = CORE.with_name("scan.c")
DRIVER = CORE.with_name("peripheral.c")
SWITCH = "S3_BLE_TX"
PRODUCT = "S3_BLE_ON"
PARTS = {"S3_BLE", "S3_BLE_SHOWN", SWITCH, "BLE_TRANSMIT"}
SWITCHES = CORE.with_name("on.h")
# The driver, its papers, its model and its host tests.
MAY_NAME = {"targets/s3/ble/on.h", "targets/s3/ble/board.c", "targets/s3/ble/board.h",
            "targets/s3/ble/txdata.c", "targets/s3/ble/txdata.h", "targets/s3/ble/txpath.c",
            "targets/s3/ble/txpath.h", "targets/s3/ble/peripheral.c", "targets/s3/ble/peripheral.h", "targets/s3/ble/README.md",
            "targets/s3/guard.c",
            "targets/s3/radio/notes/ble.md", "Makefile", "targets/s3/tests/ble_quiet.py",
            "targets/s3/tests/ble_tx_mutants.py", "targets/s3/tests/ble_core.h", "targets/s3/tests/ble_core.c",
            "targets/s3/tests/ble_registers.c", "targets/s3/tests/ble_registers.h", "targets/s3/tests/ble_bridge.c"}
TEST = ROOT / "targets/s3/tests/test_ble_core.c"
# What works on any controller.
HOST = {"host", "l2cap", "att", "gatt", "smp", "crypto", "p256", "native", "system", "words"}
# A compiler may turn plain C into a call of any of these.
MAY_NEED = {"memcmp", "memcpy", "memmove", "memset"}
CORE_CALLS = {f"ble_core_{x}" for x in ("start", "listen", "poll", "stop")}

BLIND = ("    if (!ble_core_quiet(c))\n        return off(c, BLE_CORE_LOUD);\n", "")
RF_ZERO = ("wr(c, RF_TEST, 0);", "")
QUIET = [
    ("active scan", [("PASSIVE_SCAN = 8,", "PASSIVE_SCAN = 9,")]),
    ("advertising", [("PASSIVE_SCAN = 8,", "PASSIVE_SCAN = 4,")]),
    ("a transmit descriptor", [("cs[CS_RATE] = RATE_1M;", "cs[CS_RATE] = RATE_1M; cs[CS_TX] = 0x1400;")]),
    ("a second transmit descriptor",
     [("cs[CS_RATE] = RATE_1M;", "cs[CS_RATE] = RATE_1M; cs[CS_TX_SECOND] = 0x1400;")]),
    ("the test register left alone", [RF_ZERO]),
    ("a transmit segment", [("uint32_t low = ", "uint32_t low = 1u << SEGMENT_TX | ")]),
]
OTHER = [
    ("no check before the kick", [BLIND]),
    ("transmit interrupt ignored", [("if (status & INT_TX)", "if (0)")]),
    ("mapping kept after stop", [("    wr(c, MAP_ENABLE, 0);\n    wr(c, MAP_ENABLE + 4, 0);\n    c->on", "    c->on")]),
    ("a wrong frequency table", [("(2 * i + 2) << 8", "(2 * i + 4) << 8")]),
    ("any register from outside", [("f->offset & 3 || f->value & ~f->mask", "f->value & ~f->mask"),
                                   ("f->offset != PREFETCH", "0")]),
    ("wrong channel", [("channel == 37 ? 39 : channel - 1", "channel")]),
    ("no lead", [("LEAD = 4,", "LEAD = 0,")]),
    ("ring never re-armed", [("        arm(c, c->head);\n        c->head =", "        c->head =")]),
    ("CRC errors delivered", [("RX_ERRORS = 0x602d,", "RX_ERRORS = 0x6025,")]),
    ("damaged PDUs hidden", [("wr(c, CONTROL, DEFAULT_WINDOW);", "wr(c, CONTROL, DEFAULT_WINDOW | 0x200);")]),
    ("fine counter from 0", [("e[3] = FINE_ZERO;", "e[3] = 0;")]),
    ("clock not wrapped", [("start = (start + LEAD) & CLOCK_MASK;", "start = start + LEAD;")]),
    ("endless wait", [("if (((t - c->deadline) & CLOCK_MASK) < CLOCK_MASK / 2)", "if (0)")]),
    ("overrun not seen", [("if (b[BUFFER_SIZE - k] != CANARY)", "if (0)")]),
    ("any memory accepted", [("at > 0x3fd00000u - BUFFER_SIZE - 0x38 || at & 3", "0")]),
    ("unaligned memory accepted", [(" || at & 3", "")]),
    ("a gap in the ring's segment", [("return AT_RING + 0x400;", "return AT_BUFFER;")]),
    ("version ignored", [("if (rd(c, VERSION) != BLE_CORE_VERSION)", "if (0)")]),
]
SCANS = [
    ("software's channel accepted", [("if (rd(s, HOP_CHANNEL) & HOP_SOFTWARE)", "if (0)")]),
    ("refused too late", [("    if (rd(s, HOP_CHANNEL) & HOP_SOFTWARE)\n        return BLE_CORE_NO_RADIO;\n", ""),
                          ("    s->on = true;\n", "    if (rd(s, HOP_CHANNEL) & HOP_SOFTWARE)\n        return off(s, BLE_CORE_NO_RADIO);\n    s->on = true;\n")]),
    ("the core's side left out", [("rd(s, CORE_COEX) | CORE_COEX_ON", "rd(s, CORE_COEX)")]),
    ("the arbiter's side left out", [("put(s, &ARBITER, ARBITER.value);", ";")]),
    ("the arbiter not put back", [("put(s, &ARBITER, s->arbiter);", ";")]),
    ("neighbouring bits overwritten", [("(rd(s, f->address) & ~f->mask) | ", "")]),
    ("baseband never written", [("put(s, &BASEBAND[i], BASEBAND[i].value);", ";")]),
    ("transmit bits of the path overwritten", [("0x60011008u, 0x1f800000u", "0x60011008u, 0x1ffe0000u")]),
    ("the ladder one step too high", [("LADDER_BASE = 82 -", "LADDER_BASE = 83 -")]),
    ("always all channels", [("while (!(s->config.channels >> (s->channel - 37) & 1));", "while (0);")]),
    ("left on after a refused channel", [("return r == BLE_CORE_OK ? r : off(s, r);", "return r;")]),
]


def run(*cmd):
    return subprocess.run([str(c) for c in cmd], check=True, capture_output=True, text=True).stdout


def xtensa(tool):
    name = f"xtensa-esp32s3-elf-{tool}"
    pattern = f"esp/tools/tools/xtensa-esp-elf/*/xtensa-esp-elf/bin/{name}"
    return shutil.which(name) or next((str(p) for p in sorted(Path.home().glob(pattern))), None)


def needs(cc, nm, flags, source, tmp):
    obj = tmp / "needs.o"
    # Some systems' compilers add a stack protector, which calls out, on their own.
    run(cc, "-std=c17", "-fno-stack-protector", *flags, "-c", source, "-o", obj)
    # Mach-O puts one underscore in front of every C name.
    macho = obj.read_bytes()[:4] == b"\xcf\xfa\xed\xfe"
    names = [x.split()[-1] for x in run(nm, "-u", obj).splitlines() if x.strip()]
    return {n[1:] if macho else n for n in names}


def tools():
    out = [("host", os.environ.get("CC", "cc"), os.environ.get("NM", "nm"), [])]
    if xtensa("gcc"):
        out.append(("device", xtensa("gcc"), xtensa("nm"), ["-ffreestanding", "-mlongcalls"]))
    else:
        print("device: skipped, no Xtensa toolchain")
    return out


def symbols(tmp):
    control = tmp / "control.c"
    control.write_text("void ble_ll_start(void); void f(void) { ble_ll_start(); }\n")
    for name, cc, nm, flags in tools():
        flags = ["-Os", *flags]
        assert needs(cc, nm, flags, control, tmp) == {"ble_ll_start"}, "the control was not seen"
        extra = needs(cc, nm, flags, CORE, tmp) - MAY_NEED
        assert not extra, f"{name}: core.c needs {sorted(extra)}"
        extra = needs(cc, nm, flags, SCAN, tmp) - MAY_NEED - CORE_CALLS
        assert not extra, f"{name}: scan.c needs {sorted(extra)}"
        print(f"{name}: core.c calls nothing outside itself, scan.c only core.c")


def defined(nm, path):
    """Names an object defines, also local ones, without the assembler's labels."""
    names = {x.split()[2] for x in run(nm, path).splitlines() if len(x.split()) == 3 and x.split()[1] not in "Uu"}
    return {n.lstrip("_").split(".")[0] for n in names if not n.startswith("ltmp")}


def driver(tmp):
    """Compiled under one name in three folders, so that objects can be equal."""
    empty = tmp / "empty" / DRIVER.name
    empty.parent.mkdir()
    empty.write_text("typedef int nothing;\n")
    # What the driver writes and the receiver never does.
    kick, sends = "ble_peripheral_start", {"load", "kick", "describe", "vouched"}
    for name, cc, nm, flags in tools():
        for level in ("-O0", "-Os"):
            objects = {}
            for what, source, extra in (("empty", empty, []), ("off", DRIVER, []),
                                        ("zero", DRIVER, [f"-D{SWITCH}=0"]), ("on", DRIVER, [f"-D{PRODUCT}=1" if name == "device" else f"-D{SWITCH}=1"])):
                objects[what] = tmp / f"{what}.o"
                run(cc, "-std=c17", "-fno-stack-protector", level, *flags, *extra, "-c", source, "-o", objects[what])
            image = {k: v.read_bytes() for k, v in objects.items()}
            assert image["off"] == image["zero"] == image["empty"], f"{name} {level}: not empty without the switch"
            assert image["on"] != image["empty"], "the control was not seen"
            assert not defined(nm, objects["off"]) and not run(nm, "-u", objects["off"]).strip()
            named = defined(nm, objects["on"])
            assert kick in named and (level != "-O0" or sends <= named), ("the control lost its symbols", named)
        # The passive receiver with and without it.
        for part in (CORE, SCAN):
            run(cc, "-std=c17", "-fno-stack-protector", "-Os", *flags, "-c", part, "-o", tmp / f"{part.stem}.o")
            words = {w.lstrip("_") for w in run(nm, tmp / f"{part.stem}.o").split()}
            assert not {w for w in words if w.startswith(("ble_peripheral_", "ble_ll_", "phy_tx_"))}, part.name
        if name == "device":
            images = {}
            for what, more in (("alone", []), ("off", [objects["off"]]), ("on", [objects["on"]])):
                elf, raw = tmp / f"{what}.elf", tmp / f"{what}.bin"
                run(cc, "-nostdlib", "-Wl,-e,ble_scan_start", "-Wl,-Ttext=0x42000000",
                    "-Wl,--defsym=ble_ll_done=0x42000000", "-o", elf,
                    tmp / "core.o", tmp / "scan.o", *more, "-lc", "-lgcc")
                run(xtensa("objcopy"), "-O", "binary", "-j", ".text", "-j", ".rodata", elf, raw)
                images[what] = raw.read_bytes()
            assert len(images["alone"]) > 1000 and images["off"] == images["alone"], "the driver changes the image"
            assert images["on"] != images["alone"], "the control image holds no transmit code"
        print(f"{name}: {DRIVER.name} is an empty object without its switch")


def table(text, name):
    """An initializer without comments and spaces."""
    found = re.search(rf"{name}(?:\[\])? = (\{{.*?\}});", text, re.S)
    assert found, name
    return re.sub(r"\s+", "", re.sub(r"/\*.*?\*/", "", found[1], flags=re.S))


def tree():
    scan, transmit = SCAN.read_text(), DRIVER.read_text()
    for name in ("ARBITER", "BASEBAND", "TIMING"):
        assert table(scan, name) == table(transmit, name), f"{name} differs between scan.c and {DRIVER.name}"
    ladder = re.search(r"LADDER_TOP = .*?LADDER_BASE = [^}]*", scan)
    assert ladder and ladder[0] in transmit, "the ladder differs"
    header = DRIVER.with_suffix(".h").read_text()
    assert header.count(f"#define {SWITCH} ") == 1 and f"#define {SWITCH} 0\n" in header
    code = re.sub(r"/\*.*?\*/", "", transmit, flags=re.S).split()
    assert code[:4] == ["#include", '"peripheral.h"', "#if", SWITCH] and code[-1] == "#endif"
    assert transmit.count("\n#if") == transmit.count("\n#endif") == 1, "code outside the switch"
    word = re.compile(rf"(?<![A-Z_]){SWITCH}(?![A-Z_])".encode())
    named = set()
    for path in ROOT.rglob("*"):
        name = path.relative_to(ROOT).as_posix()
        if not name.startswith((".git/", "build/")) and path.is_file() and not path.is_symlink() and \
                word.search(path.read_bytes()):
            named.add(name)
    assert named <= MAY_NAME, f"the switch is named in {sorted(named - MAY_NAME)}"
    lines = (ROOT / "Makefile").read_text().splitlines()
    assert [x for x in lines if f"-D{SWITCH}" in x] == \
        [f"{SWITCH} := $(CFLAGS) $(SAN) -DBLE_TRANSMIT=1 -D{SWITCH}=1"], "Makefile uses the switch elsewhere"
    # Every rule that uses it builds a host test from targets/s3/tests.
    rules, rule = [], ""
    for line in lines:
        if line and line[0] not in "\t #" and ":" in line:
            rule = line
        if f"$({SWITCH})" in line:
            rules.append(rule)
    assert rules and all(r.startswith("$(BUILD)/") and "targets/s3/tests/" in r for r in rules), rules
    print("tree: the switch is used by on.h and host tests only")


def silenced(guard):
    """Whether a fault and a restart take Bluetooth off the air first."""
    first = r"\bs3_ble_silence\(S3_SYSCON\);"
    body = re.search(r"off_the_air\(void\)\s*\{(.*?)\n\}", guard, re.S)
    calls = re.findall(r"^void (?:s3_restart|s3_fault)\([^)]*\)\s*\{\s*off_the_air\(\);", guard, re.M)
    return bool(body and re.search(first, body[1])) and len(calls) == 2


def fault():
    assert silenced((ROOT / "targets/s3/guard.c").read_text()), "guard.c must call s3_ble_silence first: ble/silence.h"
    hook = "off_the_air(void)\n{\n    s3_ble_silence(S3_SYSCON);\n}\n"
    calls = "void s3_restart(void)\n{\n    off_the_air();\n}\nvoid s3_fault(int a)\n{\n    off_the_air();\n}\n"
    assert silenced(hook + calls)
    assert not silenced(calls) and not silenced(hook + calls.replace("    off_the_air();\n", "", 1))
    print("fault: silenced first")


def switched(cc, *flags):
    """The parts that on.h leaves on, or None where it refuses."""
    done = subprocess.run([cc, "-E", "-dM", "-x", "c", *flags, str(SWITCHES)], capture_output=True, text=True)
    if done.returncode:
        assert "error" in done.stderr, done.stderr
        return None
    lines = (line.split(None, 2) for line in done.stdout.splitlines())
    values = {x[1]: x[2] if len(x) > 2 else "" for x in lines}
    return {p for p in PARTS if values.get(p, "0") != "0"}


def product():
    """The switch in on.h, and what sources.sh does with it."""
    cc, chip = os.environ.get("CC", "cc"), "-D__XTENSA__=1"
    header = SWITCHES.read_text()
    assert header.count(f"#define {PRODUCT} ") == 1 and f"#define {PRODUCT} 0\n" in header, \
        f"on.h must leave {PRODUCT} off"
    for flags in ([], [chip], [chip, f"-D{PRODUCT}=0"]):
        assert switched(cc, *flags) == set(), flags
    assert switched(cc, chip, f"-D{PRODUCT}=1") == PARTS
    # The closed Wi-Fi driver has nothing of it, the closed controller the task
    # and the rows, and nothing that transmits.
    closed = ("-DS3_VENDOR_ON=1", "-DS3_VENDOR_BLE=1")
    assert switched(cc, chip, closed[0]) == set()
    assert switched(cc, chip, *closed) == {"S3_BLE", "S3_BLE_SHOWN"}
    for part in (SWITCH, "BLE_TRANSMIT"):
        assert switched(cc, chip, *closed, f"-D{part}=1") is None, f"{part} passes beside the closed controller"
    for part in PARTS:
        assert switched(cc, chip, f"-D{part}=1") is None, f"{part} alone passes in a build for the chip"
    for part in (SWITCH, "BLE_TRANSMIT"):
        assert switched(cc, chip, f"-D{PRODUCT}=1", f"-D{part}=0") is None, f"{part} may be off"
        assert switched(cc, chip, f"-D{part}=0") == set()
    for name in ("ll.h", "peripheral.h"):
        assert '#include "on.h"\n' in CORE.with_name(name).read_text(), f"{name} does not ask on.h"
    # A line that the preprocessor leaves must not name Bluetooth.
    for name in ("idle.S", "flash.c", "boot/mapper.h", "runtime.c", "home.c", "arena.c", "app_host.c", "usb/hid.c"):
        text = re.sub(r"^\s*#\s*include.*$", "", (ROOT / "targets/s3" / name).read_text(), flags=re.M)
        for on in (0, 1):
            left = subprocess.run([cc, "-E", "-P", "-x", "assembler-with-cpp", "-DS3_GUARD", f"-D{PRODUCT}={on}",
                                   "-include", str(SWITCHES), "-"], input=text, check=True, capture_output=True,
                                  text=True).stdout
            left = re.sub(r"/\*.*?\*/", "", left, flags=re.S)
            assert bool(re.search(r"\b(s3_)?ble_|S3_BLE", left)) == bool(on), f"{name} with {PRODUCT}={on}"
    script = (ROOT / "targets/s3/sources.sh").read_text()
    choice = re.search(r"^ble_flags=\nble_files=\nble_again=\ncase \$ble_on in\n    0\) ;;\n    1\)\n(.*?);;\n",
                       script, re.S | re.M)
    assert choice, "sources.sh: Bluetooth is not empty without the switch"
    # The closed controller has a radio of its own, and none of ours comes with it.
    closed = re.search(r'^if \[ "\$vendor_ble" = 1 \]; then\n    ble_flags="-DS3_VENDOR_BLE=1 -include ble/on.h"\n.*?^fi\n', script,
                       re.S | re.M)
    assert closed and set(re.findall(r"ble/(\w+)\.c", closed[0])) == HOST, "sources.sh: more than the host"
    rest = script.replace(choice[0], "").replace(closed[0], "")
    # Only the line that reads the switch names this folder elsewhere.
    assert re.findall(r"ble/[a-z0-9_]+\.[chS]", rest) == ["ble/on.h", "ble/on.h"], "sources.sh compiles without the switch"
    for path in sorted(p for p in ROOT.rglob("*") if p.is_file() and not p.is_symlink()):
        name = path.relative_to(ROOT).as_posix()
        if name.startswith((".git/", "build/")) or name.endswith(".md") or \
                name in ("targets/s3/sources.sh", "targets/s3/ble/on.h", "targets/s3/tests/ble_quiet.py",
                         "targets/s3/tests/test_ble_entry.py"):
            continue
        assert f"{PRODUCT}=1".encode() not in path.read_bytes(), f"{name} switches {PRODUCT} on"
    print("switch: off, and all or nothing")


def image(path, on):
    """The linked product. ble_quiet's other half is that nothing of it exists."""
    names = defined(xtensa("nm"), path)
    assert "s3_wifi_run" in names, f"{path} is not the product"
    held = {n for n in names if n.startswith(("ble_", "s3_ble_"))}
    if on == "0":
        assert not held, f"{path} holds {sorted(held)}"
    else:
        # The whole way, from the task down to the driver, or 0 above sees nothing.
        missing = {"s3_ble_system_run", "s3_ble_use", "s3_ble_interrupt", "s3_ble_radio_start", "ble_on",
                   "ble_ll_done", "ble_peripheral_start", "ble_peripheral_interrupt"} - held
        assert not missing, f"{path} lacks {sorted(missing)}"
    print(f"{path}: {len(held)} names of our Bluetooth")


def includes():
    for path, allowed in ((CORE, {"core.h", "stddef.h"}),
                          (CORE.with_suffix(".h"), {"stdbool.h", "stdint.h"}),
                          (SCAN, {"scan.h", "stddef.h"}), (SCAN.with_suffix(".h"), {"core.h"})):
        found = set(re.findall(r'#\s*include\s*[<"]([^>"]+)', path.read_text()))
        assert found == allowed, (path.name, found)


def passes(tmp, source, scan):
    folder = tmp / "targets/s3/ble"
    folder.mkdir(parents=True, exist_ok=True)
    (tmp / "targets/s3/tests").mkdir(exist_ok=True)
    (folder / "core.c").write_text(source)
    (folder / "scan.c").write_text(scan)
    shutil.copy(CORE.with_suffix(".h"), folder)
    shutil.copy(SCAN.with_suffix(".h"), folder)
    test = tmp / "targets/s3/tests" / TEST.name
    shutil.copy(TEST, test)
    program = tmp / "test"
    run(os.environ.get("CC", "cc"), "-std=c17", "-g", "-fsanitize=address,undefined",
        "-fno-sanitize-recover=undefined", f"-I{ROOT}/tests", test, folder / "core.c", folder / "scan.c", "-o", program)
    try:
        done = subprocess.run([str(program)], capture_output=True, text=True, timeout=60)
    except subprocess.TimeoutExpired:
        return False, "timeout"
    return done.returncode == 0, done.stdout + done.stderr


def broken(tmp):
    sources = [CORE.read_text(), SCAN.read_text()]
    ok, output = passes(tmp, *sources)
    assert ok, output
    copies = [(0, what, edits, None) for what, edits in QUIET + OTHER]
    copies += [(0, f"{what}, blind", edits + [BLIND], "loud is") for what, edits in QUIET]
    copies += [(1, what, edits, None) for what, edits in SCANS]
    for which, what, edits, words in copies:
        text = sources[which]
        for old, new in edits:
            assert text.count(old) == 1, (what, old, text.count(old))
            text = text.replace(old, new)
        ok, output = passes(tmp, *(text if i == which else s for i, s in enumerate(sources)))
        assert not ok, f"not caught: {what}"
        assert words is None or words in output, f"caught, but not as loud: {what}\n{output}"
    print(f"{len(copies)} broken copies of core.c and scan.c are caught")


def main():
    with tempfile.TemporaryDirectory() as tmp:
        symbols(Path(tmp))
        driver(Path(tmp))
        broken(Path(tmp))
    includes()
    product()
    fault()
    tree()


if __name__ == "__main__":
    image(*sys.argv[2:]) if sys.argv[1:2] == ["--image"] else main()
