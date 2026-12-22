"""Breaks the Wi-Fi manager on purpose and expects a test to fail for each.
The sources are copied to a temporary folder, so the working tree is
never changed.

    python3 targets/s3/tests/wifi_manager_mutants.py [words of the ones to run]
"""
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[3]
MANAGER, STATION, NET, FRAME, SYSTEM = "wifi/manager.c", "wifi/station.c", "svc/net.c", "wifi/frame.c", "svc/system.c"
TASK = "wifi/system.c"  # Its own test sees it: the build with the rows hidden.

MUTANTS = [
    ("radio never goes off", MANAGER, "if (w.linger_on && past(w.linger))\n        w.linger_on = false;",
     ""),
    ("no goodbye", MANAGER, "if (w.phase > PHASE_STARTING)\n        wifi_disconnect(station());", ""),
    ("password stays after the join", MANAGER,
     "    known_put(n, &n->name);\n    drop_target();", "    known_put(n, &n->name);"),
    ("password stays after a failed join", MANAGER, "    leave();\n    drop_target();\n    if (w.joining) {",
     "    leave();\n    if (w.joining) {"),
    ("page not wiped", MANAGER, "    wifi_wipe(w.block, w.lent);\n", ""),
    ("known networks not moved to the front", MANAGER,
     "memmove(&k.list[1], &k.list[0], i * sizeof k.list[0]);", ""),
    ("place of the access point not stored", MANAGER, "    n->channel = b->channel;\n", ""),
    ("stored list not checked", MANAGER, "if (!valid(&k->list[i], k, kept))",
     "if (!valid(&k->list[i], k, kept) && 0)"),
    ("weakest known network chosen", MANAGER, "|| rssi > w.best_rssi)", "|| rssi < w.best_rssi)"),
    ("open twin accepted", MANAGER, " &&\n        n.locked == (w.secured >> known & 1)", ""),
    ("WPA2 copy hides WPA3", MANAGER, "bool better = sae && !had && w.best == known;",
     "bool better = false;"),
    ("WPA2 copy replaces WPA3", MANAGER, "((sae || !had) && ", "("),
    ("channels and words not sorted with the names", MANAGER,
     "            w.block->about[at] = w.block->about[at - 1];\n", ""),
    ("channel of the weaker access point kept", MANAGER,
     "        w.block->about[i] = (about_t){channel & 15, word & 7};\n",
     "        if (heard[i] == STALE)\n            w.block->about[i] = (about_t){channel & 15, word & 7};\n"),
    ("last signal of a channel in place of the strongest", MANAGER,
     "if (rssi > w.block->loudest[channel - 1])", "if (rssi)"),
    ("old signals stay for the next search", MANAGER,
     "    memset(w.block->loudest, STALE, sizeof w.block->loudest);\n", ""),
    ("half a search told", MANAGER, "return w.block && w.block->complete;", "return w.block;"),
    ("last search told while the next is asked for", MANAGER,
     "        if (w.block)\n            w.block->complete = false;\n        break;", "        break;"),
    ("what was in the memory told", MANAGER,
     "    w.block->complete = false; /* What was in it is somebody else's. */\n", ""),
    ("a search that is asked for not told", MANAGER, "return w.searching || w.jobs & JOB_SEARCH;",
     "return w.searching;"),
    ("enterprise called WPA2", MANAGER, "    uint8_t word = S3_WIFI_OTHER;", "    uint8_t word = S3_WIFI_WPA2;"),
    ("transition called WPA2", MANAGER, "            return S3_WIFI_WPA3;",
     "            word = S3_WIFI_WPA3;\n            break;"),
    ("WPA called open", MANAGER, "return b->wpa1 ? S3_WIFI_WPA :", "return"),
    ("joined network told before it is", MANAGER, "    if (w.phase != PHASE_ONLINE)\n        return false;\n    const",
     "    if (w.phase <= PHASE_STARTING)\n        return false;\n    const"),
    ("signal of the join told for ever", MANAGER, ".rssi = s->signal,", ".rssi = s->target.rssi,"),
    ("signal jumps with each beacon", STATION, "step = away / 4;", "step = away;"),
    ("signal stops before it arrives", STATION, "step ? step : (away > 0) - (away < 0)", "step"),
    ("signal starts from the last network's", STATION, "    s->signal = in_range(s->target.rssi);\n", ""),
    ("duplicates listed", MANAGER, "while (i < count && !same(&near[i].name, &n.name))",
     "while (i < count)"),
    ("list not sorted", MANAGER, "for (; at && heard[at - 1] < rssi; --at) {", "for (; 0; --at) {"),
    ("old networks stay listed", MANAGER, "if (rssi == STALE)", "if (0)"),
    ("unnamed networks listed", MANAGER, "    if (!any) {", "    if (!any && 0) {"),
    ("hidden networks not asked for", MANAGER, "s->config.active = true;", "s->config.active = false;"),
    ("ring thrown away after a search", MANAGER, "(got == BURST && !past(w.dwell + DRAIN))", "0"),
    ("wrong password retried", MANAGER, "fail(none ? LINK_WRONG_PASSWORD : w.why, !none);",
     "fail(none ? LINK_WRONG_PASSWORD : w.why, true);"),
    ("wrong password called absent", MANAGER, "        missed(LINK_WRONG_PASSWORD);",
     "        missed(LINK_OUT_OF_REACH);"),
    ("wrong password not passed over", MANAGER, "        w.wrong |= 1u << i;", "        w.why = reason;"),
    ("constant pause", MANAGER, "            wait *= 2;", "            wait *= 1;"),
    ("no reconnection", MANAGER, "w.again_on = retry && w.holders;", "w.again_on = retry && w.holders && 0;"),
    ("quick loss not counted", MANAGER, "if (w.now - w.since < SETTLED)", "if (0)"),
    ("no address timeout", MANAGER, "    } else if (past(w.deadline)) {", "    } else if (0) {"),
    ("switch ignored", MANAGER, "    if (!w.allowed) {", "    if (0) {"),
    ("busy radio polled", MANAGER, "for (unsigned i = 0; i < BURST && link_buffer(context); ++i) {",
     "for (unsigned i = 0; i < BURST && ((void)context, w.attached); ++i) {"),
    ("sends on the channel of a search", MANAGER, "return w.attached && !w.searching &&",
     "return w.attached &&"),
    ("no return from a search", MANAGER, "        d->set_channel(d->context, station()->channel);\n", ""),
    ("turns while idle", MANAGER, "    uint32_t due = UINT32_MAX, wait;", "    uint32_t due = WATCH, wait;"),
    ("typed time overwritten", MANAGER, "ask_time(w.jobs & JOB_SYNC || !svc_utc() ||",
     "ask_time(true || !svc_utc() ||"),
    ("daily connection while asleep", MANAGER, "w.allowed && w.awake &&", "w.allowed &&"),
    ("small page accepted", MANAGER, "size - lost < s3_wifi_need()", "size - lost < BLOCK"),
    ("no memory not retried", MANAGER, "w.reason == LINK_NO_MEMORY && w.holders", "0"),
    ("link left in the stack", NET, "    ip_detach(&net.ip, net.link);\n    net.link = NULL;\n", ""),
    ("cable accepted for services", NET, "|| link->private ||", "||"),
    ("time never asked again", NET, "net.clock = ask ? CLOCK_WAIT : CLOCK_SET;", "net.clock = ask ? CLOCK_SET : CLOCK_SET;"),
    ("header read after it is overwritten", FRAME, "header(out, WIFI_DATA, bssid, head + 6, head, sequence)",
     "header(out, WIFI_DATA, bssid, ether + 6, ether, sequence)"),
    ("services do not hold the radio", SYSTEM, "    s3_wifi_hold();", ""),
    ("stored switch starts a hidden radio", TASK, "    if (!shown)\n        s3_wifi_keep_off();\n", ""),
    ("hidden rows still answer", TASK, "if (!shown || s3_fiber_self())", "if (s3_fiber_self())"),
    ("other settings change the hidden clock switch", TASK,
     "    if (shown)\n        s3_wifi_clock(", "        s3_wifi_clock("),
]


