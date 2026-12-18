"""Installs updates from the memory card: a good one, one with a wrong signature, one with a wrong
hash, one cut off, one for another board and one that crashes on trial and is then remembered.

Needs a device with SumiOS in slot A, a memory card without /sumios-test and the ESP-IDF
environment:
    python tests/device/update/run.py /dev/ttyACM0
    python tests/device/update/run.py /dev/ttyACM0 --network
    python tests/device/update/run.py /dev/ttyACM0 --release sumios-0.1.0-alpha.3.update
The test runs from slot A and installs into slot B, so it keeps a copy of slot A and writes it back
at the end, which starts it again. It forgets the device's records of updates. With --network it
looks for an update online instead, which needs a stored network; it installs nothing.

With --release it installs one real update file, as GitHub signs it, and checks that it starts from
slot B and keeps itself. Its installer takes only the keys in the source, so the file must be signed
with the daily or the spare key. The release stays in slot B, unused, once slot A is written back.

The updates are signed with a key made for this run, which is never written anywhere. The builds
take its public key, which a release refuses.
"""

import json
import re
import struct
import subprocess
import sys
from pathlib import Path

from cryptography.hazmat.primitives import serialization
from cryptography.hazmat.primitives.asymmetric import ec

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parent))
sys.path.insert(0, str(HERE.parents[2] / "tools" / "release"))
from device import (OTADATA, ROOT, SLOT_B, build, claim, flash, log_until, partition,  # noqa: E402
                    start_next)
from pack import BOARD, description  # noqa: E402
from sign import signature, update_file  # noqa: E402

BUILD = ROOT / "build" / "update"
SLOT_A, SLOT_SIZE = partition("system_a")
TEST_KEY = 2  # The number of the key a test build adds, after the daily and the spare one.
NAME = 48  # Bytes for a file's name in the bundle installer reads from slot B.
NOTES = "- A test update.\n"
TIMEOUT = 300


def made(behaviour, version, key):
    """Builds the installer, or an update that behaves as `behaviour`, and returns its image.
    Without `key` it trusts only the keys in the source."""
    out = BUILD / behaviour
    public = b"" if key is None else key.public_key().public_bytes(
        serialization.Encoding.X962, serialization.PublicFormat.UncompressedPoint)
    build(HERE, out, f"-DBEHAVIOUR={behaviour}", f"-DVERSION={version}",
          "-DSUMIOS_TEST_KEY=" + ",".join(f"0x{b:02x}" for b in public))
    return (out / "update.bin").read_bytes()


def release_version(data):
    """The version a real update file says it holds."""
    if data[:8] != b"SUMIOSUP":
        sys.exit("not an update file")
    return json.loads(data[24:24 + struct.unpack_from("<I", data, 12)[0]])["version"]


