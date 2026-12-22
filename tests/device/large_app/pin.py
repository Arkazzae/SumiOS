"""The size and digest of a package as C, for the one session that takes it.

    python pin.py large.app > large_pin.h
"""
import hashlib
from pathlib import Path
import sys

raw = Path(sys.argv[1]).read_bytes()
print("/* Made by tests/device/large_app/pin.py. */")
print(f"enum {{ LARGE_SIZE = {len(raw)} }};")
print("#define LARGE_SHA256 {" + ", ".join(f"{b:#04x}" for b in hashlib.sha256(raw).digest()) + "}")
