"""Run cold-boot tests using disposable QEMU block devices."""
import argparse
import hashlib
import struct
import subprocess
import sys
import tempfile
from pathlib import Path

import esptool

HERE = Path(__file__).resolve().parent
OUT = HERE.parents[2] / "build/s3/boot"
PRIMARY = 0x20000
RESCUE = 0x2A0000
APPS = 0x530000
SIZE = 8 * 1024 * 1024


def checked(folder, name):
    raw = (folder / f"{name}.bin").read_bytes()
    if not 96 <= len(raw) <= PRIMARY or len(raw) % 16:
        raise ValueError(f"{name}: invalid image size")
    image = esptool.bin_image.LoadFirmwareImage("esp32s3", raw)
    if (image.chip_id != 9 or not image.append_digest or image.data_length + 32 != len(raw)
            or image.stored_digest != image.calc_digest or image.checksum != image.calculate_checksum()):
        raise ValueError(f"{name}: invalid ESP32-S3 image")
    return raw


def fixtures(directory, apps=False):
    folder = OUT / "with-apps" if apps else OUT
    loader = checked(folder, "loader")
    primary = checked(folder, "primary")
    rescue = checked(folder, "rescue")
    for payload in (primary, rescue):
        digest = hashlib.sha256(payload).digest()
        pin = struct.pack("<9I", len(payload), *struct.unpack(">8I", digest))
        if pin not in loader:
            raise ValueError("Loader and test images are from different builds")
    # Change one byte of payload data in each failed slot. The loader, headers
    # and expected digests stay identical between the three boot cases.
    cases = [("disk", ()), ("fallback", (PRIMARY,)), ("rejected", (PRIMARY, RESCUE))]
    if apps:
        data = (OUT / "apps/apps.bin").read_bytes()
        qr = (OUT / "apps/qr.app").read_bytes()
        start = data.index(qr)
        if len(data) != SIZE - APPS or start % 65536 or len(qr) <= 16:
            raise ValueError("Unexpected apps partition or QR package layout")
        cases.append(("bad-app", ()))
    for name, bad in cases:
        with (directory / f"{name}.raw").open("xb") as disk:
            disk.write(b"\xff" * SIZE)
            for offset, raw in ((0, loader), (PRIMARY, primary), (RESCUE, rescue)):
                disk.seek(offset)
                disk.write(raw)
                if offset in bad:
                    disk.seek(offset + 32)
                    disk.write(bytes([raw[32] ^ 1]))
            if apps:
                disk.seek(APPS)
                disk.write(data)
                if name == "bad-app":
                    # Preserve the header and stored CRC. Flip one payload bit.
                    disk.seek(APPS + start + len(qr) - 1)
                    disk.write(bytes([qr[-1] ^ 1]))


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--apps", action="store_true")
    args = parser.parse_args()
    with tempfile.TemporaryDirectory(prefix="sumi-qemu-") as directory:
        fixtures(Path(directory), args.apps)
        subprocess.run([sys.executable, "-B", HERE / "emulator/run.py", directory, *sys.argv[1:]], check=True)


if __name__ == "__main__":
    main()
