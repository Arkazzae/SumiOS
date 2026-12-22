"""Checks that the passive Bluetooth LE receiver cannot transmit.

1. core.c needs nothing but the C library's memory functions: no link
   layer, no library, no ROM routine. For the host and, if the Xtensa
   toolchain is installed, for the device.
2. It includes no header of the link layer or of a transmitting driver.
3. test_ble_core.c, whose model counts everything that could transmit,
   passes on core.c as it is and fails on every broken copy below. In
   the "blind" copies the driver's own check is removed too, so that the
   model has to notice.

    python3 targets/s3/tests/ble_quiet.py
"""
import os
from pathlib import Path
import re
import shutil
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[3]
CORE = ROOT / "targets/s3/ble/core.c"
TEST = ROOT / "targets/s3/tests/test_ble_core.c"
# A compiler may turn plain C into a call of any of these.
MAY_NEED = {"memcmp", "memcpy", "memmove", "memset"}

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


def symbols(tmp):
    control = tmp / "control.c"
    control.write_text("void ble_ll_start(void); void f(void) { ble_ll_start(); }\n")
    tools = [("host", os.environ.get("CC", "cc"), os.environ.get("NM", "nm"), ["-Os"])]
    if xtensa("gcc"):
        tools.append(("device", xtensa("gcc"), xtensa("nm"), ["-Os", "-ffreestanding", "-mlongcalls"]))
    else:
        print("device: skipped, no Xtensa toolchain")
    for name, cc, nm, flags in tools:
        assert needs(cc, nm, flags, control, tmp) == {"ble_ll_start"}, "the control was not seen"
        extra = needs(cc, nm, flags, CORE, tmp) - MAY_NEED
        assert not extra, f"{name}: core.c needs {sorted(extra)}"
        print(f"{name}: core.c calls nothing outside itself")


def includes():
    for path, allowed in ((CORE, {"core.h", "stddef.h"}),
                          (CORE.with_suffix(".h"), {"stdbool.h", "stdint.h"})):
        found = set(re.findall(r'#\s*include\s*[<"]([^>"]+)', path.read_text()))
        assert found == allowed, (path.name, found)


def passes(tmp, source):
    folder = tmp / "targets/s3/ble"
    folder.mkdir(parents=True, exist_ok=True)
    (tmp / "targets/s3/tests").mkdir(exist_ok=True)
    (folder / "core.c").write_text(source)
    shutil.copy(CORE.with_suffix(".h"), folder)
    test = tmp / "targets/s3/tests" / TEST.name
    shutil.copy(TEST, test)
    program = tmp / "test"
    run(os.environ.get("CC", "cc"), "-std=c17", "-g", "-fsanitize=address,undefined",
        "-fno-sanitize-recover=undefined", f"-I{ROOT}/tests", test, folder / "core.c", "-o", program)
    try:
        done = subprocess.run([str(program)], capture_output=True, text=True, timeout=60)
    except subprocess.TimeoutExpired:
        return False, "timeout"
    return done.returncode == 0, done.stdout + done.stderr


def broken(tmp):
    source = CORE.read_text()
    ok, output = passes(tmp, source)
    assert ok, output
    copies = [(what, edits, None) for what, edits in QUIET + OTHER]
    copies += [(f"{what}, blind", edits + [BLIND], "loud is") for what, edits in QUIET]
    for what, edits, words in copies:
        text = source
        for old, new in edits:
            assert text.count(old) == 1, (what, old, text.count(old))
            text = text.replace(old, new)
        ok, output = passes(tmp, text)
        assert not ok, f"not caught: {what}"
        assert words is None or words in output, f"caught, but not as loud: {what}\n{output}"
    print(f"{len(copies)} broken copies of core.c are caught")


def main():
    with tempfile.TemporaryDirectory() as tmp:
        symbols(Path(tmp))
        broken(Path(tmp))
    includes()


if __name__ == "__main__":
    main()
