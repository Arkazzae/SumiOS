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
sys.path.insert(0, str(ROOT / "targets/s3"))
from check import column_order
FRAMES = ROOT / "build/s3/frames.rgb565"
FRAME_SIZE = 240 * 135 * 2
# The main stack and the deepest use of it that passes (guard.h).
STACK_BYTES = 12 * 1024
STACK_LIMIT = 10240
# "K", bytes, then 0 after the first picture or 1 at the end of a session.
STACK_LINE = re.compile(rb"K([0-9a-f]{8}) 0000000([01]) 00000000")
STACK_FIRST, STACK_END = 0, 1


def all_packages():
    """The built packages in the app builder's folder order, each one checked."""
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


def packages(tour=False):
    items = all_packages()
    path = Path(__file__).with_name("tour.txt") if tour else ROOT / "apps/preinstalled.txt"
    return {name: items[name] for name in path.read_text().split()}


def crc32(frame):
    """As the board takes it of a host's frame."""
    return zlib.crc32(column_order(frame))


def first_picture(name):
    """What the system says of its first picture, as the host drew it. QEMU
    has no DMA here, so the CPU feeds the panel from the start."""
    frame = FRAMES.with_name(f"{name}.rgb565").read_bytes()
    if len(frame) != FRAME_SIZE:
        raise ValueError(f"Invalid launcher reference {name}")
    return ["@first", "@display-cpu", f"F{crc32(frame):08x}"]


def frame_crcs(packaged):
    raw = (FRAMES.with_name("frames-apps.rgb565") if packaged else FRAMES).read_bytes()
    if len(raw) != (122 if packaged else 12) * FRAME_SIZE:
        raise ValueError("Unexpected number of native RGB565 frames")
    crcs = [crc32(raw[i:i + FRAME_SIZE]) for i in range(0, len(raw), FRAME_SIZE)]
    # The packaged launcher starts on System, which the tour also returns to.
    distinct = 10 if packaged else 11
    if (len(set(crcs[:12])) != distinct or crcs[0] != crcs[11] or crcs[0] != crcs[-1] or
            (packaged and crcs[5] != crcs[0])):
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
    # Offline, each network app draws a scene of its own.
    if packaged and (len(set(crcs[110:119])) != 9 or
                     crcs[119] in crcs[:119] or crcs[120] in crcs[:120] or crcs[121] != crcs[0]):
        raise ValueError("Invalid network app, analyser, synth or close frames")
    return crcs


def catalog(apps):
    """What the board says once its library has read the apps partition."""
    return [] if apps is None else [f"@apps {len(apps)}"]


def desktop(apps=None, refused=None, level=None):
    """`refused` and `level`: what the board says of QR or Level when it does not open."""
    crcs = frame_crcs(apps is not None)
    markers = ["S3:primary", "@desktop", *catalog(apps)]
    if apps is not None:
        markers.append(refused or "@qr-mapped")
    if refused:
        crcs = [crcs[0], *crcs[12:15]]
    if level:
        crcs = crcs[:13]
    markers.extend(f"@frame {crc:08x}" for crc in crcs)
    if level:
        markers.append(level)
    elif apps is not None and not refused:
        markers.extend(("@qr-reopened 100", "@level-reopened 100"))
    return [*markers, "@desktop-ok"]


def check_uart(process, expected):
    # Keep stdin open. Closing the stdio backend also stops UART output on macOS.
    # Bound each wait between expected UART markers. A slow host can
    # still make steady progress through a long series of frames.
    slow = any(marker in expected for marker in ("@native-staged", "@native-confirmed", "@vault-working", "@arena-ok"))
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
            # A bare F stands for a frame that no host picture covers.
            markers = [e if e == "F" and m[0] == "F" else m
                       for m, e in zip(markers, [*expected, *markers[len(expected):]])]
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


