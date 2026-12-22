"""Checks that the passive Bluetooth LE receiver cannot transmit.

1. core.c needs nothing but the C library's memory functions, and scan.c
   only core.c besides: no link layer, no library, no ROM routine. For the
   host and, if the Xtensa toolchain is installed, for the device.
2. They include no header of the link layer or of a transmitting driver.
3. test_ble_core.c, whose model counts everything that could transmit,
   passes on both as they are and fails on every broken copy below. In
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
SCAN = CORE.with_name("scan.c")
TEST = ROOT / "targets/s3/tests/test_ble_core.c"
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
        extra = needs(cc, nm, flags, SCAN, tmp) - MAY_NEED - CORE_CALLS
        assert not extra, f"{name}: scan.c needs {sorted(extra)}"
        print(f"{name}: core.c calls nothing outside itself, scan.c only core.c")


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
        broken(Path(tmp))
    includes()


if __name__ == "__main__":
    main()
