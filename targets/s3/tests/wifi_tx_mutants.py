"""Breaks the Wi-Fi MAC driver on purpose and expects a test to fail for
each change. The sources are copied to a temporary folder, so the
working tree is never changed.

    python3 targets/s3/tests/wifi_tx_mutants.py
"""
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[3]
CC = os.environ.get("CC", "cc")
FLAGS = ["-std=c17", "-D_DEFAULT_SOURCE", "-O1", "-g", "-Wall", "-Wextra", "-Werror",
         "-Wno-unused-function", "-Wno-unused-parameter", "-Wno-unused-variable",
         "-Wno-unused-but-set-variable", "-fsanitize=address,undefined",
         "-fno-sanitize-recover=undefined", f"-I{ROOT}/tests"]

MUTANTS = [
    # The switch, the run and the limits.
    ("switch on by default", "mac_tx.h", "#define WIFI_MAC_TRANSMIT 0", "#define WIFI_MAC_TRANSMIT 1"),
    ("code outside the switch", "mac_tx.c", '#include "mac_tx.h"\n#if WIFI_MAC_TRANSMIT\n',
     '#include "mac.h"\nint wifi_tx_leftover(void);\nint wifi_tx_leftover(void) { return 1; }\n'
     '#include "mac_tx.h"\n#if WIFI_MAC_TRANSMIT\n'),
    ("send without a run", "mac_tx.c", "if (!t->armed || encrypt ||", "if (encrypt ||"),
    ("run without a power hook", "mac_tx.c", "t->broken || !t->config.power ||", "t->broken ||"),
    ("run ceiling ignored", "mac_tx.c", "run->frames > WIFI_TX_PER_RUN ||", ""),
    ("rate ceiling ignored", "mac_tx.c", "run->per_second > WIFI_TX_PER_SECOND ||", ""),
    ("frame limit off by one", "mac_tx.c", "t->used_frames >= t->run.frames",
     "t->used_frames > t->run.frames"),
    ("time limit ignored", "mac_tx.c",
     "return t->used_frames >= t->run.frames || now(t) - t->opened >= t->run.milliseconds;",
     "return t->used_frames >= t->run.frames;"),
    ("frames per second ignored", "mac_tx.c", "return now(t) - oldest < 1000;", "return false;"),
    ("frames per second off by one", "mac_tx.c", "t->stamp[(all - t->run.per_second) %",
     "t->stamp[(all - t->run.per_second - 1) %"),
    # The product's limits and runs that are renewed.
    ("product ceiling for attempts", "mac_tx.h", "WIFI_TX_PER_SECOND = 400", "WIFI_TX_PER_SECOND = 500"),
    ("product attempts not counted", "mac_tx.c", "attempts >= t->run.per_second || ", ""),
    ("time on the air ignored", "mac_tx.c", " || air > WIFI_TX_AIR_US / WIFI_TX_AIR_UNIT", ""),
    ("time of this frame ignored", "mac_tx.c", "unsigned attempts = 0, air = air_units(rate, length);",
     "unsigned attempts = 0, air = 0;"),
    ("a second one span short", "mac_tx.h", "1000 / WIFI_TX_SPAN_MS + 1", "1000 / WIFI_TX_SPAN_MS"),
    ("old spans kept", "mac_tx.c", "        t->span[t->span_at] = (wifi_tx_span_t){0};\n", ""),
    ("long pause wraps", "mac_tx.c", "    t->span_began += passed * WIFI_TX_SPAN_MS;\n", ""),
    ("every rate as 1 Mbit/s", "mac_tx.c", "    if (!ofdm(rate)) /*", "    rate = 0;\n    if (!ofdm(rate)) /*"),
    ("part of a symbol left out", "mac_tx.c", "8 * length + bits - 1) / bits", "8 * length) / bits"),
    ("used-up run renewed", "mac_tx.c", "    if (!t->armed || run_over(t))", "    if (!t->armed)"),
    ("closed run renewed", "mac_tx.c", "    if (!t->armed || run_over(t))", "    if (run_over(t) && t->armed)"),
    ("time not renewed", "mac_tx.c", "        return false;\n    t->opened = now(t);\n    t->used_frames = 0;\n    return true;",
     "        return false;\n    t->used_frames = 0;\n    return true;"),
    ("attempts not renewed", "mac_tx.c", "    t->used_frames = 0;\n    return true;", "    return true;"),
    ("power cap ignored", "mac_tx.c", "&& power <= t->config.power_cap", ""),
    ("unknown power accepted", "mac_tx.c", "power != WIFI_TX_NO_POWER &&", ""),
    ("power not asked for a repeat", "mac_tx.c", "if (!power_ok(t, s->channel, rate)) {",
     "if (!s->tries && !power_ok(t, s->channel, rate)) {"),
    ("channel 14", "mac_tx.c", "if (channel < 1 || channel > 13)", "if (channel < 1)"),
    ("foreign sender", "mac_tx.c", "memcmp(frame + 10, t->own, 6) ||", ""),
    ("encrypt accepted", "mac_tx.c", "if (!t->armed || encrypt ||", "if (!t->armed ||"),
    ("stuck hardware used again", "mac_tx.c", "    t->broken = true;\n", ""),
    # Automatic ACK.
    ("ACK without a run", "mac_tx.c", "on = on && t->armed &&", "on = on &&"),
    ("ACK left on after a run", "mac_tx.c", "    respond(t, false);\n    t->armed = false;",
     "    t->armed = false;"),
    ("ACK without a vouched power", "mac_tx.c",
     "t->have_own && power_ok(t, t->mac->channel, t->config.basic);", "t->have_own;"),
    ("ACK on while the channel changes", "mac_tx.c",
     "        return;\n    respond(t, false);\n    wifi_mac_channel", "        return;\n    wifi_mac_channel"),
    ("ACK during a scan", "mac_tx.c", "t->respond = valid && bssid;", "t->respond = valid;"),
    ("ACK on before the mask", "mac_tx.c", "wr(m, OWN_MASK_HIGH, 0xffff);",
     "wr(m, OWN_MASK_HIGH, 0x1ffff);"),
    ("ACK on while the address changes", "mac_tx.c", "    change(m, OWN_MASK_HIGH, OWN_ON, 0);\n", ""),
    ("filter follows at once, not with the frame", "mac_tx.c", "respond(t, s->respond);",
     "respond(t, t->respond);"),
    ("channel follows at once, not with the frame", "mac_tx.c", "tune(t, s->channel);",
     "tune(t, t->channel);"),
    ("receive driver leaves a filter on", "mac.c",
     "rd(m, ADDR_MASK_HIGH + 8 * i) & ~FILTER_ON", "rd(m, ADDR_MASK_HIGH + 8 * i)"),
    ("receive driver frees the queue", "mac.c", "    wr(m, INT_ENABLE, 0);",
     "    wr(m, INT_ENABLE, 0);\n    wr(m, 0xc50, 0);"),
    # Registers and descriptor.
    ("start before the length", "mac_tx.c", "    wr(m, START, start);\n",
     "    wr(m, START, start | QUEUE_VALID | QUEUE_ENABLE);\n"),
    ("interface word left alone", "mac_tx.c", "    change(m, PRIORITY, 1, 0);      /* interface 0 */\n", ""),
    ("duration written late", "mac_tx.c",
     "    wr(m, DURATION, duration | duration << 16);\n"
     "    change(m, LENGTH, 7u << 28 | 3 << 22 | 0x7ffff, (rate & 7) << 28 | 1 << 22 | length);\n",
     "    change(m, LENGTH, 7u << 28 | 3 << 22 | 0x7ffff, (rate & 7) << 28 | 1 << 22 | length);\n"
     "    wr(m, DURATION, duration | duration << 16);\n"),
    ("FCS not counted", "mac_tx.c", "unsigned length = s->size + FCS;", "unsigned length = s->size;"),
    ("ACK expected for a group frame", "mac_tx.c", "(to_group(frame) ? 0 : WANT_ACK)", "WANT_ACK"),
    ("no ACK expected", "mac_tx.c", "(to_group(frame) ? 0 : WANT_ACK)", "0"),
    ("wrong key selection", "mac_tx.c", "? KEY_SOFTWARE : 0", "? 0 : 0"),
    ("duration for a group frame", "mac_tx.c", "to_group(frame) ? 0 : ack_time(rate)", "ack_time(rate)"),
    ("tail not cleared", "mac_tx.c", "    memset(b + size, 0, FCS);\n", ""),
    ("frame not copied", "mac_tx.c", "    memcpy(b, frame, size);", "    memcpy(b, frame, size - 1);"),
    # Completion and recovery.
    ("done bit cleared first", "mac_tx.c",
     "        uint32_t result = rd(m, RESULT);\n        change(m, DONE_CLEAR, 0, done);\n",
     "        change(m, DONE_CLEAR, 0, done);\n        uint32_t result = rd(m, RESULT);\n"),
    ("no ACK taken as success", "mac_tx.c", "if (result == SENT) {",
     "if (result == SENT || result == NO_ACK) {"),
    ("no Retry bit", "mac_tx.c", "        frame[1] |= WIFI_RETRY;", "        ;"),
    ("Retry bit after a collision", "mac_tx.c",
     "        t->stats.collisions++;\n        again(t, false);",
     "        t->stats.collisions++;\n        again(t, true);"),
    ("retries without end", "mac_tx.c", "if (s->tries >= t->config.tries ||", "if (0 ||"),
    ("group frame repeated", "mac_tx.c", "|| (heard && to_group(frame))", ""),
    ("window never grows", "mac_tx.c", "t->window = t->window * 2 + 1;", "(void)0;"),
    ("window never shrinks", "mac_tx.c", "    t->used--;\n    t->window = WINDOW_MIN;", "    t->used--;"),
    ("deadline before the done bit", "mac_tx.c",
     "    uint32_t done = rd(m, DONE) & 0xf;\n",
     "    uint32_t done = t->flying && now(t) - t->started >= WIFI_TX_DEADLINE ? 0\n"
     "                    : rd(m, DONE) & 0xf;\n"),
    ("no deadline", "mac_tx.c", "if (!timeout && now(t) - t->started < WIFI_TX_DEADLINE)",
     "if (!timeout)"),
    ("take back without holding the medium", "mac_tx.c",
     "change(m, MEDIUM, MEDIUM_HELD, MEDIUM_HELD);", "(void)0;"),
    ("take back without the wait", "mac_tx.c",
     "    t->config.delay_us(m->config.context, 16);\n", ""),
    ("medium held for good", "mac_tx.c", "    change(m, MEDIUM, MEDIUM_HELD, 0);\n", ""),
    ("frame that left sent again", "mac_tx.c", "    if (back) {", "    if (1) {"),
    ("collision and timeout reports kept", "mac_tx.c", "mask, (uint32_t)QUEUE << kind);", "mask, 0);"),
    ("no lifetime", "mac_tx.c", "now(t) - s->queued >= WIFI_TX_LIFETIME", "0"),
    ("send() never collects", "mac_tx.c", "        serve(t);\n        if (!t->armed ||", "        if (!t->armed ||"),
    ("disarm leaves the frame", "mac_tx.c", "if (t->flying && take_back(t)) {", "if (t->flying) {"),
]


