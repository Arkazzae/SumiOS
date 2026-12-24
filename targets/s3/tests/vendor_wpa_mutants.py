"""Breaks one rule at a time in the cryptography and the joints under Espressif's
wpa_supplicant, and expects a test to fail for each. The sources are copied to a
temporary folder, so the working tree is never changed. wpa_supplicant's own
files have to be fetched already.

    python3 targets/s3/tests/vendor_wpa_mutants.py [text in the mutant's name or file]
"""
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[3]
BUILD = "build/host"
CRYPTO, BRIDGE = f"{BUILD}/test_s3_vendor_wpa_crypto", f"{BUILD}/vendor_wpa_bridge"

MUTANTS = [
    # Hashes and ciphers
    ("every MIC is right", "crypto.c", "return !wifi_equal(a, b, size);", "return 0;"),
    ("no MIC is right", "crypto.c", "return !wifi_equal(a, b, size);", "return 1;"),
    ("only the first part is hashed", "crypto.c", "        s3_sha256_add(&h, addr[i], len[i]);",
     "        s3_sha256_add(&h, addr[0], len[0]);"),
    ("the password's rounds", "crypto.c", "(uint32_t)iterations, buflen);", "4095, buflen);"),
    ("rounds without end", "crypto.c", "bool ok = iterations > 0 &&", "bool ok = "),
    ("a wrapped key is not checked", "crypto.c", "wifi_unwrap(kek, cipher, 8 * (size_t)n + 8, plain) ? 0 : -1",
     "(wifi_unwrap(kek, cipher, 8 * (size_t)n + 8, plain), 1) ? 0 : -1"),
    ("a wrapping key of any size", "crypto.c", "kek_len == KEY && n > 0 && wifi_unwrap", "n > 0 && wifi_unwrap"),
    ("the last block stays wrapped", "crypto.c", "wifi_unwrap(kek, cipher, 8 * (size_t)n + 8,",
     "wifi_unwrap(kek, cipher, 8 * (size_t)n,"),
    ("a frame's tag is not checked", "crypto.c", "return ok ? 0 : -1;\n}\n\n/* TKIP", "return 0;\n}\n\n/* TKIP"),
    ("a frame's key of any size", "crypto.c", "aad_len, const u8 *auth, u8 *plain)\n{\n    if (key_len != KEY || M != MIC)",
     "aad_len, const u8 *auth, u8 *plain)\n{\n    if (M != MIC)"),
    ("a frame's tag of any size", "crypto.c", "u8 *crypt, u8 *auth)\n{\n    if (key_len != KEY || M != MIC)",
     "u8 *crypt, u8 *auth)\n{\n    if (key_len != KEY)"),
    ("TKIP's MIC passes", "crypto.c", "(void)data_len, (void)mac;\n    return refuse();", "(void)data_len, (void)mac;\n    return 0;"),
    ("another table's version", "crypto.c", ".version = ESP_WIFI_CRYPTO_VERSION", ".version = 2"),
    # Numbers
    ("a number too long is cut", "ec.c", "bool fits = !lost && size <= buflen;", "bool fits = size <= buflen;"),
    ("written past the end", "ec.c", "bool fits = !lost && size <= buflen;", "bool fits = !lost;"),
    ("zeros in front are lost", "ec.c", "size_t zeros = size > sizeof all ? size - sizeof all : 0;", "size_t zeros = 0;"),
    ("a sum that does not fit", "ec.c", "return bn_add(c->w, a->w, b->w, WORDS) ? -1 : 0;",
     "bn_add(c->w, a->w, b->w, WORDS); return 0;"),
    ("a difference below zero", "ec.c", "return bn_sub(c->w, a->w, b->w, WORDS) ? -1 : 0;",
     "bn_sub(c->w, a->w, b->w, WORDS); return 0;"),
    ("a remainder by zero", "ec.c", "if (b->w[WORDS - 1] >> 31 || bn_zero(b->w, WORDS))", "if (b->w[WORDS - 1] >> 31)"),
    ("a remainder by too much", "ec.c", "if (b->w[WORDS - 1] >> 31 || bn_zero(b->w, WORDS))", "if (bn_zero(b->w, WORDS))"),
    ("a remainder without its last bit", "ec.c", "for (unsigned bit = 32 * WORDS; bit--;) {\n        bn_add",
     "for (unsigned bit = 32 * WORDS; --bit;) {\n        bn_add"),
    ("a sum is not reduced", "ec.c", "return crypto_bignum_add(a, b, d) ? -1 : crypto_bignum_mod(d, c, d);",
     "return crypto_bignum_add(a, b, d);"),
    ("no shift by whole words", "ec.c", "two |= (uint64_t)from.w[i + by / 32 + j] << 32 * j;",
     "two |= (uint64_t)from.w[i + j] << 32 * j;"),
    ("equal numbers differ", "ec.c", "return (int)(bn_less(b->w, a->w, WORDS) & 1) - (int)(bn_less(a->w, b->w, WORDS) & 1);",
     "return bn_less(b->w, a->w, WORDS) ? 1 : -1;"),
    ("one is not odd", "ec.c", "return (int)(a->w[0] & 1);", "return (int)(a->w[0] >> 1 & 1);"),
    ("a scalar above the order", "ec.c", "if (bn_less(r->w, m->w, WORDS))\n            return 0;", "return 0;"),
    ("a scalar without noise", "ec.c", "if (os_get_random(bytes, sizeof bytes))\n            break;",
     "os_get_random(bytes, sizeof bytes);"),
    ("any modulus", "ec.c", "return bn_equal(m->w, p256.p.w, WORDS);", "return true;"),
    ("a factor of any size", "ec.c", "    if (!bn_zero(a->w + FIELD, WORDS - FIELD))\n        return false;\n    mont(r", "    mont(r"),
    ("the exponent's top bit", "ec.c", "power, ec_p256.one, sizeof power", "power, base, sizeof power"),
    ("zero has an inverse", "ec.c", "crypto_bignum_exptmod(a, &e, b, c) || bn_zero(c->w, WORDS) ? -1 : 0",
     "crypto_bignum_exptmod(a, &e, b, c)"),
    ("zero is no square", "ec.c", "return 2 * one + zero - 1;", "return 2 * one - 1;"),
    # Points
    ("no point at infinity", "ec.c", "    p->y[0] = 1;\n", ""),
    ("the other group's points", "ec.c", "group == P256 ?", "group ?"),
    ("points off the curve", "ec.c", "if (point && !ec_point_read(&ec_p256, &point->p, bytes, sizeof bytes)) {",
     "if (point && (ec_point_read(&ec_p256, &point->p, bytes, sizeof bytes), 0)) {"),
    ("a scalar of zero", "ec.c", " && ec_scalar_ok(&ec_p256, bytes)) {", ") {"),
    ("half a multiplication", "ec.c", "        while (!ec_step(job, UINT32_MAX))\n            ;\n", "        ec_step(job, 8);\n"),
    ("a point is its own opposite", "ec.c", "    bn_sub_mod(p->p.y, zero, p->p.y, ec_p256.p, FIELD);\n", "    (void)zero;\n"),
    ("the curve without b", "ec.c", "        bn_add_mod(u, u, ec_p256.b, ec_p256.p, FIELD);\n", ""),
    ("opposite points are the same", "ec.c",
     "    mont(r, b->p.y, a->p.z);\n    same &= bn_equal(l, r, FIELD);", "    mont(r, b->p.y, a->p.z);"),
    # Memory
    ("a multiplication leaves its job", "ec.c", "    os_free(job);\n", ""),
    ("a multiplication without memory", "ec.c", "    if (job && crypto_bignum_to_bin", "    if (crypto_bignum_to_bin"),
    ("keys are moved by copying", "port/supplicant_opt.h", "#define os_memcpy memmove", "#define os_memcpy memcpy"),
    ("the timers' lock stays", "loop.c", "        os_mutex_delete(eloop_data_lock);", "        ;"),
    ("the timers' old lock is used", "loop.c", "    eloop_data_lock = NULL;\n", ""),
    # Random numbers and time
    ("the generator stands still", "port.c", "stuck |= word == last;", "(void)last;"),
    ("the same octets again", "port.c", "        buf += used;\n", ""),
    ("half a second", "port.c", "t->usec = us % 1000000;", "t->usec = us % 1000000 + 1000000;"),
    # The library's hooks
    ("TKIP is joined", "hooks.c", "        ++wpa_facts.weak;\n        return -1;", "        ++wpa_facts.weak;"),
    ("TKIP for the group", "hooks.c", "(WPA_GROUP_TKIP && group == TKIP)", "group == TKIP"),
    ("CCMP has another number", "hooks.c", "pairwise == CCMP &&", "pairwise == 4 &&"),
    ("a token's header is read past the end", "hooks.c", " && len < 5)", " && len < 1)"),
    ("a start without timers", "hooks.c", "eloop_init() ? ESP_ERR_NO_MEM : ESP_OK;", "ESP_OK;"),
    ("the supplicant stays", "hooks.c", "    esp_supplicant_deinit();\n    wpa_loop_end();", "    wpa_loop_end();"),
    ("WPA3 is not told", "hooks.c", "return wpa_least != VS_OPEN && gWpaSm.key_mgmt == WPA_KEY_MGMT_SAE;", "return false;"),
    # The least that will do
    # The library's answers agree about an open network, so one of them missing changes nothing. All of them do.
    ("a secured network for an open one", "hooks.c",
     "return auth == NONE_AUTH && !esp_wifi_sta_prof_is_wpa_internal() && !esp_wifi_sta_prof_is_rsn_internal();", "return true;"),
    ("an open one for WPA2", "hooks.c", """return esp_wifi_sta_prof_is_rsn_internal() && auth != NONE_AUTH && (wpa_least < VS_WPA3 || auth == WPA3_AUTH_PSK) &&
           pairwise == CCMP && (group == CCMP || (WPA_GROUP_TKIP && group == TKIP));""",
     "return wpa_least < VS_WPA3 || auth == WPA3_AUTH_PSK;"),
    ("WPA2 for WPA3", "hooks.c", "(wpa_least < VS_WPA3 || auth == WPA3_AUTH_PSK) &&", ""),
    ("the library's own threshold", "join.c", "WIFI_AUTH_WPA2_PSK, WIFI_AUTH_WPA3_PSK}", "WIFI_AUTH_OPEN, WIFI_AUTH_OPEN}"),
    ("a password for an open one", "join.c", "(least == VS_OPEN ? *password != 0 : !usable(password))",
     "(least != VS_OPEN && !usable(password))"),
    ("every WPA3 network takes nothing else", "hooks.c", """ &&
           !(d.key_mgmt & (WPA_KEY_MGMT_PSK | WPA_KEY_MGMT_PSK_SHA256 | WPA_KEY_MGMT_FT_PSK));""", ";"),
    ("the end of WPA2 goes unnoticed", "hooks.c", "    only_sae = true;\n", ""),
    # Joining
    ("frames are not protected", "join.c", "        .pmf_cfg = {.capable = true},\n", ""),
    ("back to WPA2", "join.c", "        .transition_disable = 1,\n", ""),
    ("the loop alone", "join.c", "WPA3_SAE_PWE_BOTH", "WPA3_SAE_PWE_HUNT_AND_PECK"),
    ("the first one instead of the strongest", "join.c", "WIFI_CONNECT_AP_BY_SIGNAL", "WIFI_CONNECT_AP_BY_SECURITY"),
    ("short passwords", "join.c", "unsigned bad = n < 8 || n > 64;", "unsigned bad = n > 64;"),
    ("64 characters are no key", "join.c", "        bad |= n == 64 && ", "        bad |= 0 && "),
    ("a name with an end in it", "join.c", " || memchr(name, 0, size) ||", " ||"),
    ("joining twice", "join.c", "    if (vs_link.state != VS_APART || !size", "    if (!size"),
    ("leaving looks like being sent away", "join.c", "    leaving = true;\n", ""),
    ("leaving is remembered", "join.c", "            vs_link.rssi = e->rssi;\n        leaving = false;\n",
     "            vs_link.rssi = e->rssi;\n"),
    ("a wrong password is bad luck", "join.c", "    case WIFI_REASON_HANDSHAKE_TIMEOUT:\n", ""),
    ("TKIP is bad luck", "join.c", "    if (wpa_facts.weak != weak)\n        return VS_SECURITY;\n", ""),
]


