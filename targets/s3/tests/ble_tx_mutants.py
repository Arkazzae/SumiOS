"""Breaks the Bluetooth LE peripheral driver on purpose and expects
test_ble_peripheral.c to fail for each change. The sources are copied to a
temporary folder, so the working tree is never changed.

    python3 targets/s3/tests/ble_tx_mutants.py [text in the mutant's name]
"""
from concurrent.futures import ThreadPoolExecutor
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[3]
S3 = ROOT / "targets/s3"
CC = os.environ.get("CC", "cc")
FLAGS = ["-std=c17", "-D_DEFAULT_SOURCE", "-O1", "-g", "-w", "-fsanitize=address,undefined",
         "-fno-sanitize-recover=undefined", f"-I{ROOT}/tests", "-DBLE_TRANSMIT=1", "-DS3_BLE_TX=1"]
FIXED = ["tests/ble_registers.c", "tests/ble_core.c", "tests/test_ble_peripheral.c", "ble/ll.c",
         "ble/channel.c", "ble/ccm.c", "ble/crypto.c", "wifi/crypto.c"]

MUTANTS = [
    # Power, and who may send.
    ("vouch before fill", "!config->fill(config->context) || !config->vouch(config->context)",
     "!config->vouch(config->context) || !config->fill(config->context)"),
    ("no fill", "!config->fill(config->context) || ", ""),
    ("a failed vouch ignored", "|| !config->vouch(config->context) ||", "|| (config->vouch(config->context), 0) ||"),
    ("not every channel asked for", "for (unsigned i = 0; i < 40; i++)\n        if (!vouched(p, i))",
     "for (unsigned i = 0; i < 0; i++)\n        if (!vouched(p, i))"),
    ("no question per event", " && vouched(p, e->channel);", ";"),
    ("no ceiling", " && power <= BLE_PERIPHERAL_CEILING", ""),
    ("missing power accepted", "power > BLE_PERIPHERAL_NO_POWER && ", ""),
    ("start without silence", "    config->silence(config->context);\n    if (!reset(p))", "    if (!reset(p))"),
    ("off without silence", "    p->config.silence(p->config.context);\n    reset(p);", "    reset(p);"),
    ("silence after the reset", "    p->config.silence(p->config.context);\n    reset(p);\n    unmap(p);",
     "    reset(p);\n    unmap(p);\n    p->config.silence(p->config.context);"),
    ("software's channel accepted", "rd(p, HOP_CHANNEL) & HOP_SOFTWARE || ", ""),
    ("no transmit timing needed", " || !c->timing || !c->timing_count", ""),
    ("any register from outside", "f->offset < 0x080 || f->offset > 0x09c || ", ""),
    ("test register left alone", "    wr(p, RF_TEST, 0);\n", ""),
    # Times.
    ("window not opened early", "? BLE_PERIPHERAL_DEAF_US : 0;", "? 0 : 0;"),
    ("window not longer", "uint32_t window = BLE_PERIPHERAL_DEAF_US + e->window;", "uint32_t window = e->window;"),
    ("windows in slots too early", ": window <= 2 * WINDOW_LONGEST ? WINDOW_LONGEST", ": 0 ? WINDOW_LONGEST"),
    ("windows of 2 us taken for granted", "window <= WINDOW_LONGEST ? window\n", "window <= WINDOW_LONGEST ? window / 2\n"),
    ("late kick", "if (!good || distance(p, p->opening) < 2 * KICK_US) {", "if (!good) {"),
    ("kick later than the core allows", "    KICK_US = 175,", "    KICK_US = 140,"),
    ("no time limit", "    p->state = RUNNING;\n    wr(p, KICK, TOP | p->programmed);",
     "    p->state = RUNNING;\n    wr(p, KICK, TOP | p->programmed);\n    timer_off(p);\n    return;"),
    ("a passed timer waits a day", "if (distance(p, at) > 0 || rd(p, INT_STATUS) & INT_TIMER)", "if (1)"),
    ("clock not extended", "p->slots += (slots - p->clock) & CLOCK_MASK;", "p->slots = slots;"),
    ("time of a reset not counted", "    p->slots += passed <= RESET_SLOTS ? passed : 1;\n", ""),
    ("a clock set back counted as a day", "passed <= RESET_SLOTS ? passed : 1", "passed"),
    ("clock read after the reset", "    if (begun)\n        finish(p);", "    sample(p);\n    if (begun)\n        finish(p);"),
    ("event not taken back", "bool idle = reset(p);", "bool idle = true;"),
    ("anchor from the access address", "uint32_t time = stamped(p, d) - PREAMBLE_US;", "uint32_t time = stamped(p, d);"),
    ("any packet taken for the anchor", "- p->event->window) <= ANCHOR_US;", "- p->event->window) <= 1 << 30;"),
    ("CONNECT_IND time without its length", "stamped(p, d) + (2 + 34 + 3) * 8", "stamped(p, d)"),
    # Channels and formats.
    ("hop not undone", "(e->channel + 37 - HOP) % 37", "e->channel % 37"),
    ("advertising on the next channel", "e->channel == 37 ? 39 : e->channel - 1", "e->channel"),
    ("all advertising channels in the map", "(uint16_t)(1u << (5 + e->channel - 37))", "7u << 5"),
    ("our address type lost", "e->tx[0][0] & 0x40 ? OWN_RANDOM : 0", "0"),
    ("no scan response", "    load(p, 1, 0, e->tx[1], 0, 0);", "    load(p, 1, 0, e->tx[0], 0, 0);"),
    # PDUs.
    ("sequence bits not handed over", "(l->nesn ? NESN : 0) | (l->sn ? SN : 0)", "0"),
    ("last empty PDU forgotten", "(l->last == 1 && !p->blind ? LAST_EMPTY : 0)", "0"),
    ("PDUs of an old link delivered", "    while (!event->link && p->pending)\n        release(p);", "    while (0)\n        release(p);"),
    ("waiting PDUs lost in a reset", "for (unsigned n = p->pending; n < BLE_PERIPHERAL_BUFFERS; n++) {",
     "p->pending = 0;\n    for (unsigned n = 0; n < BLE_PERIPHERAL_BUFFERS; n++) {"),
    ("receive pointer at the start of the ring", "((p->head + p->pending) % BLE_PERIPHERAL_BUFFERS));\n    for (unsigned i = 0; i < p->config",
     "0);\n    for (unsigned i = 0; i < p->config"),
    ("repeated PDUs delivered", "    if ((head >> 3 & 1) != p->nesn)\n        return 0;", "    if (0)\n        return 0;"),
    ("damaged PDUs delivered", "    if (status & RX_ERRORS)\n        return 0;", ""),
    ("SCAN_REQ taken for CONNECT_IND", "(head & 0xf) != 5 || size != 34 || ", ""),
    ("overrun not seen", "if (b[BUFFER_SIZE - k] != CANARY) {", "if (0) {"),
    ("an overrun keeps the link", "r->mic_failed = link;", ""),
    ("ring overtaken", "if (r->received == p->event->rx_count)\n                break;", "if (r->received == p->event->rx_count)\n                size = 0;"),
    ("nothing heard while every buffer is full", "        p->result.valid |= p->blind && cs[CS_SEQUENCE] & LAST_EMPTY;\n", ""),
    ("an empty PDU forgotten in a silent event", ": p->blind && !answered ? l->last : 0;", ": 0;"),
    ("a silent event taken for heard", "p->blind && cs[CS_SEQUENCE] & LAST_EMPTY;", "p->blind;"),
    ("acknowledgements not counted", "p->memory->send[p->result.acked][0] & DONE)", "0)"),
    # The ends.
    ("skipped event reported as run", "        p->memory->table[ENTRY_UNITS * p->programmed] = ENTRY_IDLE;\n        p->result.missed = true;",
     "        p->memory->table[ENTRY_UNITS * p->programmed] = ENTRY_IDLE;"),
    ("cancel leaves the timer's event", "    bool gone = p->state == WAITING || p->state == MISSED;", "    bool gone = p->state == WAITING;"),
    ("cancelled event reported", "        p->quietly = true;\n", ""),
    ("cancel does not wait", "    while (p->state == RUNNING) {", "    while (0) {"),
    ("abort bit left set", "        put(p, CONTROL, ADVERTISING_ABORT, 0);", "        ;"),
    ("keys left after stop", "    clear(p->memory);\n    for", "    for"),
    ("mapping left after stop", "    reset(p);\n    unmap(p);", "    reset(p);"),
    ("arbiter not put back", "    put(p, ARBITER.address, ARBITER.mask, p->arbiter);", ""),
    ("stop() while an interrupt runs", "    uint32_t held = hold(p);\n    off(p, BLE_CORE_OK);\n    restore(p, held);", "    off(p, BLE_CORE_OK);\n    p->state = IDLE;"),
    ("a dead core not reported", "        p->broken = true;\n        p->config.notify(p->config.context);\n", "        p->broken = true;\n"),
    ("version ignored", "if (rd(p, VERSION) != BLE_CORE_VERSION)", "if (0)"),
    ("mapping not read back", "if (rd(p, MAP + 4 * m) != word)", "if (0)"),
    ("a stopped clock accepted", "if (i == BLE_CORE_SPIN || !read_clock(p, &now))\n            return BLE_CORE_NO_CLOCK;\n        if (now != first)", "if (!read_clock(p, &now))\n            return BLE_CORE_NO_CLOCK;\n        if (1)"),
]


