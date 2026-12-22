"""Breaks the WPA3 code on purpose, one check at a time, and expects a test
to fail for each. The sources are copied to a temporary folder, so the
working tree is never changed.

    python3 targets/s3/tests/wifi_wpa3_mutants.py [words of the ones to run]
"""
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[3]
STATION, SAE, WPA3, EAPOL, CCMP, FRAME, MAP = (
    "wifi/station.c", "wifi/sae.c", "wifi/wpa3.c", "wifi/eapol.c", "wifi/ccmp.c", "wifi/frame.c",
    "crypto/ec_map.c")

MUTANTS = [
    # The peer's commit.
    ("reflected scalar taken", SAE, "!memcmp(commit, s->own, 32) ||", ""),
    ("reflected element taken", SAE, "!memcmp(commit + 32, s->own + 32, 64) ||", ""),
    ("scalar one taken", SAE, "!memcmp(commit, one, 32) ||", "(!memcmp(commit, one, 32) && 0) ||"),
    ("scalar out of range taken", SAE, "        !ec_scalar_ok(&ec_p256, commit))", "        0)"),
    ("point off the curve taken", SAE, "if (!ec_point_read(&ec_p256, &p, bytes, 65))\n        return false;",
     "(void)ec_point_read(&ec_p256, &p, bytes, 65);"),
    ("short commit taken", STATION, "if (size < WIFI_SAE_COMMIT)", "if (size + 1 < WIFI_SAE_COMMIT)"),
    ("other group taken", STATION, "p[0] != WIFI_SAE_GROUP || p[1]", "0"),
    ("other method taken", STATION, "(status == commit ||", "(status == commit || !status || status == 126 ||"),
    ("rejected groups ignored", STATION, "p[WIFI_SAE_COMMIT + 2] == 92", "0"),
    ("second commit restarts", STATION, "else if (!memcmp(p, e->peer, WIFI_SAE_COMMIT) &&", "else if ("),
    # The confirm.
    ("confirm not compared", SAE, "bool ok = wifi_equal(want, confirm + 2, 32);", "bool ok = true;"),
    ("confirm compared in part", SAE, "wifi_equal(want, confirm + 2, 32)", "wifi_equal(want, confirm + 2, 31)"),
    ("own confirm accepted", SAE, "tag(s, confirm, s->peer, s->own, want);", "tag(s, confirm, s->own, s->peer, want);"),
    ("short confirm taken", STATION, "size >= WIFI_SAE_CONFIRM &&", ""),
    ("confirm counter stands still", SAE, "        ++s->sent;", "        s->sent = 1;"),
    # The password element and our secrets.
    ("search ends at the first point", SAE, "if (++s->round < WIFI_SAE_ROUNDS) {",
     "if (++s->round < WIFI_SAE_ROUNDS && !s->found) {"),
    ("last point wins", SAE, "& ~s->found;", ";"),
    ("fewer rounds", SAE, "if (++s->round < WIFI_SAE_ROUNDS) {", "if (++s->round < 20) {"),
    ("secret one accepted", SAE, "ok = !wifi_equal(s->rand, one, 32) && !wifi_equal(s->mask, one, 32) &&",
     "ok ="),
    ("sum zero accepted", SAE, "             ec_scalar_ok(&ec_p256, s->own) && !wifi_equal",
     "             !wifi_equal"),
    ("sum one accepted", SAE, " && !wifi_equal(s->own, one, 32);", ";"),
    ("root not checked", MAP, "j->good &= rooted(j);", ""),
    ("x above p accepted", MAP, "j->good = reduce(j->x, ec_p256.p);", "(void)reduce(j->x, ec_p256.p);\n    j->good = UINT32_MAX;"),
    ("random source ignored", STATION,
     "ok = s->driver->random(s->driver->context, seed, sizeof seed) &&",
     "ok = (s->driver->random(s->driver->context, seed, sizeof seed), true) &&"),
    # Which network, and what a failure means.
    ("PSK as good as SAE", STATION, "e->rssi + (sae ? 1000 : 0)", "e->rssi"),
    ("PSK on a transition network", FRAME, "(r->capabilities & WIFI_RSN_MFPC)) {",
     "(r->capabilities & WIFI_RSN_MFPC) && !r->psk) {"),
    ("SAE without protection", FRAME, "r->bip &&\n        (r->capabilities & WIFI_RSN_MFPC)", "r->bip"),
    ("other group management cipher", FRAME, "r->group_ccmp && r->bip &&", "r->group_ccmp &&"),
    ("demand for H2E ignored", STATION, "s->target.bss.h2e || s->target.bss.h2e_only", "s->target.bss.h2e"),
    ("any silence is a wrong password", STATION, "(int32_t)(s->last_beacon - s->limit) > 0", "1"),
    ("keys fail means wrong password", STATION, "if (s->sent_m2 && !with_sae(s))", "if (s->sent_m2)"),
    ("tokens without end", STATION, "|| s->tokens == TOKENS_MAX", ""),
    ("token length not checked", STATION, "p[1] > size - 2 ||", ""),
    ("token not sent", STATION, "if (e->h2e && e->token_size) {", "if (0) {"),
    # Keys.
    ("message MIC not checked", EAPOL, "memcmp(in + NONCE, s->anonce, 32) || !verify(s->sae, s->tptk, in, size)",
     "memcmp(in + NONCE, s->anonce, 32)"),
    ("message 3 without IGTK", EAPOL, "|| (s->sae && !d.igtk)", ""),
    ("IGTK key ID not checked", EAPOL, "(p[6] != 4 && p[6] != 5) ||", ""),
    ("IGTK length not checked", EAPOL, "len != 4 + 24 ||", ""),
    ("RSNXE not compared", EAPOL, "return !s->sae || (", "return true || ("),
    ("RSNXE length not compared", EAPOL, "d->rsnx_size == s->ap_rsnx_size &&", ""),
    ("IGTK reinstalled", EAPOL, "(s->igtk_valid && s->igtk_id == kde[0] && wifi_equal(s->igtk, kde + 8, 16))", "0"),
    ("IGTK number ignored", EAPOL, "s->ipn |= (uint64_t)kde[2 + i] << 8 * i;", "(void)0;"),
    ("new IGTK ignored", EAPOL, "            wifi_wipe(plain, sizeof plain);\n            return WIFI_EAPOL_IGNORED;\n        }\n        s->replay = replay;\n        s->replay_valid = true;\n        bool same",
     "            wifi_wipe(plain, sizeof plain);\n            return WIFI_EAPOL_IGNORED;\n        }\n        d.igtk = NULL;\n        s->replay = replay;\n        s->replay_valid = true;\n        bool same"),
    # Protected management frames.
    ("BIP not checked", WPA3, "bool ok = wifi_equal(mac, e + TAG, 8);", "bool ok = true;"),
    ("BIP replay", WPA3, "if (number <= *ipn)", "if (0)"),
    ("BIP same number again", WPA3, "if (number <= *ipn)", "if (number < *ipn)"),
    ("BIP number kept from a forgery", WPA3, "    if (ok)\n        *ipn = number;", "    *ipn = number;"),
    ("BIP key ID not checked", WPA3, "(e[2] | e[3] << 8) != (int)id", "((e[2] | e[3] << 8) != (int)id && 0)"),
    ("BIP header not covered", WPA3, "    wifi_cmac_add(&c, frame + 4, 18);\n", ""),
    ("forged deauth obeyed", STATION, "        if (protected(s)) {\n            bool plain", "        if (0) {\n            bool plain"),
    ("group deauth without MIC", STATION, "    if (h->a1[0] & 1)\n        return p->igtk_valid && wifi_bip_open(p->igtk, p->igtk_id, &s->supplicant.ipn, frame, size);",
     "    if (h->a1[0] & 1)\n        return p->igtk_valid;"),
    ("flag trusted without a hardware key", STATION, "        return decrypted && s->hw_pairwise;", "        return decrypted;"),
    ("clear frame trusted with a hardware key", STATION, "        return decrypted && s->hw_pairwise;", "        return (decrypted || true) && s->hw_pairwise;"),
    ("queries in the clear obeyed", STATION, "if (ours && protected(s) && genuine(s, frame, size, &h, decrypted))",
     "if (ours && protected(s) && (genuine(s, frame, size, &h, decrypted) || true))"),
    ("group queries answered", STATION, "h->size < 4 || (h->a1[0] & 1) ||", "h->size < 4 ||"),
    ("any query answer counts", STATION, "(uint16_t)(id - s->query) < s->queries", "s->queries"),
    ("no query", STATION, "                    doubt(s);", "                    (void)doubt;"),
    ("unanswered query forgotten", STATION, "    if ((int32_t)(now(s) - s->limit) >= 0)\n        lost(s, 0);",
     "    if ((int32_t)(now(s) - s->limit) >= 0)\n        s->queries = 0;"),
    ("goodbye in the clear", STATION, "    bool clear = !protected(s);", "    bool clear = !protected(s) || true;"),
    ("management frames share a counter", CCMP, "data(&h) ? 16 : 17", "16"),
    ("management nonce flag missing", CCMP, "data(h) ? 0 : 0x10", "0"),
    ("management replay", CCMP, "if (pn <= k->seen[slot])", "if (slot != 17 && pn <= k->seen[slot])"),
    ("rejoins without the password", STATION, "    if (with_sae(s)) {\n        stop(s, WIFI_EVENT_DISCONNECTED, reason);\n        return;\n    }\n", ""),
]

