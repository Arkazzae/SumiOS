"""Breaks checks of the BLE host and rules of the link layer on purpose and
expects a test to fail for each. The sources are copied to a temporary folder, so the
working tree is never changed.

    python3 targets/s3/tests/ble_mutants.py [text in the mutant's name or file]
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
         "-fsanitize=address,undefined", "-fno-sanitize-recover=undefined",
         f"-I{ROOT}/tests"]

MUTANTS = [
    ("DHKey check ignored", "smp.c",
     "if (!ble_equal(expected, p + 1, 16)) {\n        fail(host, DHKEY_FAILED);",
     "if (0 && !ble_equal(expected, p + 1, 16)) {\n        fail(host, DHKEY_FAILED);"),
    ("passkey bit left out", "smp.c",
     "return (uint8_t)(0x80 | ((s->passkey >> s->round) & 1));",
     "return (uint8_t)0x80;"),
    ("confirm value not compared", "smp.c",
     "if (!ble_equal(expected, s->confirm, 16)) {",
     "if (0 && !ble_equal(expected, s->confirm, 16)) {"),
    ("CCCD accepts any bits", "att.c",
     "if (v & ~allowed)", "if (0 && (v & ~allowed))"),
    ("keyboard CCCD open to anyone", "gatt.c",
     "CCCD(CCCD_KEYBOARD, A_SECURE)", "CCCD(CCCD_KEYBOARD, 0)"),
    ("no encryption required", "att.c",
     "if (!(access & A_SECURE))\n        return 0;", "return 0;"),
    ("pairing outside the window", "smp.c",
     "if (!host->pairing) {\n        /* Outside", "if (0) {\n        /* Outside"),
    ("no wait after failures", "smp.c",
     "if (host->failures && ", "if (0 && host->failures && "),
    ("strangers kept outside the window", "host.c",
     "if (!host->pairing && bond < 0) {", "if (0) {"),
    ("any EDIV accepted", "host.c",
     ": e->ltk_request.ediv == b->ediv &&", ": 1 &&"),
    ("fragments not cut", "l2cap.c",
     "if (n > unit)\n            n = unit;", ""),
    ("L2CAP length wraps", "l2cap.c",
     "l->rx_want = 4u + get16(l->rx);", "l->rx_want = (uint16_t)(4u + get16(l->rx));"),
    ("buffers not counted", "l2cap.c",
     "host->in_flight < c->acl_count", "1"),
    ("peer key not checked on the curve", "p256.c",
     "return ec_point_read(&ec_p256, p, point, sizeof point);",
     "ec_point_read(&ec_p256, p, point, sizeof point);\n    return true;"),
    ("old bond accepted in the window", "host.c",
     "if (host->pairing || !l->authenticated || size < 16) {",
     "if (!l->authenticated || size < 16) {"),
]

LINK_MUTANTS = [
    ("algorithm 1 does not remap", "channel.c",
     "return used(map, unmapped) || !n ? unmapped :", "return used(map, unmapped) || n ? unmapped :"),
    ("nonce without the direction", "ccm.c",
     "from_central ? 0x80 : 0", "0"),
    ("a wrong MIC accepted", "ccm.c",
     "return ble_equal(", "return true || ble_equal("),
    ("no window widening", "ll.c",
     "return ((elapsed + 999) / 1000 * ll->ppm + 999) / 1000 + 16;", "return 16;"),
    ("widening from the last event only", "ll.c",
     "wide = widening(ll, ll->anchor + ll->transmit_window - ll->synced_at);",
     "wide = widening(ll, ll->interval_us);"),
    ("PDUs acknowledged with every buffer full are sent again", "ll.c",
     "if (r->synced || r->valid || acked) {", "if (r->synced) {"),
    ("no supervision timeout", "ll.c",
     "(int32_t)(e->start - ll->heard_at) >= ll->timeout * 10000", "0"),
    ("a link that never starts is kept", "ll.c",
     "if (!ll->established && ll->counter >= ATTEMPTS) {", "if (0) {"),
    ("a late event skips an instant", "ll.c",
     "if (events > left)", "if (0)"),
    ("latency before the first acknowledgement", "ll.c",
     "return ll->confirmed && ll->heard &&", "return ll->heard &&"),
    ("latency after a silent event", "ll.c",
     "return ll->confirmed && ll->heard &&", "return ll->confirmed &&"),
    ("new data waits for latency", "ll.c",
     "        if (!ll->hold)\n            hurry(ll);", ""),
    ("instants do not wrap", "ll.c",
     "uint16_t left = (uint16_t)(at - ll->counter);\n    if (left >= 32767) {",
     "int left = at - ll->counter;\n    if (left < 0) {"),
    ("a past instant applied", "ll.c",
     "if (left >= 32767) {", "if (0) {"),
    ("a second change replaces the first", "ll.c",
     "if (ll->pending) {\n            lose(ll, COLLISION);\n            return;\n        }\n        ll->next.update.window",
     "if (0) {\n            return;\n        }\n        ll->next.update.window"),
    ("an update moves no anchor", "ll.c",
     "ll->anchor += ll->next.update.offset * (uint32_t)UNIT_US;", ""),
    ("a timeout shorter than the latency accepted", "ll.c",
     "4u * timeout > (1u + latency) * interval &&", ""),
    ("CONNECT_IND for another device accepted", "ll.c",
     "memcmp(p + 8, ll->address, 6))\n        return false;", "0)\n        return false;"),
    ("any hop accepted", "ll.c",
     "hop < 5 || hop > 16 ||", ""),
    ("no advDelay", "ll.c",
     "ll->jitter % (DELAY_US + 1)", "0"),
    ("unexpected PDUs during encryption", "ll.c",
     "lose(ll, MIC_FAILURE); /* 5.1.3: anything", "if (0) lose(ll, MIC_FAILURE); /* 5.1.3: anything"),
    ("data during encryption accepted", "ll.c",
     "} else if (kind != LLID_CONTROL && size && ll->encryption > ON) {", "} else if (0) {"),
    ("our data goes on during encryption", "ll.c",
     "if (ll->hold && id < BLE_LL_DATA", "if (0 && id < BLE_LL_DATA"),
    ("packet counters not reset", "ll.c",
     "ll->link.sent = ll->link.received = 0;", ""),
    ("a MIC failure ignored", "ll.c",
     "if (r->mic_failed)", "if (0)"),
    ("encrypting starts too early", "ll.c",
     "ll->link.decrypt = true;", "ll->link.decrypt = ll->link.encrypt = true;"),
    ("no procedure timeout", "ll.c",
     "t - ll->procedure_at >= PROCEDURE_US", "0"),
    ("a second version answer", "ll.c",
     "if (!ll->version_sent) {", "if (1) {"),
    ("PHY 2M offered", "ll.c",
     "pdu[1] = pdu[2] = 1;", "pdu[1] = pdu[2] = 3;"),
    ("unknown PDUs not answered", "ll.c",
     "    send_code(ll, LL_UNKNOWN_RSP, opcode);\n}", "}"),
    ("oversized lengths trusted", "ll.c",
     "if (size > BLE_RADIO_OCTETS) {", "if (0) {"),
    ("short control PDUs read", "ll.c",
     "if (size < 12 || !parameters_fit(", "if (!parameters_fit("),
    ("no buffer kept for LL_TERMINATE_IND", "ll.c",
     "if (control_room(ll) < 2)\n                return;", "if (control_room(ll) < 1)\n                return;"),
    ("terminate never gives up", "ll.c",
     "if (ll->closing && t - ll->closing_at >= ll->timeout * 10000u)", "if (0)"),
    ("control PDUs before a PDU already sent", "ll.c",
     "ll->fixed = ll->sent;\n        ll->heard", "ll->fixed = 0;\n        ll->heard"),
    ("acknowledgements from the radio trusted", "ll.c",
     "unsigned acked = r->acked < offered ? r->acked : offered;", "unsigned acked = r->acked;"),
    ("transmitting not gated", "ll.c",
     "if (!BLE_TRANSMIT || ", "if ("),
]


def build(src, link, objects):
    """Compiles what is not in `objects` yet: the mutated file alone after the first run."""
    ble = [p for p in sorted((src / "ble").glob("*.c")) if p.name != "native.c"]
    curve = [src / "crypto" / f for f in ("ec.c", "bn.c", "bn_soft.c")]
    common = ble + curve + [src / "wifi/crypto.c"]
    core = src / "tests/ble_core.c"
    programs = [("ble_bridge", [src / "tests/ble_bridge.c", core], True)]
    if link:
        programs += [("test_ble_ll", [src / "tests/test_ble_ll.c", core], True),
                     ("silent", [src / "tests/test_ble_ll.c", core], False)]
    else:
        programs += [("test_ble_host", [src / "tests/test_ble_host.c"], False)]
    for name, own, transmit in programs:
        linked = []
        for path in own + common:
            key = (path.relative_to(src), path.read_bytes(), transmit)
            if key not in objects:
                objects[key] = str(src.parent / f"{len(objects)}.o")
                subprocess.run([CC] + FLAGS + [f"-DBLE_TRANSMIT={int(transmit)}", "-c", str(path),
                                               "-o", objects[key]], check=True, capture_output=True)
            linked.append(objects[key])
        subprocess.run([CC] + FLAGS + ["-o", str(src / name)] + linked, check=True,
                       capture_output=True)


def fails(cmd):
    """How a test failed, or None. A stall is a failure too, but says so."""
    try:
        r = subprocess.run(cmd, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, timeout=1200)
        return "failed" if r.returncode else None
    except subprocess.TimeoutExpired:
        return "did not end"


def killed(src, link):
    central = [sys.executable, "-BS", str(ROOT / "targets/s3/tests")]
    if link:
        steps = [("vectors and robustness", [str(src / "test_ble_ll")]),
                 ("silence", [str(src / "silent")]),
                 ("central on the air", central[:2] + [central[2] + "/test_ble_air.py",
                                                       str(src / "ble_bridge"), "Link", "-f"])]
    else:
        steps = [("C robustness", [str(src / "test_ble_host")]),
                 ("central", central[:2] + [central[2] + "/test_ble.py", str(src / "ble_bridge"),
                                         "-f"])]
    for name, cmd in steps:
        how = fails(cmd)
        if how:
            return f"{name} ({how})"
    return None


def main():
    survivors = 0
    word = sys.argv[1] if len(sys.argv) > 1 else ""
    none = ("none", None, None, None)
    jobs = [(False, m) for m in [none] + MUTANTS] + [(True, m) for m in [none] + LINK_MUTANTS]
    with tempfile.TemporaryDirectory() as tmp:
        tmp = Path(tmp)
        objects = {}
        for i, (link, (what, name, old, new)) in enumerate(jobs):
            if name and word not in what and word not in name:
                continue
            src = tmp / f"m{i}"
            shutil.copytree(ROOT / "targets/s3/ble", src / "ble")
            (src / "tests").mkdir()
            for f in ("ble_bridge.c", "test_ble_host.c", "test_ble_ll.c", "ble_core.c", "ble_core.h"):
                shutil.copy(ROOT / "targets/s3/tests" / f, src / "tests" / f)
            (src / "wifi").symlink_to(ROOT / "targets/s3/wifi")
            (src / "crypto").symlink_to(ROOT / "targets/s3/crypto")
            if name:
                path = src / "ble" / name
                text = path.read_text()
                assert text.count(old) == 1, (what, text.count(old))
                path.write_text(text.replace(old, new))
            build(src, link, objects)
            by = killed(src, link)
            shutil.rmtree(src)
            part = "link layer" if link else "host"
            if not name:
                assert by is None, f"the unmutated {part} must pass"
                print(f"unmutated {part}: passes", flush=True)
                continue
            print(f"{what}: {'caught by ' + by if by else 'NOT CAUGHT'}", flush=True)
            survivors += by is None
    sys.exit(1 if survivors else 0)


if __name__ == "__main__":
    main()