def build(tree, name):
    program = "test_s3_wifi_hidden" if name == TASK else "wifi_manager_bridge"
    return subprocess.run(["make", "-C", str(tree), f"build/host/{program}"],
                          stdout=subprocess.DEVNULL, stderr=subprocess.PIPE, text=True)


def passes(tree, name):
    if name == TASK:
        return subprocess.run([tree / "build/host/test_s3_wifi_hidden"], stdout=subprocess.DEVNULL,
                              stderr=subprocess.PIPE, text=True, timeout=900)
    test = [sys.executable, "-BS", str(tree / "targets/s3/tests/test_wifi_manager.py"),
            str(tree / "build/host/wifi_manager_bridge"), "-f"]
    return subprocess.run(test, stdout=subprocess.DEVNULL, stderr=subprocess.PIPE, text=True,
                          timeout=900)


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
        for what, name, old, new in [("unmutated", None, "", "")] + chosen:
            path = tree / "targets/s3" / name if name else None
            text = path.read_text() if name else ""
            if name:
                assert text.count(old) == 1, (what, text.count(old))
                path.write_text(text.replace(old, new))
            made = build(tree, name)
            if made.returncode:
                sys.exit(f"{what}: does not build\n{made.stderr[-2000:]}")
            result = passes(tree, name)
            if name:
                path.write_text(text)
                failed = [line for line in result.stderr.splitlines() if line[:5] in ("FAIL:", "ERROR")]
                other = "test_wifi_system.c" if name == TASK else "the bridge"
                caught = failed[0].split()[1] if failed else other if result.returncode else None
                print(f"{what}: {'caught by ' + caught if caught else 'NOT CAUGHT'}", flush=True)
                survivors += not caught
            else:
                assert result.returncode == 0, result.stderr[-2000:]
                print("unmutated: passes", flush=True)
    sys.exit(1 if survivors else 0)


if __name__ == "__main__":
    main()
