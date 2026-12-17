#!/usr/bin/env python3
"""Makes a key pair for signing system updates.

    python tools/release/keys.py ~/keys/daily.pem

The private key goes to the path given, which must lie outside the repository, protected by a
passphrase. The public half is printed as a row of KEYS in components/system/src/update.c. Needs
the ESP-IDF environment, which has the Python package `cryptography`.
"""

import getpass
import os
import sys
from pathlib import Path

from cryptography.hazmat.primitives import serialization
from cryptography.hazmat.primitives.asymmetric import ec

ROOT = Path(__file__).resolve().parents[2]


def c_row(public):
    """The 65 bytes of the point as a row of C, wrapped at 100 columns."""
    point = public.public_bytes(serialization.Encoding.X962,
                                serialization.PublicFormat.UncompressedPoint)
    items = [f"0x{b:02x}," for b in point]
    lines, line = [], "    {"
    for item in items:
        if len(line) + len(item) + 1 > 99:
            lines.append(line.rstrip())
            line = "     "
        line += item + " "
    lines.append(line.rstrip().rstrip(",") + "},")
    return "\n".join(lines)


def main():
    if len(sys.argv) != 2:
        sys.exit(__doc__)
    path = Path(sys.argv[1]).expanduser().resolve()
    if path == ROOT or ROOT in path.parents:
        sys.exit("A private key never lies in the repository. Choose a path outside it.")
    if path.exists():
        sys.exit(f"{path} exists already, and is left alone.")
    passphrase = getpass.getpass("Passphrase for the new key: ")
    if len(passphrase) < 12:
        sys.exit("Use a passphrase of at least 12 characters.")
    if getpass.getpass("The same again: ") != passphrase:
        sys.exit("The two passphrases differ.")
    key = ec.generate_private_key(ec.SECP256R1())
    pem = key.private_bytes(serialization.Encoding.PEM, serialization.PrivateFormat.PKCS8,
                            serialization.BestAvailableEncryption(passphrase.encode()))
    path.parent.mkdir(parents=True, exist_ok=True)
    with os.fdopen(os.open(path, os.O_WRONLY | os.O_CREAT | os.O_EXCL, 0o600), "wb") as f:
        f.write(pem)
    print(f"The private key is in {path}. Keep a copy somewhere safe: without it, devices take no")
    print("update signed with another key. Put this row in place of a row of zeros of KEYS in")
    print("components/system/src/update.c, the first for daily use, the second for the spare:\n")
    print(c_row(key.public_key()))


if __name__ == "__main__":
    main()