def stack_depths(trace, required=()):
    """The deepest use of the main stack in a trace, by the moment of the
    report. A damaged line, a required one that is missing and a use over
    the limit fail."""
    depths = {}
    for line in trace.split(b"\n")[:-1]:
        if not line.startswith(b"K"):
            continue
        found = STACK_LINE.fullmatch(line.rstrip(b"\r"))
        if not found or not int(found[1], 16):
            raise RuntimeError(f"Damaged stack report: {line!r}")
        used, when = int(found[1], 16), int(found[2])
        depths[when] = max(used, depths.get(when, 0))
    missing = sorted(set(required) - set(depths))
    if missing:
        raise RuntimeError(f"Missing stack report {missing}")
    worst = max(depths.values(), default=0)
    if worst > STACK_LIMIT:
        raise RuntimeError(f"Main stack used {worst} of {STACK_BYTES} bytes, over {STACK_LIMIT}")
    return depths


def digest(disk):
    with disk.open("rb") as stream:
        result = hashlib.sha256()
        for block in iter(lambda: stream.read(65536), b""):
            result.update(block)
        return result.digest()


def boot(qemu, directory, name, sequence, *, persist=False, stack=()):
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
    depths = stack_depths(trace, stack)
    print(name, "ROM -> S3:loader ->", " ".join(sequence), flush=True)
    if depths:
        print(f"{name}: main stack, deepest use {max(depths.values())} of {STACK_BYTES} bytes",
              flush=True)
    return trace


def snapshots(raw):
    """Offset, magic, generation, bytes and CRC of each commit in the first bank."""
    at = 0x11000
    while at < 0x14000 and raw[at:at + 4] in (b"SKV1", b"SKV2"):
        magic, generation, size, crc = struct.unpack_from("<4sIII", raw, at)
        if not 54 <= size <= 0x14000 - at:
            raise RuntimeError(f"Bad size of the native snapshot at {at:#x}")
        yield at, magic, generation, size, crc
        at += (size + 255) & ~255


def persistence(qemu, directory, startup, translated):
    source = directory / "session.raw"
    if source.is_symlink() or not source.is_file() or source.stat().st_size != 8 * 1024 * 1024:
        raise ValueError("Invalid keyboard fixture")
    with tempfile.TemporaryDirectory(prefix="sumi-flash-") as work:
        disk = Path(work) / "settings.raw"
        shutil.copyfile(source, disk)
        # Only the packaged board has the stack guard.
        level = any(line.startswith("@apps") for line in startup)

        def run(marker):
            before = disk.read_bytes()
            motion = ["@motion-offline"] if marker == "@created" else []
            begin = startup if marker == "@created" else translated
            if marker == "@home-restored":
                home = frame_crcs(True)[83]
                begin = [f"F{home:08x}" if line.startswith("F") else line for line in translated]
            sound = ["@speaker-ok"] if marker == "@created" else []
            boot(qemu, disk.parent, disk.name, [*begin, "@battery-65", *motion, *sound, marker], persist=True,
                 stack=(STACK_FIRST, STACK_END) if level else ())
            after = disk.read_bytes()
            if before[:0x10000] != after[:0x10000] or before[0x20000:] != after[0x20000:]:
                raise RuntimeError("Write outside the settings volume")
            if (before == after) != (marker in ("@restored", "@home-restored")):
                raise RuntimeError(f"Unexpected write behavior for {marker}")
            return after

        original = run("@created")
        updated = run("@updated")
        run("@restored")
        # Optional Level calibration, QR, timer, settings and idle save. With
        # apps, also when each was last opened, in a commit of its own or
        # together with other values. Then one appended edit.
        before, commits = list(snapshots(original)), list(snapshots(updated))
        if (len(commits) != len(before) + 1 or len(commits) < (6 if level else 5) or
                original[0x11000:commits[-1][0]] != updated[0x11000:commits[-1][0]]):
            raise RuntimeError("Missing or overwritten commit")

        # Independently check the on-disk CRC and exercise generation wrap.
        wrapped = bytearray(updated)
        zero = struct.pack("<16s16sHii", b"level", b"zero", 8, 0, 3000)
        setting = struct.pack("<16s16sH3sBBBB", b"!system", b"display", 7, b"pl", 8, 2, 6, int(level))
        opened = struct.pack("<16s16sH", b"!system", b"apps", 45)
        have = {zero: 0, setting: 0, opened: 0}
        for i, (at, magic, generation, size, crc) in enumerate(commits):
            body = wrapped[at + 16:at + size]
            if generation != i + 1 or zlib.crc32(wrapped[at:at + 12] + body) != crc:
                raise RuntimeError(f"Bad native snapshot {i}")
            for value in have:
                if have[value] and value not in body:
                    raise RuntimeError(f"Native snapshot {i} lost {value[:32]!r}")
                have[value] += value in body
            tail = any(value in body for value in have)
            if (magic == b"SKV2") != tail or (zero in body and not body.endswith(zero)):
                raise RuntimeError(f"Bad order or format of the native snapshot {i}")
            struct.pack_into("<I", wrapped, at + 4, (i + 1 - len(commits)) & 0xffffffff)
            struct.pack_into("<I", wrapped, at + 12, zlib.crc32(wrapped[at:at + 12] + body))
        # Settings, idle save and the edit come last. Level comes first.
        if have[setting] != 3 or (level and (have[zero] < 5 or have[opened] < 5)):
            raise RuntimeError("Missing settings, Level calibration or times of opening")
        last, _, _, size, _ = commits[-1]
        after_last = last + ((size + 255) & ~255)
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
            if home not in saved[after_last:0x20000]:
                raise RuntimeError("Missing or incorrect home record")
            run("@home-restored")