def files(key, good, crash):
    """The update files of each case, by the path the installer gives them below /sumios-test."""

    def signed(version, image, text=None, broken=None):
        text = (text or description(version, image, NOTES)).encode()
        sig = signature(key, TEST_KEY, text)
        data = bytearray(update_file(text, sig, broken or image))
        return f"sumios-{version}.update", data

    other = description("99.0.0", good, NOTES).replace(f'"board": "{BOARD}"', '"board": "other"')
    damaged = bytearray(good)
    damaged[len(good) // 2] ^= 1
    cases = {
        "good": signed("99.0.0", good),
        "crash": signed("99.0.1", crash),
        "signature": signed("99.0.0", good),
        "hash": signed("99.0.0", good, broken=bytes(damaged)),
        "cut": signed("99.0.0", good),
        "board": signed("99.0.0", good, text=other),
    }
    name, data = cases["signature"]
    data[24 + struct.unpack_from("<I", data, 12)[0] + 30] ^= 1  # A byte of r, after the list.
    name, data = cases["cut"]
    del data[len(data) - len(good) // 2:]
    return {f"{case}/{name}": bytes(data) for case, (name, data) in cases.items()}


def bundle(found):
    """What the installer copies to the card: a count, then a name, a size and the bytes of each."""
    out = b"UPDTEST1" + struct.pack("<I", len(found))
    for name, data in found.items():
        out += name.encode().ljust(NAME, b"\0") + struct.pack("<I", len(data)) + data
    if len(out) > SLOT_SIZE:
        sys.exit(f"the update files take {len(out)} bytes, slot B has {SLOT_SIZE}")
    return out


def read_slot_a(port, to):
    subprocess.run(
        [sys.executable, "-m", "esptool", "--chip", "esp32s3", "-p", port, "-b", "460800",
         "--after", "no-reset", "read-flash", hex(SLOT_A), hex(SLOT_SIZE), str(to)],
        check=True, stdout=subprocess.DEVNULL)


def main():
    port, options = sys.argv[1], sys.argv[2:]
    network = "--network" in options
    release = Path(options[options.index("--release") + 1]).read_bytes() if "--release" in options \
        else None
    device = claim(port)  # Until the end of the program.
    key = ec.generate_private_key(ec.SECP256R1())
    BUILD.mkdir(parents=True, exist_ok=True)
    kept, read = BUILD / "slot-a.bin", BUILD / "slot-a-now.bin"
    read_slot_a(port, read)
    # A run that was cut off leaves the installer there: the copy from before it stays.
    if read.read_bytes()[0x30:0x50].split(b"\0")[0] == b"0.0.1":
        sys.exit(f"Slot A holds the installer of this test. Write {kept} back from an earlier run, "
                 "or flash SumiOS, first.")
    read.replace(kept)
    if release:
        version = release_version(release)
        installer = made("release", "0.0.1", None)
        parts = {SLOT_A: installer, SLOT_B: bundle({f"release/sumios-{version}.update": release}),
                 OTADATA: start_next("a")}
        expected = [r"update: step 0", r"ok   release: found ",
                    rf"SumiOS {re.escape(version)} from system_b on trial",
                    r"the trial went well, this system stays"]
    elif network:
        installer = made("network", "0.0.1", key)
        parts = {SLOT_A: installer, OTADATA: start_next("a")}
        expected = [r"update: done, \d+ failed"]
    else:
        installer = made("installer", "0.0.1", key)
        good, crash = made("good", "99.0.0", key), made("crash", "99.0.1", key)
        parts = {SLOT_A: installer, SLOT_B: bundle(files(key, good, crash)),
                 OTADATA: start_next("a")}
        expected = [r"update: step 0", r"ok   good: news 1", r"update: step 1", r"update: step 2",
                    r"update: done, \d+ failed"]
    report = BUILD / "log.txt"
    try:
        flash(port, BUILD, parts)
        ok, log = log_until(port, *expected, timeout=TIMEOUT,
                            stop=r"FAIL files: (create |\d+ in slot B)")
        # A USB disconnect during the next flash must not cost us the result of this boot.
        report.write_text(log)
        if release and ok:
            # The release kept itself in slot B. The installer starts once more and removes the
            # file and the records; when the release did not get that far, it already has.
            flash(port, BUILD, {SLOT_A: installer, OTADATA: start_next("a")})
            done, rest = log_until(port, r"update: step 3", r"update: done, \d+ failed",
                                   timeout=TIMEOUT)
            ok, log = done, log + rest
            with report.open("a") as out:
                out.write(rest)
    finally:
        flash(port, BUILD, {SLOT_A: kept, OTADATA: start_next("a")})
    for line in log.splitlines():
        if line.startswith(("ok   ", "FAIL ")):
            print(line, flush=True)
    failed = not ok or "FAIL " in log or "update: done, 0 failed" not in log
    print("ok   update" if not failed else "FAIL update", flush=True)
    log_until(port, r"from system_a,", timeout=40)
    sys.exit(failed)


if __name__ == "__main__":
    main()
