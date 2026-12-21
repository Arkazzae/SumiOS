"""Check the S3 ROM boot path on disposable disk.py fixtures."""
import argparse
import hashlib
import json
import struct
import os
import re
import selectors
import shutil
import subprocess
import sys
import tempfile
import time
import zlib
from pathlib import Path

ROOT = Path(__file__).resolve().parents[4]
sys.path.insert(0, str(ROOT / "targets/s3/boot"))
FRAMES = ROOT / "build/s3/frames.rgb565"
FRAME_SIZE = 240 * 135 * 2


def packages():
    """Follow the app builder's folder order, independently of the guest scanner."""
    folder = ROOT / "build/s3/boot/apps"
    result = {}
    for manifest in sorted((ROOT / "apps").glob("*/app.json")):
        name = json.loads(manifest.read_text())["id"]
        raw = (folder / f"{name}.app").read_bytes()
        size, crc = struct.unpack_from("<II", raw, 8)
        if (size != len(raw) or crc != zlib.crc32(raw[16:]) or name in result
                or raw[36:52].split(b"\0")[0] != name.encode()):
            raise ValueError(f"Bad reference package {name}")
        result[name] = crc
    if "qr" not in result or len(result) < 2:
        raise ValueError("Need QR and at least one other package")
    return result


def frame_crcs(packaged):
    raw = (FRAMES.with_name("frames-apps.rgb565") if packaged else FRAMES).read_bytes()
    if len(raw) != (120 if packaged else 12) * FRAME_SIZE:
        raise ValueError("Unexpected number of native RGB565 frames")
    crcs = [zlib.crc32(raw[i:i + FRAME_SIZE]) for i in range(0, len(raw), FRAME_SIZE)]
    if len(set(crcs[:12])) != 11 or crcs[0] != crcs[11] or crcs[0] != crcs[-1]:
        raise ValueError("Invalid host navigation sequence")
    if packaged and (len(set(crcs[12:16])) != 4 or crcs[15] != crcs[16]):
        raise ValueError("Invalid Level calibration frames")
    if packaged and (len(set(crcs[18:22])) != 4 or len(set(crcs[22:27])) != 5):
        raise ValueError("Invalid Metronome or Snake frames")
    if packaged and (len(set(crcs[28:32])) != 4 or crcs[31] != crcs[32]):
        raise ValueError("Invalid Calculator frames")
    if packaged and (len(set(crcs[34:42])) != 8 or len(set(crcs[42:46])) < 3):
        raise ValueError("Invalid Clock or Fishing frames")
    if packaged and len(set(crcs[46:51])) != 5:
        raise ValueError("Invalid Terminal frames")
    if packaged and (crcs[52] != crcs[54] or crcs[55] == crcs[56] or
                     len(set(crcs[57:68])) != 11):
        raise ValueError("Invalid card app or reminder frames")
    if packaged and (crcs[68] != crcs[0] or len(set(crcs[69:84])) != 15):
        raise ValueError("Invalid setup, search, games or settings frames")
    if packaged and (crcs[84] != crcs[0] or len(set(crcs[85:89])) != 4):
        raise ValueError("Invalid Music package frames")
    if packaged and len(set(crcs[89:92])) != 3:
        raise ValueError("Invalid IR Remote package frames")
    if packaged and (len(set(crcs[92:97])) != 5 or len(set(crcs[97:100])) != 3):
        raise ValueError("Invalid Recorder or Tuner package frames")
    if packaged and len(set(crcs[100:103])) != 3:
        raise ValueError("Invalid Passwords frames")
    if packaged and len(set(crcs[103:110])) != 7:
        raise ValueError("Invalid keyboard or mouse frames")
    # Docker, SSH and FTP share the host list (apps/common/hosts.h):
    # offline and with no hosts, their screens are the same.
    if packaged and (len(set(crcs[110:117])) != 7 or crcs[117] != crcs[115] or crcs[118] != crcs[115] or
                     crcs[119] != crcs[0]):
        raise ValueError("Invalid network app or close frames")
    return crcs


def catalog(apps, refused=False):
    if apps is None:
        return []
    from catalog.bind import NAMES
    order = [name for name in apps if name not in NAMES]
    order.extend(name for name in (*reversed(NAMES[2:]), "qr", "level") if name in apps)
    markers = [f"@app {name} {apps[name]:08x}" for name in order]
    return [*markers, f"@apps {len(apps)}", "@qr-refused" if refused else "@qr-mapped"]