def failure(tree, changed=""):
    """The first test that fails, or None."""
    # Some versions of make see a change only when it is a second younger.
    for name in (CRYPTO, BRIDGE):
        (tree / name).unlink(missing_ok=True)
    if changed in ("loop.c", "port/supplicant_opt.h"):
        shutil.rmtree(tree / BUILD / "vendor_wpa")
    built = subprocess.run(["make", "-j2", "WARN=-w", CRYPTO, BRIDGE], cwd=tree, capture_output=True, text=True)
    if built.returncode:
        sys.exit(f"it does not compile:\n{built.stderr[-2000:]}")
    for name, command in (("test_vendor_wpa_crypto.c", [f"./{CRYPTO}"]),
                          ("test_vendor_wpa.py", [sys.executable, "-BS", "targets/s3/tests/test_vendor_wpa.py", BRIDGE, "-f"])):
        try:
            run = subprocess.run(command, cwd=tree, stdout=subprocess.DEVNULL, stderr=subprocess.PIPE, text=True, timeout=30)
        except subprocess.TimeoutExpired:
            return f"{name} did not end"
        if run.returncode:
            which = [line.split()[1] for line in run.stderr.splitlines() if line.startswith(("FAIL:", "ERROR:"))]
            return which[0] if which else name
    return None