def killed(tree):
    """The first test that notices, or None."""
    wifi, tests = tree / "targets/s3/wifi", tree / "targets/s3/tests"
    # As S3_WIFI and S3_WIFI_SAE in the Makefile.
    s3 = tree / "targets/s3"
    every = sorted(str(p) for p in wifi.glob("*.c") if p.stem not in ("manager", "radio", "system"))
    every += [str(s3 / "crypto" / f"{x}.c") for x in ("bn", "bn_soft", "ec", "ec_map")]
    every += [str(s3 / "boot/loader/sha256.c")]
    mac = [str(wifi / "mac.c")]
    on = ["-DWIFI_MAC_TRANSMIT=1"]
    programs = (("test_wifi_mac", mac, []), ("test_wifi_tx", mac + [str(wifi / "mac_tx.c")], on),
                ("test_wifi_air", mac + [str(wifi / "mac_tx.c")], on + ["-DWIFI_TX_PRODUCT=1"]),
                ("wifi_tx_bridge", every, on))
    for name, sources, extra in programs:
        subprocess.run([CC, *FLAGS, *extra, "-o", str(tree / name), str(tests / f"{name}.c"),
                        *sources], check=True, capture_output=True)
    commands = (("receive model", [tree / "test_wifi_mac"]),
                ("transmit model", [tree / "test_wifi_tx"]),
                ("product limits", [tree / "test_wifi_air"]),
                ("switch check", [sys.executable, "-BS", tests / "wifi_quiet.py", tree]),
                ("access point", [sys.executable, "-BS", tests / "test_wifi_tx.py",
                                  tree / "wifi_tx_bridge"]))
    for what, command in commands:
        try:
            done = subprocess.run([str(c) for c in command], stdout=subprocess.DEVNULL,
                                  stderr=subprocess.DEVNULL, timeout=60)
        except subprocess.TimeoutExpired:
            return f"{what} (timeout)"
        if done.returncode:
            return what
    return None