def desktop(apps=None, refused=False, level_refused=False):
    crcs = frame_crcs(apps is not None)
    markers = ["S3:primary", "@desktop", *catalog(apps, refused)]
    if refused:
        crcs = [crcs[0], *crcs[12:15]]
    if level_refused:
        crcs = crcs[:13]
    markers.extend(f"@frame {crc:08x}" for crc in crcs)
    if level_refused:
        markers.append("@level-refused")
    elif apps is not None and not refused:
        markers.extend(("@qr-reopened 100", "@level-reopened 100"))
    return [*markers, "@desktop-ok"]


def check_uart(process, expected):
    # Keep stdin open. Closing the stdio backend also stops UART output on macOS.
    # Bound each wait between expected UART markers. A slow host can
    # still make steady progress through a long series of frames.
    slow = any(marker in expected for marker in ("@native-staged", "@native-confirmed", "@vault-working"))
    default = "120" if slow else "40" if "@player-end" in expected else "15"
    timeout = int(os.environ.get("S3_QEMU_TIMEOUT", default))
    if not 1 <= timeout <= 600:
        raise ValueError("S3_QEMU_TIMEOUT must be 1 to 600 seconds")
    deadline = time.monotonic() + timeout
    progress = 0
    trace = bytearray()
    with selectors.DefaultSelector() as selector:
        selector.register(process.stdout, selectors.EVENT_READ)
        while time.monotonic() < deadline:
            if not selector.select(max(0, deadline - time.monotonic())):
                raise RuntimeError(f"Boot timeout: {bytes(trace[-1024:])!r}")
            chunk = os.read(process.stdout.fileno(), 4096)
            if not chunk or len(trace) + len(chunk) > 65536:
                raise RuntimeError(f"Unexpected emulator output: {bytes(trace[-1024:])!r}")
            trace.extend(chunk)
            lines = trace.decode("ascii", "replace").split("\n")[:-1]
            markers = []
            for line in lines:
                if line.startswith(("S3:", "@", "!")):
                    markers.append(line.rstrip("\r"))
                elif line.startswith(("core: graphics", "core: rate same", "core: done", "core: FAIL")):
                    markers.append(line.rstrip("\r"))
                elif line.startswith("F") and "@first" in markers:
                    # Cardputer runtime includes variable cycle counts after the CRC.
                    markers.append(line.split()[0])
            if markers != expected[:len(markers)]:
                raise RuntimeError(f"Expected {expected}, received {markers}")
            if len(markers) > progress:
                progress = len(markers)
                deadline = time.monotonic() + timeout
            if markers == expected:
                boots = expected.count("S3:loader")
                if trace.count(b"ESP-ROM:esp32s3") != boots or trace.count(b"SPI_FLASH_BOOT") != boots:
                    raise RuntimeError("Missing ESP32-S3 flash boot banner")
                if expected[-1] == "S3:halt":
                    # The loader must stay stopped. With -no-reboot, a reset yields EOF.
                    if not trace.endswith(b"S3:halt\n") or selector.select(1.0) or process.poll() is not None:
                        raise RuntimeError("Unexpected output, reset or exit after halt")
                return bytes(trace)
        raise RuntimeError(f"Boot timeout: {bytes(trace[-1024:])!r}")


def digest(disk):
    with disk.open("rb") as stream:
        result = hashlib.sha256()
        for block in iter(lambda: stream.read(65536), b""):
            result.update(block)
        return result.digest()


