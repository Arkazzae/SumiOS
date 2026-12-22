"""The header of an update file, SUMIOS.S3U. tools/release/sign.py signs it.

targets/s3/update/ota.h has the same 256 bytes in C: this description, then the signature."""
import hashlib
from pathlib import Path
import re
import struct
import sys

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "targets/s3/boot"))
from disk import LAYOUT
from image import MAPPED_OFFSET, decode
from flash_layout import apps_identity

DESCRIPTION = struct.Struct("<16s16s32sIIII8I32s32s16x")
MAGIC = b"SumiOS S3 OTA 01"
BOARD = b"cardputer-adv"
HEADER = 256  # Bytes before the image: the description and 64 of the signature.
LIMIT = LAYOUT["system_b"].size - MAPPED_OFFSET  # Of an image, the same in both slots.
NUMBER = r"(?:0|[1-9][0-9]{0,4})"
VERSION = rf"{NUMBER}\.{NUMBER}\.{NUMBER}(?:-(?:alpha|beta|rc)\.{NUMBER})?"


def describe(raw, version, key, apps=None):
    """The preimage of the ECDSA signature. All integer fields are little endian."""
    if not re.fullmatch(VERSION, version) or len(version) >= 32:
        raise ValueError("Invalid native firmware version")
    image = decode(raw, cold=True)
    if not MAPPED_OFFSET < len(raw) <= LIMIT:
        raise ValueError("Expected a mapped A/B system image")
    if not 0 <= key < 8:
        raise ValueError("Invalid signing slot")
    pin = struct.unpack(">8I", hashlib.sha256(raw[:image.resident_size]).digest())
    return DESCRIPTION.pack(MAGIC, BOARD, version.encode(), key, 1, len(raw), image.resident_size,
                            *pin, hashlib.sha256(raw).digest(), apps or apps_identity())
