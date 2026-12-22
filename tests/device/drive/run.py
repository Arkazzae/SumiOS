"""Lend the card in the Cardputer to this Mac as a USB drive, from RAM, and
check what arrives. Use a card without anything of value: macOS writes its
own files to it. Nothing is written to flash. See README.md.

--look only reads the card and prints what is on it. Run it first."""
import argparse
import fcntl
import hashlib
import os
from pathlib import Path
import plistlib
import re
import subprocess
import sys
import time

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[2]
sys.path.insert(0, str(ROOT / "targets/s3"))
from image import decode
from run import download, temporary
from s3_serial import open_line

LOG = ROOT / "build/drive_probe/last.log"
NAME = "sumi-usb-test.bin"
STATES = "off starting waiting on quiet returning back failed".split()
WHYS = "ejected torn lost no-card busy no-usb".split()
LIMIT = 240  # The image takes the card back by itself then.


START = time.monotonic()


def say(text):
    print(f"{time.monotonic() - START:6.1f} s  {text}", flush=True)


def usb():
    """What the Mac sees of Espressif's USB devices, whatever they are."""
    out = subprocess.run(["ioreg", "-p", "IOUSB", "-l", "-w0"], capture_output=True, text=True, timeout=30).stdout
    found = []
    for part in out.split("+-o ")[1:]:
        if re.search(r'"idVendor" = 12346\b', part):
            product = re.search(r'"idProduct" = (\d+)', part)
            speed = re.search(r'"Device Speed" = (\d+)', part)
            found.append(f"303a:{int(product[1]):04x}" + (f" speed {speed[1]}" if speed else ""))
    return ", ".join(found) or "nothing"


def disks():
    out = subprocess.run(["diskutil", "list", "-plist", "external", "physical"],
                         capture_output=True, check=True, timeout=30).stdout
    return plistlib.loads(out)["WholeDisks"]


def info(name):
    out = subprocess.run(["diskutil", "info", "-plist", name], capture_output=True, timeout=30)
    return plistlib.loads(out.stdout) if out.returncode == 0 else {}


def ours(before, seconds):
    """The disk that came since, and only if it says that it is ours."""
    end = time.monotonic() + seconds
    last = None
    while time.monotonic() < end:
        if (now := usb()) != last:
            say(f"USB: {now}")
            last = now
        for name in disks():
            about = info(name)
            if name not in before and about.get("BusProtocol") == "USB" and not about.get("Internal") and \
                    about.get("IORegistryEntryName", "").startswith("SumiOS "):
                return name, about
        time.sleep(0.3)
    print(subprocess.run(["diskutil", "list", "external"], capture_output=True, text=True).stdout)
    tree = subprocess.run(["ioreg", "-r", "-n", "SumiOS SD card", "-l", "-w0"], capture_output=True, text=True).stdout
    (LOG.parent / "ioreg.txt").write_text(tree)
    print("\n".join(re.findall(r"^.*\+-o .*$", tree, re.M)))
    raise RuntimeError("No SumiOS drive appeared")


def mounted(disk, seconds):
    end = time.monotonic() + seconds
    while time.monotonic() < end:
        out = subprocess.run(["diskutil", "list", "-plist", disk], capture_output=True, timeout=30)
        if out.returncode:
            raise RuntimeError("The drive went away")
        for whole in plistlib.loads(out.stdout)["AllDisksAndPartitions"]:
            for part in [whole, *whole.get("Partitions", [])]:
                if part.get("MountPoint"):
                    return Path(part["MountPoint"])
        time.sleep(0.3)
    raise RuntimeError("macOS did not mount the drive")


def write(path, data):
    fd = os.open(path, os.O_WRONLY | os.O_CREAT | os.O_TRUNC, 0o644)
    try:
        fcntl.fcntl(fd, fcntl.F_NOCACHE, 1)
        for at in range(0, len(data), 65536):
            os.write(fd, data[at:at + 65536])
        fcntl.fcntl(fd, fcntl.F_FULLFSYNC)
    finally:
        os.close(fd)


def read(path):
    fd = os.open(path, os.O_RDONLY)
    try:
        fcntl.fcntl(fd, fcntl.F_NOCACHE, 1)
        data = bytearray()
        while piece := os.read(fd, 65536):
            data += piece
        return bytes(data)
    finally:
        os.close(fd)


