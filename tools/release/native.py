"""Sign the interactive native firmware for an existing native A/B loader."""
import argparse
import hashlib
from pathlib import Path
import re
import struct
import sys

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "targets/s3/boot"))
from disk import LAYOUT, programs
from image import MAPPED_OFFSET, decode
from xtensa_elf import Elf

DESCRIPTION = struct.Struct("<16s16s32sIIII8I32s32s16x")
MAGIC = b"SumiOS S3 OTA 01"
BOARD = b"cardputer-adv"
NUMBER = r"(?:0|[1-9][0-9]{0,4})"
VERSION = rf"{NUMBER}\.{NUMBER}\.{NUMBER}(?:-(?:alpha|beta|rc)\.{NUMBER})?"


def describe(raw, catalog, version, key):
    """The preimage of the ECDSA signature. All integer fields are little endian."""
    if not re.fullmatch(VERSION, version) or len(version) >= 32:
        raise ValueError("Invalid native firmware version")
    image = decode(raw, cold=True)
    if not MAPPED_OFFSET < len(raw) <= LAYOUT["system_b"].size - MAPPED_OFFSET:
        raise ValueError("Expected a mapped A/B system image")
    if len(catalog) != 32 or not 0 <= key < 8:
        raise ValueError("Invalid package digest or signing slot")
    pin = struct.unpack(">8I", hashlib.sha256(raw[:image.resident_size]).digest())
    return DESCRIPTION.pack(MAGIC, BOARD, version.encode(), key, 1, len(raw), image.resident_size,
                            *pin, hashlib.sha256(raw).digest(), catalog)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--key", type=Path, required=True)
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    from bundle import BOARD as folder, catalog, verify_primary, verify_loader
    import sign

    loader, images = programs(folder)
    raw = images["system_a"]
    elf = (folder / "primary.elf").read_bytes()
    verify_primary(elf, raw, catalog())
    pins = hashlib.sha256(Elf(elf).constant("images")).digest()
    version = (ROOT / "version.txt").read_text().strip()
    verify_loader((folder / "loader.elf").read_bytes(), loader, pins, version)
    key, slot, public = sign.signer(args.key)
    description = describe(raw, pins, version, slot)
    signature = sign.signed(key, slot, public, description)[2:]
    with args.output.open("xb") as file:
        file.write(description + signature + raw)
    print(f"Native {version}, key {slot}, {len(raw)} image bytes")


if __name__ == "__main__":
    main()