def signed_card(qemu, directory, startup):
    """A signed update on the card, a changed one and a card pulled out.
    Looking at them writes nothing to flash."""
    disk = directory / "card.raw"
    before = digest(disk)
    boot(qemu, directory, disk.name, [*startup, "@card-signed", "@card-rejected",
                                      "@card-rejected", "@card-ok"], persist=True)
    if digest(disk) != before:
        raise RuntimeError("Reading an update from the card changed flash")


def usb_install(qemu, directory, apps, startup):
    """Level over USB, declined first, then in the pages it had, and opened
    again after a restart."""
    def begin(count):
        return [f"@apps {count}" if line.startswith("@apps") else line for line in startup]

    disk = directory / "transfer.raw"
    expected = bytearray(disk.read_bytes())
    level = (ROOT / "build/s3/boot/apps/level.app").read_bytes()
    release = (ROOT / "build/s3/boot/apps/tour.bin").read_bytes()
    start = len(expected) - len(release) + release.index(level)
    if set(expected[start:start + len(level)]) != {255}:
        raise ValueError("Expected a disk without Level")
    expected[start:start + len(level)] = level

    def check(what):
        # The store may keep when Level was opened. Nothing else changes.
        after = disk.read_bytes()
        if after[:0x10000] != expected[:0x10000] or after[0x20000:] != expected[0x20000:]:
            raise RuntimeError(f"{what} changed unexpected bytes on flash")

    boot(qemu, directory, disk.name, [*begin(len(apps) - 1), "@usb-confirm", "@usb-declined",
                                      "@usb-installed", "@motion-offline"], persist=True)
    check("USB install")
    boot(qemu, directory, disk.name, [*begin(len(apps)), "@motion-offline"], persist=True)
    check("Opening the installed app")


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
    the card, one with services no other app imports. One from outside starts
    when the owner allowed it, also at the next start, without the card. Only
    the apps partition, the official list and the settings change."""
    with tempfile.TemporaryDirectory(prefix="sumi-flash-") as work:
        disk = Path(work) / "card-apps.raw"
        shutil.copyfile(directory / "card-apps.raw", disk)
        before = disk.read_bytes()
        boot(qemu, disk.parent, disk.name, ["S3:primary", "@apps-start", "@apps-look",
                                            "@apps-foreign", "@apps-mismatch", "@apps-spare",
                                            "@apps-probe", "@apps-data", "@apps-wide", "@apps-evict", "@apps-without-card",
                                            "@outside-asks", "@outside-allowed", "@apps-done"],
             persist=True)
        after = disk.read_bytes()
        boot(qemu, disk.parent, disk.name, ["S3:primary", "@apps-start", "@outside-again", "@outside-off",
                                            "@outside-dropped", "@apps-done"], persist=True)
        again = disk.read_bytes()
    sys.path.insert(0, str(ROOT / "tools"))
    from flash_layout import partitions
    apps, settings = partitions()["apps"], partitions()["settings"]
    if again[apps.offset:apps.offset + apps.size] != after[apps.offset:apps.offset + apps.size]:
        raise RuntimeError("An app from outside wrote to the library at its second start")
    end = apps.offset + apps.size
    official = (0xb000, 0xf000)
    changed = [i for i in range(0, len(before), 4096) if before[i:i + 4096] != after[i:i + 4096]]
    outside = [i for i in changed if not (apps.offset <= i < end or official[0] <= i < official[1] or
                                          settings.offset <= i < settings.offset + settings.size)]
    if outside:
        raise RuntimeError(f"Card apps changed flash outside the library: {[hex(i) for i in outside]}")
    if not any(apps.offset <= i < end for i in changed):
        raise RuntimeError("Card apps wrote nothing to the library")


def recovers(qemu, directory, startup):
    """A fault, a hang and the factory reset, each followed by a real restart.
    The third start is one that the system wanted, so no rescue opens."""
    source = directory / "recovery.raw"
    with tempfile.TemporaryDirectory(prefix="sumi-recovery-") as work:
        disk = Path(work) / source.name
        shutil.copyfile(source, disk)
        before = disk.read_bytes()
        begin = ["F" if line[0] == "F" else line for line in startup]
        crashed = list(begin)
        crashed.insert(begin.index("@store-ready") + 1, "@crash")
        trace = boot(qemu, disk.parent, disk.name,
                     [*startup, "@recovery-fault", "S3:loader", *crashed, "@recovery-record",
                      "@recovery-hang", "S3:loader", *crashed, "@recovery-erase",
                      "S3:loader", *begin, "@recovery-ok"], persist=True)
        reports = re.findall(rb"^qr [0-9.]+\r?\n(fault|hang) 0  task 2  \d+ s\r?\n"
                             rb"pc 4[0-3][0-9a-f]{6} from [0-9a-f]{8}\r?$", trace, re.M)
        if reports != [b"fault", b"hang"]:
            raise RuntimeError(f"Unexpected crash reports: {reports}")
        after = disk.read_bytes()
        if before[:0x10000] != after[:0x10000] or before[0x20000:] != after[0x20000:]:
            raise RuntimeError("The factory reset wrote outside the settings volume")
        if b"secret" in after[0x10000:0x20000] or b"token" in after[0x10000:0x20000]:
            raise RuntimeError("The factory reset left values in flash")


def guest(qemu, directory):
    """Another firmware's whole stay: written, started, back after three short runs, removed."""
    source = directory / "guest.raw"
    with tempfile.TemporaryDirectory(prefix="sumi-guest-") as work:
        disk = Path(work) / source.name
        shutil.copyfile(source, disk)
        before = disk.read_bytes()
        again = ["S3:loader", "S3:primary"]
        boot(qemu, disk.parent, disk.name,
             ["S3:primary", "@pages", "@pages", "@installed", *again, "S3:guest", "@guest 1 cause 03",
              *again, "S3:guest", "@guest 2 cause 12", *again, "S3:guest", "@guest 3 cause 12",
              # The guest restarts the CPU alone. The system wants a whole reset for itself.
              *again, *again, "@pages", "@back", "@pages", "@removed"], persist=True)
        after = disk.read_bytes()
        # The table is the old one again. The sectors that may differ are
        # the two slots' records, the guest's own and its room.
        room = [(0x9000, 0xB000), (0xF000, 0x10000), (0x2C0000, 0x770000)]
        at = 0
        for start, end in [*room, (len(before), len(before))]:
            if before[at:start] != after[at:start]:
                raise RuntimeError(f"The guest's stay changed flash before {start:#x}")
            at = end


