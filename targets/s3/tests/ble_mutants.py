"""Breaks security checks of the BLE host on purpose and expects a test to
fail for each. The sources are copied to a temporary folder, so the
working tree is never changed.

    python3 targets/s3/tests/ble_mutants.py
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


def build(src, out):
    ble = sorted(str(p) for p in (src / "ble").glob("*.c") if p.name != "native.c")
    curve = [str(src / "crypto" / f) for f in ("ec.c", "bn.c", "bn_soft.c")]
    common = ble + curve + [str(ROOT / "targets/s3/wifi/crypto.c")]
    for name in ("ble_bridge", "test_ble_host"):
        cmd = [CC] + FLAGS + ["-o", str(out / name), str(src / f"tests/{name}.c")] + common
        subprocess.run(cmd, check=True, capture_output=True)


def killed(out):
    quiet = dict(stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    if subprocess.run([str(out / "test_ble_host")], **quiet, timeout=600).returncode:
        return "C robustness"
    r = subprocess.run([sys.executable, "-BS", str(ROOT / "targets/s3/tests/test_ble.py"),
                        str(out / "ble_bridge")], **quiet, timeout=600)
    return "central" if r.returncode else None


def main():
    survivors = 0
    with tempfile.TemporaryDirectory() as tmp:
        tmp = Path(tmp)
        for i, (what, name, old, new) in enumerate([("none", None, None, None)] + MUTANTS):
            src = tmp / f"m{i}"
            shutil.copytree(ROOT / "targets/s3/ble", src / "ble")
            (src / "tests").mkdir()
            for f in ("ble_bridge.c", "test_ble_host.c"):
                shutil.copy(ROOT / "targets/s3/tests" / f, src / "tests" / f)
            (src / "wifi").symlink_to(ROOT / "targets/s3/wifi")
            (src / "crypto").symlink_to(ROOT / "targets/s3/crypto")
            if name:
                path = src / "ble" / name
                text = path.read_text()
                assert text.count(old) == 1, (what, text.count(old))
                path.write_text(text.replace(old, new))
            build(src, src)
            by = killed(src)
            if not name:
                assert by is None, "the unmutated host must pass"
                print("unmutated: passes")
                continue
            print(f"{what}: {'caught by ' + by if by else 'NOT CAUGHT'}")
            survivors += by is None
    sys.exit(1 if survivors else 0)


if __name__ == "__main__":
    main()