def compile_(source, out):
    subprocess.run([CC, *FLAGS, "-c", str(source), "-o", str(out)], check=True, capture_output=True)


def fails(tmp, i, text, objects):
    folder = tmp / f"m{i}" / "ble"
    folder.mkdir(parents=True)
    for header in (S3 / "ble").glob("*.h"):
        shutil.copy(header, folder)
    (folder.parent / "wifi").symlink_to(S3 / "wifi")
    (folder.parent / "crypto").symlink_to(S3 / "crypto")
    (folder / "peripheral.c").write_text(text)
    compile_(folder / "peripheral.c", folder / "peripheral.o")
    program = folder / "test"
    subprocess.run([CC, *FLAGS, "-o", str(program), str(folder / "peripheral.o"), *map(str, objects)],
                   check=True, capture_output=True)
    try:
        done = subprocess.run([str(program)], capture_output=True, text=True, errors="replace", timeout=60)
    except subprocess.TimeoutExpired:
        return "did not end"
    if not done.returncode:
        return None
    return next((x for x in (done.stdout + done.stderr).splitlines() if x.strip()), "failed")[-110:]


def main():
    word = sys.argv[1] if len(sys.argv) > 1 else ""
    source = (S3 / "ble/peripheral.c").read_text()
    jobs = [("none", source)]
    for what, old, new in MUTANTS:
        assert source.count(old) == 1, (what, source.count(old))
        if word in what:
            jobs.append((what, source.replace(old, new)))
    survivors = 0
    with tempfile.TemporaryDirectory() as tmp, ThreadPoolExecutor(2) as pool:
        tmp = Path(tmp)
        objects = [tmp / f"{i}.o" for i in range(len(FIXED))]
        list(pool.map(compile_, [S3 / f for f in FIXED], objects))
        results = pool.map(lambda x: fails(tmp, x[0], x[1][1], objects), enumerate(jobs))
        for (what, _), how in zip(jobs, results):
            if what == "none":
                assert how is None, f"the driver as it is must pass: {how}"
                continue
            print(f"{what}: {'caught, ' + how if how else 'NOT CAUGHT'}", flush=True)
            survivors += how is None
    print(f"{len(jobs) - 1 - survivors} of {len(jobs) - 1} caught")
    sys.exit(1 if survivors else 0)


if __name__ == "__main__":
    main()