def use(before, size, pull):
    start = time.monotonic()
    disk, about = ours(before, 22)
    print(f"{disk} after {time.monotonic() - start:.1f} s: {about['IORegistryEntryName']}, "
          f"{about['TotalSize']} bytes, {about.get('DeviceBlockSize')} a block", flush=True)
    folder = mounted(disk, 90)
    print(f"Mounted after {time.monotonic() - start:.1f} s, {about.get('Content') or 'no table'}", flush=True)
    data = os.urandom(size)
    begin = time.monotonic()
    if pull:
        print("PULL THE CABLE NOW", flush=True)
        try:
            while time.monotonic() - begin < 90:
                write(folder / "sumi-usb-pull.bin", data)
        except OSError as error:
            print(f"The write ended: {error.strerror}, after {time.monotonic() - begin:.1f} s", flush=True)
            return None
        raise RuntimeError("Nobody pulled the cable")
    write(folder / NAME, data)
    middle = time.monotonic()
    print(f"Wrote {size} bytes in {middle - begin:.2f} s, {size / 1024 / (middle - begin):.0f} KB/s", flush=True)
    same = read(folder / NAME) == data
    print(f"Read them in {time.monotonic() - middle:.2f} s, "
          f"{size / 1024 / (time.monotonic() - middle):.0f} KB/s, same: {same}", flush=True)
    for _ in range(10):  # Spotlight may still hold a volume that has just come.
        out = subprocess.run(["diskutil", "eject", disk], capture_output=True, text=True, timeout=60)
        say(f"Eject: {(out.stdout or out.stderr).strip()}")
        if not out.returncode:
            break
        time.sleep(3)
    if not same or out.returncode:
        raise RuntimeError("Reading back or ejecting failed")
    return hashlib.sha256(data).hexdigest()


def listen(port, marker, seconds, data=None):
    data = bytearray() if data is None else data
    end = time.monotonic() + seconds
    while time.monotonic() < end:
        data += port.read(port.in_waiting or 1)
        if marker in data:
            return data
    raise RuntimeError(f"Missing {marker!r} after {bytes(data[-200:])!r}")


def again(path, seconds):
    """The serial port, once the image has given the pins back."""
    end = time.monotonic() + seconds
    while time.monotonic() < end:
        try:
            return open_line(path)
        except OSError:
            time.sleep(0.2)
    raise RuntimeError("The serial port did not come back: press the reset button")


def fields(line):
    return {k: int(v, 16) for k, v in re.findall(r" (\w+)=([0-9a-f]{8})\b", line)}


def judge(text, digest):
    states = []
    for line in text.splitlines():
        if " state " in line:
            f = fields(line)
            states.append(STATES[f["state"]])
            print(f"{f['ms']:7} ms  {states[-1]:9} {WHYS[f['why']] if f['state'] >= 5 else '':8} {f['kb']} KB")
            last = WHYS[f["why"]]
        elif " drive " in line:
            f = fields(line)
            print(", ".join(f"{k} {v}" for k, v in f.items()))
        elif " file " in line:
            f = fields(line)
    if digest is None:
        return bool(states) and last in ("torn", "lost") and states[-1] == "back"
    found = re.search(r" sha256 ([0-9a-f]{64})", text)
    same = bool(f["there"] and f["whole"] and found and found[1] == digest)
    print(f"The Cardputer reads the same bytes: {same}")
    return same and states[-1] == "back" and last == "ejected"


def lend(esp, image, args):
    before = disks()
    download(esp, image)
    data = listen(esp.port, b"@lending\n", 5)
    say("The Cardputer lends the card")
    esp.port.close()
    trouble, digest = None, None
    try:
        digest = use(before, args.kilobytes * 1024, args.pull)
    except (RuntimeError, OSError, subprocess.SubprocessError) as error:
        trouble = error
        say(f"Trouble: {error}")
    esp.port = again(args.port, LIMIT + 60)
    esp.port.timeout = 0.1
    say(f"The serial port is back. USB: {usb()}")
    try:
        listen(esp.port, b"@done\n", 30, data)
    finally:
        LOG.write_bytes(data)
    text = data[data.rindex(b"@report\n"):].decode(errors="replace")
    if trouble:
        print(text)
    good = judge(text, digest)
    if trouble or not good:
        raise RuntimeError(f"FAILED {trouble or ''}")
    print("PASSED", flush=True)


def look(esp, image):
    download(esp, image)
    data = listen(esp.port, b"@done\n", 60)
    LOG.write_bytes(data)
    print(data.decode(errors="replace"))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("port", nargs="?")
    kind = parser.add_mutually_exclusive_group()
    kind.add_argument("--look", action="store_true")
    kind.add_argument("--pull", action="store_true", help="the owner pulls the cable during a write")
    parser.add_argument("--kilobytes", type=int, default=4096)
    parser.add_argument("--expect-version")
    parser.add_argument("--expect-apps", type=int)
    parser.add_argument("--expect-native", action="store_true")
    args = parser.parse_args()
    if args.expect_native and (args.expect_version is not None or args.expect_apps is not None):
        parser.error("--expect-native cannot check a release version or app count")
    if args.port and not args.expect_native and (args.expect_version is None or args.expect_apps is None):
        parser.error("say what the installed system is: --expect-version and --expect-apps")
    subprocess.run(["sh", HERE / "build.sh"], cwd=ROOT, check=True)
    image = decode((ROOT / f"build/drive_probe/{'look' if args.look else 'drive'}.bin").read_bytes())
    if args.port:
        temporary(args, lambda esp: look(esp, image) if args.look else lend(esp, image, args))


if __name__ == "__main__":
    main()
