"""Breaks one rule at a time in the bridge between the system and the closed
Wi-Fi driver, and expects a test to fail for each. The sources are copied to a
temporary folder, so the working tree is never changed. wpa_supplicant's own
files have to be fetched already.

    python3 targets/s3/tests/vendor_network_mutants.py [text in the mutant's name or file]
"""
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[3]
BUILD = "build/host"
BRIDGE = f"{BUILD}/vendor_network_bridge"

# The last word is the test that has to see it.
MUTANTS = [
    # CPU0
    ("a slot is free while it is sent", "air.c", "    vn_busy[q.slot] = 1;            /* before CPU1 can clear it */\n", "",
     "test_slots_in_turn"),
    ("a frame is never given back", "air.c", "    ask(&a.held, sizeof a.held);\n", "", "test_download_under_tls"),
    ("the word of an old link counts", "air.c", "if (!s || l->turn != a.turn || (", "if (!s || (", "test_end_of_the_old_link"),
    ("the end of an old search counts", "air.c",
     "        if (a.look && packet[1] == a.look) {\n            a.look = 0;", "        if (a.look) {\n            a.look = 0;",
     "test_end_of_the_old_search"),
    ("the password stays after the join", "air.c",
     "    vault_wipe(s->password, sizeof s->password);\n    s->state = WIFI_CONNECTED;", "    s->state = WIFI_CONNECTED;",
     "test_password_leaves_memory"),
    ("a password goes to an open network", "air.c", "j.least = !s->password[0] ? VS_OPEN : s->strict",
     "j.least = s->password[0] ? VS_OPEN : s->strict", "test_never_with_less"),
    ("WPA2 where WPA3 was seen", "air.c", "s->strict ? VS_WPA3 : VS_WPA2", "VS_WPA2", "test_never_with_less"),
    ("one refused key is a wrong password", "air.c", "DOUBTS = 2,", "DOUBTS = 1,", "test_wrong_password_or_absent"),
    ("a wrong password is tried for ever", "air.c", "DOUBTS = 2,", "DOUBTS = 200,", "test_wrong_password_or_absent"),
    ("no rest between two attempts", "air.c", "s->deadline = now() + s->backoff;", "s->deadline = now();",
     "test_the_library_says_no"),
    ("a cipher we do not have", "air.c", "if (!b.has_rsn || ccmp)\n", "if (true || ccmp)\n", "test_cipher_we_do_not_have"),
    ("the signal of the join stays", "air.c", "if (s->state == WIFI_CONNECTED && vn_facts.rssi)", "if (false)",
     "test_joined_signal"),
    ("a silent CPU1 is waited for", "air.c", "state == VA_ON ? VA_SILENT_MS", "state == VA_ON ? UINT32_MAX",
     "test_death_at_every_point"),
    ("a start without an end", "air.c", "state == VA_STARTING ? VA_START_MS", "state == VA_STARTING ? UINT32_MAX",
     "test_death_at_every_point"),
    ("a stop without an end", "air.c", "VA_SILENT_MS : VA_STOP_MS", "VA_SILENT_MS : UINT32_MAX", "test_death_during_the_stop"),
    ("a fault looks like silence", "air.c", "    if (vp_fault.kind)\n        finish(VA_FAULT);\n    else if (vn_facts",
     "    if (vn_facts", "test_death_at_every_point"),
    ("the ROM's delays stay too short", "air.c", "    esp_rom_set_cpu_ticks_per_us(s3_ticks_us); ", "    ",
     "test_download_under_tls"),
    ("the radio is not cut", "air.c", "    vr_cut();                       /* the MAC writes into the memory until then */\n", "",
     "test_death_at_every_point"),
    ("the memory goes back as it is", "air.c", "    memset(a.memory, 0, a.size);\n", "", "test_password_leaves_memory"),
    ("the supplicant's keys stay", "air.c", "    vd_load();                      /* the supplicant's keys, wherever it was */\n", "",
     "test_password_leaves_memory"),
    ("letters in the log", "tell.c", "            return (int32_t)at;\n    return 0;", "            return (int32_t)at;\n    return (int32_t)at;",
     "test_fault_at_letters"),
    # CPU1
    ("more frames than the heap can hold", "network.c", "n.open && n.held < VN_HELD && size", "n.open && size", "test_flood"),
    ("a refused frame is lost", "network.c", "    if (!ok)\n        esp_wifi_internal_free_rx_buffer(buffer);\n", "", "test_flood"),
    ("a returned frame is lost", "network.c",
     "            esp_wifi_internal_free_rx_buffer(((const vn_frame_t *)(const void *)packet)->buffer);\n", "",
     "test_download_under_tls"),
    ("a slot is never free again", "network.c", "    __atomic_store_n(&vn_busy[s->slot], 0, __ATOMIC_RELEASE);\n", "",
     "test_download_under_tls"),
    ("a full transmitter loses the frame", "network.c", "        if (error != WA_NO_MEMORY)\n            break;", "        break;",
     "test_slots_in_turn"),
    ("the ring overflows in a search", "network.c", "while (room() < VN_ROOM + sizeof h && !closing)", "while (false)",
     "test_many_networks"),
    ("a join in the middle of a search", "network.c",
     "        if (n.join && n.looking)\n            looked(false);              /* it does not join while it looks */\n", "",
     "test_join_in_a_search"),
    ("the password stays in the packet", "network.c", "        wipe(packet, size);\n", "", "test_password_leaves_memory"),
    ("the password stays in the wish", "network.c",
     "            wipe(&n.wish, sizeof n.wish);\n            link = vs_link.state;", "            link = vs_link.state;",
     "test_password_leaves_memory"),
    ("it goes without a word", "network.c", "        vs_leave();\n    vs_settled(", "        ;\n    vs_settled(", "test_goodbye"),
    ("frames that CPU0 reads are not waited for", "network.c", "n.held && ms < VN_GOODBYE_MS", "n.held && ms > VN_GOODBYE_MS",
     "test_stop_in_every_phase"),
    ("a link that does not end", "network.c", "if (link == VS_LEAVING && passed(n.since, LEAVE_MS))", "if (false)",
     "test_link_that_does_not_end"),
]