def main():
    word = sys.argv[1] if len(sys.argv) > 1 else ""
    alive = 0
    with tempfile.TemporaryDirectory() as tmp:
        tree = Path(tmp)
        for folder in ("targets/s3/vendor", "targets/s3/crypto", "targets/s3/wifi", "targets/s3/boot/loader",
                       "targets/s3/tests", "tests"):
            shutil.copytree(ROOT / folder, tree / folder)
        shutil.copy(ROOT / "Makefile", tree)
        (tree / "build").mkdir()
        os.symlink(ROOT / "build/vendor", tree / "build/vendor")
        bad = failure(tree)
        if bad:
            sys.exit(f"without a change: {bad}")
        for what, name, old, new in MUTANTS:
            if word and word not in what and word != name:
                continue
            path = tree / "targets/s3/vendor/wpa" / name
            text = path.read_text()
            if text.count(old) != 1:
                sys.exit(f"{what}: {text.count(old)} places in {name}")
            path.write_text(text.replace(old, new))
            how = failure(tree, name)
            path.write_text(text)
            print(f"{'ok   ' if how else 'ALIVE'} {name}: {what}{f' ({how})' if how else ''}", flush=True)
            alive += not how
    sys.exit(f"{alive} not noticed" if alive else 0)


if __name__ == "__main__":
    main()