PROGRAMS = ["test_s3_wifi_sae", "test_s3_wifi_frames", "test_s3_wifi_station", "wifi_bridge"]


def build(tree):
    return subprocess.run(["make", "-C", str(tree)] + ["build/host/" + p for p in PROGRAMS],
                          stdout=subprocess.DEVNULL, stderr=subprocess.PIPE, text=True)


def caught(tree):
    """The first thing that notices, cheapest first."""
    built = tree / "build/host"
    tests = [("test_wifi_sae.c", [str(built / PROGRAMS[0])]), ("test_wifi_frames.c", [str(built / PROGRAMS[1])]),
             ("", [sys.executable, "-BS", str(tree / "targets/s3/tests/test_wifi_wpa3.py"),
                   str(built / "wifi_bridge"), "-f"]),
             ("test_wifi_station.c", [str(built / PROGRAMS[2])])]
    for name, command in tests:
        try:
            result = subprocess.run(command, stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True,
                                    timeout=600)
        except subprocess.TimeoutExpired:
            return name or "test_wifi_wpa3.py, by never ending"
        if result.returncode:
            failed = [line.split()[1] for line in result.stderr.splitlines()
                      if line[:5] in ("FAIL:", "ERROR") and len(line.split()) > 1]
            return name or (failed[0] if failed else "the bridge")
    return None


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
            made = build(tree)
            if made.returncode:
                assert name, made.stderr[-2000:]
                path.write_text(text)
                print(f"{what}: DOES NOT BUILD\n{made.stderr[-1000:]}", flush=True)
                survivors += 1
                continue
            by = caught(tree)
            if name:
                path.write_text(text)
                # A later copy may carry the same second as this one.
                os.utime(path)
                print(f"{what}: {'caught by ' + by if by else 'NOT CAUGHT'}", flush=True)
                survivors += not by
            else:
                assert not by, by
                print("unmutated: passes", flush=True)
    sys.exit(1 if survivors else 0)


if __name__ == "__main__":
    main()