def failure(tree, test=None):
    """The first test that fails, or None."""
    (tree / BRIDGE).unlink(missing_ok=True)
    built = subprocess.run(["make", "-j2", "WARN=-w", BRIDGE], cwd=tree, capture_output=True, text=True)
    if built.returncode:
        sys.exit(f"it does not compile:\n{built.stderr[-2000:]}")
    command = [sys.executable, "-BS", "targets/s3/tests/test_vendor_network.py", BRIDGE, "-f"]
    command += [f"NetworkTest.{test}"] if test else []
    try:
        run = subprocess.run(command, cwd=tree, stdout=subprocess.DEVNULL, stderr=subprocess.PIPE, text=True, timeout=900)
    except subprocess.TimeoutExpired:
        return f"{test or 'the tests'} did not end"
    if not run.returncode:
        return None
    which = [line.split()[1] for line in run.stderr.splitlines() if line.startswith(("FAIL:", "ERROR:"))]
    return which[0] if which else "the bridge"


def main():
    word = sys.argv[1] if len(sys.argv) > 1 else ""
    alive = 0
    with tempfile.TemporaryDirectory() as tmp:
        tree = Path(tmp)
        shutil.copytree(ROOT / "targets", tree / "targets")
        shutil.copy(ROOT / "Makefile", tree)
        for name in ("apps", "components", "sdk", "tests", "tools", "examples", "store", "updates", "version.txt"):
            os.symlink(ROOT / name, tree / name)
        (tree / "build").mkdir()
        os.symlink(ROOT / "build/vendor", tree / "build/vendor")
        bad = failure(tree)
        if bad:
            sys.exit(f"without a change: {bad}")
        for what, name, old, new, test in MUTANTS:
            if word and word not in what and word != name:
                continue
            path = tree / "targets/s3/vendor" / name
            text = path.read_text()
            if text.count(old) != 1:
                sys.exit(f"{what}: {text.count(old)} places in {name}")
            path.write_text(text.replace(old, new))
            how = failure(tree, test)
            path.write_text(text)
            print(f"{'ok   ' if how else 'ALIVE'} {name}: {what}{f' ({how})' if how else ''}", flush=True)
            alive += not how
    sys.exit(f"{alive} not noticed" if alive else 0)


if __name__ == "__main__":
    main()
