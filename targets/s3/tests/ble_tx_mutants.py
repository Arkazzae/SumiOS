"""Breaks the Bluetooth LE peripheral driver on purpose and expects
test_ble_peripheral.c to fail for each change. Then the same for the hold and
release of the transmitter, txdata.c and txpath.c, with test_ble_txpath.c. The
sources are copied to a temporary folder, so the working tree is never changed.

    python3 targets/s3/tests/ble_tx_mutants.py [text in the mutant's name]
"""
from concurrent.futures import ThreadPoolExecutor
import os
from pathlib import Path
import re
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

# The hold and release of the transmitter, against test_ble_txpath.c.
PATH = [
    ("txpath.c", "released although a channel has no power", "!all_bound(t, d) ||\n        !intact(t, phy)", "!intact(t, phy)"),
    ("txpath.c", "released without a look at the registers", " ||\n        !intact(t, phy))", ")"),
    ("txpath.c", "digital gain not read", "for (unsigned i = 0; i < DIGITAL_WORDS; ++i)", "for (unsigned i = 0; i < DIGITAL_WORDS - 1; ++i)"),
    ("txpath.c", "gain memory's place not read", "(rd(phy, FE_BASE) >> 18 & 0xFFu) == TX_BASE && ", ""),
    ("txpath.c", "test tone not read", " && !(rd(phy, TONE) & TONE_ON)", ""),
    ("txpath.c", "TX range not read", "rd(phy, RANGE_ON_OFF) == t->path.range[0] && ", ""),
    ("txpath.c", "PA range not read", " && rd(phy, RANGE_PA) == t->path.range[1]", ""),
    ("txpath.c", "RF line not read", "!(rd(phy, LINES_4) & 0x1FFu) && ", ""),
    ("txpath.c", "PA line not read", "!(rd(phy, LINES_5) & 0x3FFFFu) && ", ""),
    ("txpath.c", "half of the PA lines not read", "& 0x3FFFFu", "& 0x1FFu"),
    ("txpath.c", "another set-up released", "t->path.setting != d->evidence.setting ||\n        ", ""),
    ("txpath.c", "another level released", " || t->path.gain.digital != d->level.digital", ""),
    ("txpath.c", "a stopped PHY released", "!phy->started || ", ""),
    ("txpath.c", "release not read back", "(rd(phy, STEPS) & STEPS_PA) != STEPS_PA || ", ""),
    ("txpath.c", "force not read back", " || rd(phy, FORCE) & FORCE_TX) {", ") {"),
    ("txpath.c", "hold without the force", "    field(phy, FORCE, FORCE_TX, FORCE_OFF);\n", ""),
    ("txpath.c", "hold without the PA steps", "    field(phy, STEPS, STEPS_PA, 0);\n", ""),
    ("txpath.c", "hold still counts as released", "    t->released = false;\n", ""),
    ("txpath.c", "touched without power", "    if (t->path.cut)\n        return;\n", ""),
    ("txpath.c", "lines not cleared at the end", "        phy_tx_off(&t->path);\n", "        ;\n"),
    ("txpath.c", "too warm goes on", "    ble_tx_hold(t, phy);\n    return false;\n}\n\nint", "    return false;\n}\n\nint"),
    ("txpath.c", "warm releases by itself", "t->released && all_bound(t, d)", "all_bound(t, d)"),
    ("txpath.c", "the new temperature not taken", "    phy_temperature(phy);\n    t->tsens_raw = phy->tsens_raw;\n", "    phy_temperature(phy);\n"),
    ("txpath.c", "power while held", "t->released ? ble_tx_bound(d, mhz, gain, t->tsens_raw) : BLE_PERIPHERAL_NO_POWER", "ble_tx_bound(d, mhz, gain, t->tsens_raw)"),
    ("txpath.c", "set-up without data", "ble_tx_complete(d) && phy_tx_open(", "phy_tx_open("),
    ("txdata.c", "evidence of another set-up", " ||\n        d->evidence.setting != phy_tx_setting(&d->cal))", ")"),
    ("txdata.c", "evidence of another gain", "d->evidence.gain.pa != d->level.pa || ", ""),
    ("txdata.c", "evidence of another digital gain", " || d->evidence.gain.digital != d->level.digital", ""),
    ("txdata.c", "no advertising channels asked for", "return advertising == 3;", "return true;"),
    ("txdata.c", "points out of order", "(i && mhz <= d->point[i - 1].mhz)", "0"),
    ("txdata.c", "no timing needed", "!d->timing_count || ", ""),
    ("txdata.c", "too little margin", " || e->margin < least", ""),
    ("txdata.c", "no lower bound", " || measured < PHY_TX_FLOOR", ""),
    ("txdata.c", "no reading accepted", " || !tsens_raw", ""),
    ("txdata.c", "no reading in the evidence", " || !e->tsens_raw", ""),
    ("txdata.c", "margin not added", "measured + e->margin + BLE_TX_SPREAD", "measured + BLE_TX_SPREAD"),
    ("txdata.c", "spread not added", "e->margin + BLE_TX_SPREAD", "e->margin"),
    ("txdata.c", "drift not added", "    if (beyond > 0)\n", "    if (0)\n"),
    ("txdata.c", "colder is no drift", "(moved < 0 ? -moved : moved)", "moved"),
    ("txdata.c", "no ceiling", "power <= BLE_PERIPHERAL_CEILING ? power : BLE_PERIPHERAL_NO_POWER", "power"),
    ("txdata.c", "the lower neighbour", "p[-1].measured > p->measured", "p[-1].measured < p->measured"),
    ("txdata.c", "any gain", "    if (gain != d->gain)\n        return BLE_PERIPHERAL_NO_POWER;\n", ""),
    ("txdata.c", "below the first point", "        if (p->mhz > mhz && !i)\n            break;\n",
     "        if (p->mhz > mhz && !i)\n            return bound(d, p->measured, tsens_raw);\n"),
    ("txdata.c", "substitution with few frames", "\n               e->frames >= PHY_TX_FRAMES ?", "\n               1 ?"),
]
PATH_FIXED = ["radio/phy/txpower.c", "radio/phy/analog.c", "tests/test_ble_txpath.c", "ble/txdata.c", "ble/txpath.c"]
# As the Makefile builds that test.
PATH_FLAGS = re.search(r"/test_s3_ble_txpath:.*?((?: -DPHY_\w+=\d+)+)", (ROOT / "Makefile").read_text(), re.S)[1].split()