def main():
    survivors = 0
    with tempfile.TemporaryDirectory() as tmp:
        for i, (what, name, old, new) in enumerate([("none", None, None, None)] + MUTANTS):
            tree = Path(tmp) / f"m{i}"
            for part in ("wifi", "tests"):
                (tree / "targets/s3" / part).mkdir(parents=True)
            for part in ("crypto", "boot/loader", "radio"):
                shutil.copytree(ROOT / "targets/s3" / part, tree / "targets/s3" / part)
            for p in (ROOT / "targets/s3").glob("*.h"):
                shutil.copy(p, tree / "targets/s3")
            shutil.copy(ROOT / "Makefile", tree)
            for part in ("components", "sdk"): # for wifi_quiet.py
                (tree / part).symlink_to(ROOT / part)
            for p in (ROOT / "targets/s3/wifi").glob("*.[ch]"):
                shutil.copy(p, tree / "targets/s3/wifi")
            for p in (ROOT / "targets/s3/tests").glob("*wifi*"):
                shutil.copy(p, tree / "targets/s3/tests")
            if name:
                path = tree / "targets/s3/wifi" / name
                text = path.read_text()
                assert text.count(old) == 1, (what, text.count(old))
                path.write_text(text.replace(old, new))
            by = killed(tree)
            shutil.rmtree(tree)
            if not name:
                assert by is None, f"the unmutated driver must pass, not fail in the {by}"
                print("unmutated: passes")
                continue
            print(f"{what}: {'caught by the ' + by if by else 'NOT CAUGHT'}", flush=True)
            survivors += by is None
    print(f"{len(MUTANTS) - survivors} of {len(MUTANTS)} caught")
    sys.exit(1 if survivors else 0)


if __name__ == "__main__":
    main()