def boot(qemu, directory, name, sequence, *, persist=False):
    disk = directory / name
    if disk.is_symlink() or not disk.is_file() or disk.stat().st_size != 8 * 1024 * 1024:
        raise ValueError(f"{name}: expected an 8 MiB regular file")
    before = digest(disk)
    # The emulator writes flash to the disk in the background and reads a
    # page it maps from the disk at once, so an app mapped right after it
    # was written could show old bytes. With copy-on-read a read waits for
    # the writes under it.
    # Only disposable copies run without an overlay.
    overlay = "" if persist else ",snapshot=on"
    args = [qemu, "-machine", "esp32s3", "-nographic", "-monitor", "none", "-serial", "stdio",
            "-nic", "none", "-drive", f"file={name},if=mtd,format=raw,copy-on-read=on{overlay}"]
    if "S3:loader" not in sequence:
        args.append("-no-reboot")
    with subprocess.Popen(args, cwd=directory, stdin=subprocess.PIPE, stdout=subprocess.PIPE) as p:
        try:
            trace = check_uart(p, ["S3:loader", *sequence])
        finally:
            p.terminate()
            try:
                p.wait(timeout=2)
            except subprocess.TimeoutExpired:
                p.kill()
    if not persist and digest(disk) != before:
        raise RuntimeError(f"{name}: backing file changed")
    print(name, "ROM -> S3:loader ->", " ".join(sequence), flush=True)
    return trace


def persistence(qemu, directory, startup, translated):
    source = directory / "session.raw"
    if source.is_symlink() or not source.is_file() or source.stat().st_size != 8 * 1024 * 1024:
        raise ValueError("Invalid keyboard fixture")
    with tempfile.TemporaryDirectory(prefix="sumi-flash-") as work:
        disk = Path(work) / "settings.raw"
        shutil.copyfile(source, disk)

        def run(marker):
            before = disk.read_bytes()
            motion = ["@motion-offline"] if marker == "@created" else []
            begin = startup if marker == "@created" else translated
            if marker == "@home-restored":
                home = frame_crcs(True)[83]
                begin = [f"F{home:08x}" if line.startswith("F") else line for line in translated]
            sound = ["@speaker-ok"] if marker == "@created" else []
            boot(qemu, disk.parent, disk.name, [*begin, "@battery-65", *motion, *sound, marker], persist=True)
            after = disk.read_bytes()
            if before[:0x10000] != after[:0x10000] or before[0x20000:] != after[0x20000:]:
                raise RuntimeError("Write outside the settings volume")
            if (before == after) != (marker in ("@restored", "@home-restored")):
                raise RuntimeError(f"Unexpected write behavior for {marker}")
            return after

        original = run("@created")
        updated = run("@updated")
        run("@restored")
        # Optional Level calibration, QR, timer, settings, idle save and one appended edit.
        level = "@qr-mapped" in startup
        commits = 6 if level else 5
        last = 0x11000 + (commits - 1) * 256
        if (original[0x11000:last] != updated[0x11000:last] or
                updated[last:last + 4] != b"SKV2"):
            raise RuntimeError("Missing or overwritten commit")

        # Independently check the on-disk CRC and exercise generation wrap.
        wrapped = bytearray(updated)
        for i in range(commits):
            at = 0x11000 + i * 256
            magic, generation, size, crc = struct.unpack_from("<4I", wrapped, at)
            body = wrapped[at + 16:at + size]
            preferences = i >= commits - 3
            signature = b"SKV2" if level or preferences else b"SKV1"
            if (magic != int.from_bytes(signature, "little") or generation != i + 1 or not 54 <= size <= 256 or
                    zlib.crc32(wrapped[at:at + 12] + body) != crc):
                raise RuntimeError(f"Bad native snapshot {i}")
            if level and not body.endswith(struct.pack("<16s16sHii", b"level", b"zero", 8, 0, 3000)):
                raise RuntimeError("Missing or incorrect Level calibration")
            setting = struct.pack("<16s16sH3sBBBB", b"!system", b"display", 7, b"pl", 8, 2, 6, int(level))
            if (setting in body) != preferences:
                raise RuntimeError("Incorrect display settings")
            struct.pack_into("<I", wrapped, at + 4, (i + 1 - commits) & 0xffffffff)
            struct.pack_into("<I", wrapped, at + 12, zlib.crc32(wrapped[at:at + 12] + body))
        disk.write_bytes(wrapped)
        run("@restored")

        # A valid CRC cannot make a five-byte timer setting fit its key.
        # Move one byte from the note, keeping the total length unchanged.
        at = last
        struct.pack_into("<HH", wrapped, at + 16, 1, 5)
        struct.pack_into("<I", wrapped, at + 12,
                         zlib.crc32(wrapped[at:at + 12] + wrapped[at + 16:at + size]))
        disk.write_bytes(wrapped)
        run("@updated")
        run("@restored")

        # Lose the final header, retaining the already programmed body.
        # A dirty next bank forces a real ROM erase before the replacement.
        disk.write_bytes(updated)
        with disk.open("r+b") as f:
            f.seek(last)
            f.write(b"\xff" * 16)
            f.seek(0x14000)
            f.write(b"\x00" * 4096)
        run("@updated")
        run("@restored")

        if level:
            # Use a second note to select the first-start keys. Only the
            # firmware can produce the home record and the following boot.
            trial = bytearray(updated)
            trial[last + 54:last + 56] = b"AH"
            struct.pack_into("<I", trial, last + 12,
                             zlib.crc32(trial[last:last + 12] + trial[last + 16:last + size]))
            disk.write_bytes(trial)
            saved = run("@setup-committed")
            home = struct.pack("<16s16sH6B", b"!system", b"home", 6, 1, 1, 1, 0, 0, 0)
            if home not in saved[last + 256:0x20000]:
                raise RuntimeError("Missing or incorrect home record")
            run("@home-restored")


