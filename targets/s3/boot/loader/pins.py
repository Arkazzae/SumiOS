"""Check the two inputs and bind their resident images and any mapped payload to this emulator build."""
import hashlib
import re
from pathlib import Path
import struct
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[2]))
from image import decode
from xtensa_elf import Elf


def pin(raw, path):
    try:
        image = decode(raw, cold=True)
    except ValueError as error:
        raise ValueError(f"{path}: {error}") from error
    return image.resident_size, hashlib.sha256(raw[:image.resident_size]).digest()


if __name__ == "__main__":
    primary, rescue = (pin(Path(p).read_bytes(), p) for p in sys.argv[1:3])
    if len(sys.argv) > 3:
        if sys.argv[3] != "--ota":
            raise ValueError("Unexpected loader mode")
        version = (Path(__file__).resolve().parents[4] / "version.txt").read_text().strip()
        if not re.fullmatch(r"[0-9]{1,5}(?:\.[0-9]{1,5}){2}(?:-(?:alpha|beta|rc)\.[0-9]{1,5})?", version):
            raise ValueError("Bad firmware version")
        path = Path(sys.argv[1])
        if path.stat().st_size > 0x260000:
            raise ValueError("Primary too large for A/B updates")
        catalog = Elf(path.with_suffix(".elf").read_bytes()).constant("images")
        identity = version.encode().ljust(32, b"\0") + hashlib.sha256(catalog).digest()
        print("static const uint8_t ota_identity[] = {" + ",".join(map(str, identity)) + "};")
    if primary == rescue:
        raise ValueError("Expected distinct primary and rescue images")
    for name, (size, digest) in (("primary", primary), ("rescue", rescue)):
        words = ", ".join(f"0x{v:08x}" for v in struct.unpack(">8I", digest))
        print(f"static const image_t {name}_image = {{{size}, {{{words}}}}};")