def product(startup):
    """The packaged board as delivered starts in its first setup."""
    frame = first_picture("start-apps")[-1]
    return [frame if line[0] == "F" else line for line in startup]


def starts(qemu, directory, startup):
    """The first setup, the home screen after a restart, and once more after
    its record was damaged. The small launcher never opens."""
    source = directory / "start.raw"
    with tempfile.TemporaryDirectory(prefix="sumi-start-") as work:
        disk = Path(work) / source.name
        shutil.copyfile(source, disk)
        before = disk.read_bytes()
        begin = ["F" if line[0] == "F" else line for line in startup]
        boot(qemu, disk.parent, disk.name,
             [*product(startup), "@start-setup", "S3:loader", *begin, "@start-home",
              "S3:loader", *begin, "@start-repaired"], persist=True)
        after = disk.read_bytes()
        if before[:0x10000] != after[:0x10000] or before[0x20000:] != after[0x20000:]:
            raise RuntimeError("The first setup wrote outside the settings volume")


def flow(qemu, directory, startup, early=False):
    """The boot menu by keys alone: a guest copied from the card and started,
    the page after its three short runs, the removal, and the window."""
    source = directory / ("early.raw" if early else "flow.raw")
    with tempfile.TemporaryDirectory(prefix="sumi-flow-") as work:
        disk = Path(work) / source.name
        shutil.copyfile(source, disk)
        before = disk.read_bytes()
        begin = ["F" if line[0] == "F" else line for line in startup]
        again = ["S3:loader", "S3:primary"]
        direct = ["@pick-cancel", "@pick-direct"] if early else []
        settings = ["@pick-settings"] if early else []
        boot(qemu, disk.parent, disk.name,
             [*product(startup), "@flow-ready", "S3:loader", *direct, "S3:primary", "S3:guest", "@guest 1 cause 03",
              *again, "S3:guest", "@guest 2 cause 12", *again, "S3:guest", "@guest 3 cause 12",
              *again, "S3:loader", *begin, "@flow-back", "@flow-removed",
              "S3:loader", *settings, *begin, "@flow-list", "@flow-over"], persist=True)
        after = disk.read_bytes()
        # The settings, the two slots' records, the guest's own and its room, and
        # the shelf, which the system makes with a card in. This guest is small:
        # the apps stay as they are.
        room = [(0x9000, 0xB000), (0xF000, 0x20000), (0x2C0000, 0x530000), (0x7F0000, 0x7F1000)]
        at = 0
        for start, end in [*room, (len(before), len(before))]:
            if before[at:start] != after[at:start]:
                raise RuntimeError(f"The boot menu changed flash before {start:#x}")
            at = end


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("directory", type=Path)
    parser.add_argument("--apps", action="store_true")
    parser.add_argument("--guest", action="store_true", help="only the start of another firmware")
    args = parser.parse_args()
    directory = args.directory.resolve(strict=True)
    qemu = shutil.which(os.environ.get("QEMU_XTENSA", "qemu-system-xtensa"))
    if not qemu:
        sys.exit("Set QEMU_XTENSA to Espressif qemu-system-xtensa with the esp32s3 machine")
    qemu = os.path.abspath(qemu)
    guest(qemu, directory)
    if args.guest:
        return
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
    apps = packages(tour=True) if args.apps else None
    flash = FRAMES.with_name("flash-apps.rgb565" if args.apps else "flash.rgb565").read_bytes()
    startup = ["S3:primary", "@ready", "@store-ready", *catalog(apps),
               *first_picture("flash-apps" if args.apps else "flash"), "@interactive", "@timer-ok"]
    board = [f"@apps {len(packages())}" if line.startswith("@apps") else line for line in startup]
    boot(qemu, directory, "cardputer.raw", product(board) if args.apps else board,
         stack=(STACK_FIRST,) if args.apps else ())
    polish = FRAMES.with_name("flash-apps-pl.rgb565" if args.apps else "flash-pl.rgb565").read_bytes()
    if len(polish) != FRAME_SIZE or polish == flash:
        raise ValueError("Invalid Polish launcher reference")
    translated = [f"F{crc32(polish):08x}" if line.startswith("F") else line for line in startup]
    persistence(qemu, directory, startup, translated)
    sequence = desktop(apps)
    for _ in range(2):
        boot(qemu, directory, "disk.raw", sequence)
    if apps is not None:
        boot(qemu, directory, "hid.raw",
             [*startup, "@hid-local", "@hid-online", "@hid-key", "@motion-offline",
              "@hid-mouse", "@hid-ok", "@hid-news"])
        # Arena swaps Radio and Files for Large and Search, keeping the same count.
        boot(qemu, directory, "arena.raw",
             [*startup, "@arena 12", "@arena 24", "@arena 36", "@arena 48", "@arena-large 20",
              "@arena-change 24", "@arena-flash", "@arena-kept",
              "@arena-card-apps", "@arena-gbc", "@arena-gameboy", "@arena-nes", "@arena-p8",
              "@arena-snes", "@arena-sms-gg", "@arena-pce", "@arena-ok"])
        trace = boot(qemu, directory, "portal.raw",
                     [*startup, "@portal-link", "@portal-paired", "@portal-loaded", "@portal-private", "@portal-live",
                      "@portal-keys", "@portal-beside", "@portal-ok"])
        loads = re.findall(rb"^R([0-9a-f]{8}) ([0-9a-f]{8})\r?$", trace, re.M)
        if len(loads) != 2:
            raise SystemExit(f"portal.raw: {len(loads)} timed loads, not 2")
        for where, line in zip(("its page", "an app"), loads):
            size, ms = (int(v, 16) for v in line)
            print(f"portal.raw: {size} bytes over USB in {ms} ms, {size // max(ms, 1)} KB/s, with {where} in front",
                  flush=True)
        boot(qemu, directory, "vault.raw",
             [*startup, "@vault-working", "@vault-empty", "@vault-saved", "@vault-working",
              "@vault-open", "@vault-ok"])
        recovers(qemu, directory, startup)
        starts(qemu, directory, startup)
        flow(qemu, directory, startup)
        flow(qemu, directory, startup, early=True)
        boot(qemu, directory, "voice.raw",
             [*startup, "@voice-saved", "@voice-paused", "@voice-end", "@voice-offline", "@voice-ok",
              "@player-app", "@player-background", "@player-end"])
        signed_card(qemu, directory, startup)
        usb_install(qemu, directory, apps, startup)
        card_apps(qemu, directory)
        # A changed package still counts as an app. The gate refuses it when
        # it opens, whether its CRC was repaired or not. Only with a wrong CRC
        # is it surely damaged, and then it goes.
        boot(qemu, directory, "changed-level.raw", desktop(apps, level="@level-kept"))
        boot(qemu, directory, "changed-app.raw", desktop(apps, refused="@qr-kept"))
        boot(qemu, directory, "bad-app.raw", desktop(apps, refused="@qr-refused"))
    rescue = FRAMES.with_name("rescue.rgb565").read_bytes()
    if len(rescue) != FRAME_SIZE or rescue == flash:
        raise ValueError("Invalid rescue launcher reference")
    recovery = ["S3:rescue", "@recovery-check", "@recovery", "@ready", "@first",
                f"F{crc32(rescue):08x}", "@interactive", "@timer-ok"]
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
    # A confirmed system that stops at once, each time. The rescue says so.
    stopped = FRAMES.with_name("rescue-stopped.rgb565").read_bytes()
    if len(stopped) != FRAME_SIZE or stopped == rescue:
        raise ValueError("Invalid reference of the rescue after three stops")
    started = ["S3:primary", "@confirmed", "S3:loader"]
    told = [f"F{crc32(stopped):08x}" if line[0] == "F" else line for line in recovery]
    boot(qemu, directory, "stops.raw", [*started * 3, "S3:stopped three times", *told])
    # The clock's record over two restarts, on the emulator's RTC timer.
    again = ["S3:loader", "S3:primary", "@rtc-kept"]
    boot(qemu, directory, "rtc.raw", ["S3:primary", "@rtc-unset", *again, *again])
    boot(qemu, directory, "rejected.raw", ["S3:halt"])


if __name__ == "__main__":
    main()
