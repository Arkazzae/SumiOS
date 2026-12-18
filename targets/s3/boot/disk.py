"""Run cold-boot tests using disposable, sparse QEMU block devices."""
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
SIZE = 8 * 1024 * 1024


def checked(name):
    raw = (OUT / f"{name}.bin").read_bytes()
    if not 96 <= len(raw) <= PRIMARY or len(raw) % 16:
        raise ValueError(f"{name}: invalid image size")
    image = esptool.bin_image.LoadFirmwareImage("esp32s3", raw)
    if (image.chip_id != 9 or not image.append_digest or image.data_length + 32 != len(raw)
            or image.stored_digest != image.calc_digest or image.checksum != image.calculate_checksum()):
        raise ValueError(f"{name}: invalid ESP32-S3 image")
    return raw


def fixtures(directory):
    loader = checked("loader")
    primary = checked("primary")
    rescue = checked("rescue")
    for payload in (primary, rescue):
        digest = hashlib.sha256(payload).digest()
        pin = struct.pack("<9I", len(payload), *struct.unpack(">8I", digest))
        if pin not in loader:
            raise ValueError("Loader and test images are from different builds")
    # Change one byte of payload data in each failed slot. The loader, headers
    # and expected digests stay identical between the three boot cases.
    for name, bad in (("disk", ()), ("fallback", (PRIMARY,)), ("rejected", (PRIMARY, RESCUE))):
        with (directory / f"{name}.raw").open("xb") as disk:
            disk.truncate(SIZE)
            for offset, raw in ((0, loader), (PRIMARY, primary), (RESCUE, rescue)):
                disk.seek(offset)
                disk.write(raw)
                if offset in bad:
                    disk.seek(offset + 32)
                    disk.write(bytes([raw[32] ^ 1]))


def main():
    with tempfile.TemporaryDirectory(prefix="sumi-qemu-") as directory:
        fixtures(Path(directory))
        subprocess.run([sys.executable, "-B", HERE / "emulator/run.py", directory], check=True)


if __name__ == "__main__":
    main()