def compile_(source, out, *more):
    subprocess.run([CC, *FLAGS, *more, "-c", str(source), "-o", str(out)], check=True, capture_output=True)


def fails(tmp, i, text, objects, name="peripheral.c", *more):
    folder = tmp / f"m{i}" / "ble"
    folder.mkdir(parents=True)
    for header in (S3 / "ble").glob("*.h"):
        shutil.copy(header, folder)
    (folder.parent / "wifi").symlink_to(S3 / "wifi")
    (folder.parent / "crypto").symlink_to(S3 / "crypto")
    for other in ("radio", "tests"):
        (folder.parent / other).symlink_to(S3 / other)
    (folder / name).write_text(text)
    compile_(folder / name, folder / "changed.o", *more)
    program = folder / "test"
    subprocess.run([CC, *FLAGS, "-o", str(program), str(folder / "changed.o"), *map(str, objects)],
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
    paths = [("txpath.c", "none", (S3 / "ble/txpath.c").read_text())]
    for name, what, old, new in PATH:
        text = (S3 / "ble" / name).read_text()
        assert text.count(old) == 1, (what, text.count(old))
        if word in what:
            paths.append((name, what, text.replace(old, new)))
    survivors = 0
    with tempfile.TemporaryDirectory() as tmp, ThreadPoolExecutor(2) as pool:
        tmp = Path(tmp)
        objects = [tmp / f"{i}.o" for i in range(len(FIXED))]
        list(pool.map(compile_, [S3 / f for f in FIXED], objects))
        results = list(pool.map(lambda x: fails(tmp, x[0], x[1][1], objects), enumerate(jobs)))
        parts = {f: tmp / f"path{i}.o" for i, f in enumerate(PATH_FIXED)}
        list(pool.map(lambda f: compile_(S3 / f, parts[f], *PATH_FLAGS), PATH_FIXED))
        results += pool.map(lambda x: fails(tmp, len(jobs) + x[0], x[1][2], [o for f, o in parts.items() if f != f"ble/{x[1][0]}"],
                                            x[1][0], *PATH_FLAGS), enumerate(paths))
        for (what, _), how in zip(jobs + [(what, 0) for _, what, _ in paths], results):
            if what == "none":
                assert how is None, f"the code as it is must pass: {how}"
                continue
            print(f"{what}: {'caught, ' + how if how else 'NOT CAUGHT'}", flush=True)
            survivors += how is None
    print(f"{len(jobs) + len(paths) - 2 - survivors} of {len(jobs) + len(paths) - 2} caught")
    sys.exit(1 if survivors else 0)


if __name__ == "__main__":
    main()