def card_launch(qemu, directory, apps, flash, source):
    def begin(entries):
        return ["S3:primary", "@ready", *catalog(entries), "@store-ready", "@first",
                f"F{zlib.crc32(flash):08x}", "@interactive", "@timer-ok"]

    missing = {name: crc for name, crc in apps.items() if name != "level"}
    disk = directory / f"{source}.raw"
    expected = bytearray(disk.read_bytes())
    # No store, original app, cache tag or other flash byte may change.
    level = (ROOT / "build/s3/boot/apps/level.app").read_bytes()
    start = len(expected) - 65536
    expected[start:start + len(level)] = level
    if source == "card":
        steps = ["@card-signed", "@card-rejected", "@card-failed", "@previous-ok",
                 "@card-failed", "@previous-ok", "@card-open"]
    else:
        steps = ["@usb-confirm", "@usb-declined", "@usb-installed"]
    boot(qemu, directory, disk.name, [*begin(missing), *steps, "@motion-offline"], persist=True)
    if disk.read_bytes() != expected:
        raise RuntimeError("Card launch changed unexpected bytes on flash")
    cached = {**missing, "level": apps["level"]}
    boot(qemu, directory, disk.name, [*begin(cached), "@motion-offline"], persist=True)
    if disk.read_bytes() != expected:
        raise RuntimeError("Cached app launch changed flash")


def official(qemu, directory):
    """The list of official packages written to flash, then kept across a restart."""
    with tempfile.TemporaryDirectory(prefix="sumi-flash-") as work:
        disk = Path(work) / "official.raw"
        shutil.copyfile(directory / "official.raw", disk)
        before = disk.read_bytes()
        boot(qemu, disk.parent, disk.name, ["S3:primary", "@official-grammar", "@official-signature",
                                            "@official-sequence", "@official-done"], persist=True)
        after = disk.read_bytes()
        if before[:0xb000] != after[:0xb000] or before[0xf000:] != after[0xf000:] or before == after:
            raise RuntimeError("Official list written outside its two copies")
        boot(qemu, disk.parent, disk.name, ["S3:primary", "@official-kept", "@official-done"],
             persist=True)
        if disk.read_bytes() != after:
            raise RuntimeError("Reading the official list changed flash")


def card_apps(qemu, directory):
    """Apps on the card: copied, refused, run, evicted and run again without
    the card, one with services no pinned app imports. Only the library's
    pages and the official list change."""
    with tempfile.TemporaryDirectory(prefix="sumi-flash-") as work:
        disk = Path(work) / "card-apps.raw"
        shutil.copyfile(directory / "card-apps.raw", disk)
        before = disk.read_bytes()
        boot(qemu, disk.parent, disk.name, ["S3:primary", "@apps-start", "@apps-look",
                                            "@apps-foreign", "@apps-mismatch", "@apps-spare",
                                            "@apps-probe", "@apps-wide", "@apps-evict", "@apps-without-card",
                                            "@apps-done"],
             persist=True)
        after = disk.read_bytes()
    sys.path.insert(0, str(ROOT / "tools"))
    from flash_layout import partitions
    apps = partitions()["apps"]
    library = apps.offset + 17 * 65536
    official = (0xb000, 0xf000)
    changed = [i for i in range(0, len(before), 4096) if before[i:i + 4096] != after[i:i + 4096]]
    outside = [i for i in changed if not (apps.offset <= i < library or official[0] <= i < official[1])]
    if outside or before[library:] != after[library:]:
        raise RuntimeError(f"Card apps changed flash outside the library: {[hex(i) for i in outside]}")
    if not any(apps.offset <= i < library for i in changed):
        raise RuntimeError("Card apps wrote nothing to the library")


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("directory", type=Path)
    parser.add_argument("--apps", action="store_true")
    args = parser.parse_args()
    directory = args.directory.resolve(strict=True)
    qemu = shutil.which(os.environ.get("QEMU_XTENSA", "qemu-system-xtensa"))
    if not qemu:
        sys.exit("Set QEMU_XTENSA to Espressif qemu-system-xtensa with the esp32s3 machine")
    qemu = os.path.abspath(qemu)
    boot(qemu, directory, "update.raw", ["S3:primary", "@update-vector", "@update-public",
                                          "@update-file", "@update-done"])
    official(qemu, directory)
    boot(qemu, directory, "window.raw",
         ["S3:primary", "@window-mapped-100", "@window-crc", "@window-done"])
    trace = boot(qemu, directory, "multipage.raw",
                 ["S3:primary", "@multipage-start", "@wide-mapped", "@narrow-mapped", "@relaunch-20",
                  "@changed-pages-refused", "@end-refused", "@multipage-done"])
    launch = dict(re.findall(rb"^multipage: map cycles ([a-z]+) (\d+)\r?$", trace, re.M))
    if sorted(launch) != [b"narrow", b"wide"]:
        raise RuntimeError("Missing multi-page map cycles")
    print("Launch checks in emulator: four pages", int(launch[b"wide"]), "cycles, one page",
          int(launch[b"narrow"]), flush=True)
    trace = boot(qemu, directory, "fiber.raw", ["S3:primary", "@fiber-start", "@fiber-deep",
                                                "@fiber-cost", "@fiber-canary", "@fiber-done"])
    cost = re.findall(rb"^fiber: cycles per switch (\d+)\r?$", trace, re.M)
    peaks = re.findall(rb"^fiber: peak bytes (\d+)\r?$", trace, re.M)
    if len(cost) != 1 or len(peaks) != 3:
        raise RuntimeError("Missing fiber switch cost or stack peaks")
    print("Fiber switch in emulator", int(cost[0]), "cycles, peaks",
          " ".join(p.decode() for p in peaks), flush=True)
    trace = boot(qemu, directory, "p256.raw", ["S3:primary", "@p256-vector", "@p256-cost",
                                                "@p256-done"])
    costs = dict(re.findall(rb"^ble-p256: ([a-z ]+?) (\d+)", trace, re.M))
    names = (b"public", b"valid", b"shared", b"budget", b"key work", b"polls", b"longest poll")
    if sorted(costs) != sorted(names):
        raise RuntimeError("Missing BLE P-256 costs")
    # QEMU's CCOUNT follows host time: these vary and are not chip time.
    print("BLE P-256 in emulator, cycles: public", int(costs[b"public"]), "valid",
          int(costs[b"valid"]), "shared", int(costs[b"shared"]), "key work",
          int(costs[b"key work"]), "in", int(costs[b"polls"]), "polls, longest",
          int(costs[b"longest poll"]), flush=True)
    trace = boot(qemu, directory, "bench.raw", [
        "S3:primary", "@same dim, assembly against C", "@same transpose, assembly against C",
        "@same white over colour, assembly against C", "@bench-done"])
    bias = re.findall(rb"^ldxq: (-4|0)$", trace, re.M)
    rows_seen = re.findall(rb"^bench: [^\n]+ \d+ cycles \d+ [^\n]+$", trace, re.M)
    if len(bias) != 1 or len(rows_seen) != 36:
        raise RuntimeError("Missing indexed load probe or graphics cases")
    print("EE.LDXQ.32 byte offset in emulator", int(bias[0]), flush=True)
    sys.path.insert(0, str(ROOT / "tests/device/bare_ram"))
    from buffer_results import rows
    for variant in ("direct", "scheduled"):
        rows(boot(qemu, directory, f"{variant}.raw", ["S3:primary", "@ready", "@done"]))
    boot(qemu, directory, "kv.raw", ["S3:primary", "@kv-ram", "@kv-five-banks",
                                      "@kv-recovered-5", "@kv-reused-7", "@kv-done"])
    boot(qemu, directory, "file.raw", ["S3:primary", "@file-ram", "@file-done"])
    sys.path.insert(0, str(ROOT / "tests/device/core_ram"))
    from results import check
    check(boot(qemu, directory, "core.raw", ["S3:primary", "core: graphics same",
                                             "core: rate same", "core: done"]))
    apps = packages() if args.apps else None
    flash = FRAMES.with_name("flash-apps.rgb565" if args.apps else "flash.rgb565").read_bytes()
    if len(flash) != FRAME_SIZE:
        raise ValueError("Invalid flash launcher reference")
    startup = ["S3:primary", "@ready", *catalog(apps), "@store-ready", "@first",
               f"F{zlib.crc32(flash):08x}", "@interactive", "@timer-ok"]
    boot(qemu, directory, "cardputer.raw", startup)
    polish = FRAMES.with_name("flash-pl.rgb565").read_bytes()
    if len(polish) != FRAME_SIZE or polish == flash:
        raise ValueError("Invalid Polish launcher reference")
    translated = [f"F{zlib.crc32(polish):08x}" if line.startswith("F") else line for line in startup]
    persistence(qemu, directory, startup, translated)
    sequence = desktop(apps)
    for _ in range(2):
        boot(qemu, directory, "disk.raw", sequence)
    if apps is not None:
        boot(qemu, directory, "hid.raw",
             [*startup, "@hid-local", "@hid-online", "@hid-key", "@motion-offline",
              "@hid-mouse", "@hid-ok", "@hid-news"])
        boot(qemu, directory, "portal.raw",
             [*startup, "@portal-link", "@portal-paired", "@portal-ok"])
        boot(qemu, directory, "vault.raw",
             [*startup, "@vault-working", "@vault-empty", "@vault-saved", "@vault-working",
              "@vault-open", "@vault-ok"])
        boot(qemu, directory, "voice.raw",
             [*startup, "@voice-saved", "@voice-paused", "@voice-end", "@voice-offline", "@voice-ok",
              "@player-app", "@player-background", "@player-end"])
        for source in ("card", "transfer"):
            card_launch(qemu, directory, apps, flash, source)
        card_apps(qemu, directory)
        level = bytearray((ROOT / "build/s3/boot/apps/level.app").read_bytes())
        level[-1] ^= 1
        changed = {**apps, "level": zlib.crc32(level[16:])}
        boot(qemu, directory, "changed-level.raw", desktop(changed, level_refused=True))
        qr = bytearray((ROOT / "build/s3/boot/apps/qr.app").read_bytes())
        qr[-1] ^= 1
        apps["qr"] = zlib.crc32(qr[16:])
        boot(qemu, directory, "changed-app.raw", desktop(apps, refused=True))
        del apps["qr"]
        boot(qemu, directory, "bad-app.raw", desktop(apps, refused=True))
    rescue = FRAMES.with_name("rescue.rgb565").read_bytes()
    if len(rescue) != FRAME_SIZE or rescue == flash:
        raise ValueError("Invalid rescue launcher reference")
    recovery = ["S3:rescue", "@recovery-check", "@recovery", "@ready", "@first",
                f"F{zlib.crc32(rescue):08x}", "@interactive", "@timer-ok"]
    if apps is not None:
        boot(qemu, directory, "mapped-error.raw", recovery)
        boot(qemu, directory, "mapped-tail.raw", recovery)
    # Give the fallback a writable private disk. Even one changed byte fails.
    with tempfile.TemporaryDirectory(prefix="sumi-rescue-") as work:
        source = directory / "fallback.raw"
        disk = Path(work) / source.name
        shutil.copyfile(source, disk)
        boot(qemu, disk.parent, disk.name, recovery, persist=True)
        if digest(source) != digest(disk):
            raise RuntimeError("The recovery desktop modified flash")
    boot(qemu, directory, "trial.raw", ["S3:primary", "@confirmed", "S3:loader", "S3:primary",
                                        "@waiting", "@expired", "S3:loader", "S3:unconfirmed",
                                        *recovery])
    boot(qemu, directory, "rejected.raw", ["S3:halt"])


if __name__ == "__main__":
    main()
