#!/usr/bin/env python3
"""Signs a release for devices to install.

    python tools/release/sign.py build/release --key ~/keys/daily.pem
    python tools/release/sign.py --renew --key ~/keys/daily.pem

Takes system.json and the image it describes, from a folder or as two files, checks that they
agree, adds the time the list expires, shows it and asks for the passphrase. Then it writes the
update file sumios-<version>.update for the microSD card, and the lists in updates/ that devices
read: test.json always, stable.json for a version without a suffix, each with a .sig. A device
believes a list only until it expires, 180 days after signing unless --days says otherwise, so
that nobody can serve it an old one for ever. --renew signs the lists in updates/ again with a new
time and changes nothing else. It checks each signature with the public key in the source before
it writes anything. Needs the Python package `cryptography`, which the ESP-IDF environment has.
GitHub signs releases and renews the lists itself, see docs/releasing.md.
"""

import argparse
import getpass
import hashlib
import json
import os
import re
import struct
import sys
import time
from pathlib import Path

from cryptography.exceptions import InvalidSignature
from cryptography.hazmat.primitives import hashes, serialization
from cryptography.hazmat.primitives.asymmetric import ec
from cryptography.hazmat.primitives.asymmetric.utils import (decode_dss_signature,
                                                             encode_dss_signature)

sys.path.insert(0, str(Path(__file__).resolve().parent))
from pack import BOARD, NOTE_MAX, NOTES, ROOT, TEXT_MAX  # noqa: E402

SOURCE = ROOT / "components" / "system" / "src" / "update.c"
CHANNELS = ROOT / "updates"
FORMAT = 1
MAGIC = b"SUMIOSUP"
VERSION = r"\d{1,5}\.\d{1,5}\.\d{1,5}(-(alpha|beta|rc)\.\d{1,5})?"


def source_keys():
    """The public keys in the source by their number, None where there is none yet."""
    table = re.search(r"KEYS\[\]\[65\] = \{(.*?)^(#|\};)", SOURCE.read_text(), re.S | re.M)
    rows = re.findall(r"\{([^{}]*)\}", re.sub(r"/\*.*?\*/", "", table[1], flags=re.S))
    keys = []
    for row in rows:
        point = bytes(int(x, 0) for x in row.replace(",", " ").split())
        keys.append(point if len(point) == 65 and point[0] == 4 else None)
    return keys


def expiring(text, days):
    """`text` with the time it expires set to `days` from now, in UTC seconds."""
    d = json.loads(text)
    d["expires"] = int(time.time()) + days * 86400
    return (json.dumps(d, indent=2, ensure_ascii=False) + "\n").encode()


def check(text, image=None):
    """Reads system.json as a device does, and checks it against the image when there is one.
    Exits on a problem."""
    if len(text) > TEXT_MAX:
        sys.exit(f"system.json has {len(text)} bytes, a device reads {TEXT_MAX}")
    d = json.loads(text)
    problems = []
    if d.get("format") != FORMAT:
        problems.append(f"the format is not {FORMAT}")
    if not re.fullmatch(VERSION, str(d.get("version"))):
        problems.append("the version is not one a device reads")
    if d.get("board") != BOARD:
        problems.append(f"the board is not {BOARD}")
    if not all(isinstance(d.get(k), int) and 0 <= d[k] <= 65535 for k in ("api_min", "api_max")):
        problems.append("api_min and api_max are not whole numbers")
    url = d.get("url", "")
    if not url.startswith("https://") or len(url) > 255 or re.search(r"[\x00-\x20\x7f]", url):
        problems.append("the address is not https:// without spaces, of at most 255 bytes")
    notes = d.get("notes", [])
    if len(notes) > NOTES or not all(
            isinstance(n, str) and 0 < len(n.encode()) <= NOTE_MAX and
            not re.search(r"[\x00-\x1f\x7f]", n) for n in notes):
        problems.append(f"notes are up to {NOTES} lines of 1 to {NOTE_MAX} bytes")
    expires = d.get("expires", 0)
    if not isinstance(expires, int) or not time.time() < expires < 2**32:
        problems.append("the time it expires is not in the future, in UTC seconds")
    if image is None:
        if not isinstance(d.get("size"), int) or not re.fullmatch(r"[0-9a-f]{64}",
                                                                  str(d.get("sha256"))):
            problems.append("the size or the SHA-256 is missing")
    elif d.get("size") != len(image) or d.get("sha256") != hashlib.sha256(image).hexdigest():
        problems.append("the size or the SHA-256 is not that of the image")
    elif image[0x30:0x50].split(b"\0")[0].decode(errors="replace") != d.get("version"):
        problems.append("the image holds another version")
    if problems:
        sys.exit("system.json cannot be signed: " + "; ".join(problems))
    return d


def signature(key, number, text):
    """The format, the number of the key, then r and s of ECDSA P-256 over SHA-256 of `text`."""
    r, s = decode_dss_signature(key.sign(text, ec.ECDSA(hashes.SHA256())))
    return bytes([FORMAT, number]) + r.to_bytes(32, "big") + s.to_bytes(32, "big")


def verify(point, text, sig):
    public = ec.EllipticCurvePublicKey.from_encoded_point(ec.SECP256R1(), point)
    r, s = int.from_bytes(sig[2:34], "big"), int.from_bytes(sig[34:66], "big")
    try:
        public.verify(encode_dss_signature(r, s), text, ec.ECDSA(hashes.SHA256()))
        return True
    except InvalidSignature:
        return False


def update_file(text, sig, image):
    """What goes on the card: the header, system.json, its signature and the image."""
    return MAGIC + bytes([FORMAT, 0, 0, 0]) + struct.pack("<III", len(text), len(sig),
                                                          len(image)) + text + sig + image


def find(paths):
    """system.json and the image, from a folder or two files."""
    if len(paths) == 1 and paths[0].is_dir():
        folder = paths[0]
        paths = [folder / "system.json"] + [
            p for p in folder.glob("sumios-*.bin") if not p.name.endswith("-full.bin")]
    descriptions = [p for p in paths if p.name.endswith(".json")]
    images = [p for p in paths if p.suffix == ".bin"]
    if len(descriptions) != 1 or len(images) != 1 or not all(p.is_file() for p in paths):
        sys.exit("Give a folder with system.json and one image, or those two files.")
    return descriptions[0], images[0]


def signer(path):
    """The private key, its number in the source, and its public key. The passphrase comes from
    SUMIOS_KEY_PASSPHRASE when it is set, as on GitHub, or is asked for."""
    passphrase = os.environ.get("SUMIOS_KEY_PASSPHRASE")
    passphrase = (passphrase if passphrase is not None else
                  getpass.getpass("Passphrase of the key: ")).encode()
    key = serialization.load_pem_private_key(path.expanduser().read_bytes(), passphrase)
    point = key.public_key().public_bytes(serialization.Encoding.X962,
                                          serialization.PublicFormat.UncompressedPoint)
    keys = source_keys()
    if point not in keys:
        sys.exit(f"This key is not in {SOURCE.relative_to(ROOT)}, so devices would refuse it.")
    return key, keys.index(point), point


def signed(key, number, point, text):
    sig = signature(key, number, text)
    if not verify(point, text, sig):
        sys.exit("The signature does not check out with the key in the source.")
    return sig


def renew(args):
    """Signs every list in updates/ again with a new time, and nothing else changed."""
    lists = sorted(CHANNELS.glob("*.json"))
    if not lists:
        sys.exit(f"There is no list in {CHANNELS.relative_to(ROOT)}.")
    texts = {}
    for path in lists:
        texts[path] = expiring(path.read_bytes(), args.days)
        d = check(texts[path])
        until = time.strftime("%Y-%m-%d", time.gmtime(d["expires"]))
        print(f"{path.name}: {d['version']}, expires {until}")
    key, number, point = signer(args.key)
    for path, text in texts.items():
        sig = signed(key, number, point, text)
        path.write_bytes(text)
        path.with_name(path.name + ".sig").write_bytes(sig)
        print(f"  {path}\n  {path}.sig")
    print("Commit updates/ for devices to see them.")


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("paths", nargs="*", type=Path)
    parser.add_argument("--key", required=True, type=Path, help="the private key, from keys.py")
    parser.add_argument("--days", type=int, default=180, help="until the lists expire")
    parser.add_argument("--renew", action="store_true", help="sign the lists in updates/ again")
    args = parser.parse_args()
    if not 1 <= args.days <= 3650:
        sys.exit("--days is from 1 to 3650.")
    if args.renew:
        return renew(args)

    described, image_path = find(args.paths)
    image = image_path.read_bytes()
    text = expiring(described.read_bytes(), args.days)
    d = check(text, image)
    print(text.decode(), end="")
    print(f"\n{image_path.name}: {len(image)} bytes, as described.\n")

    key, number, point = signer(args.key)
    sig = signed(key, number, point, text)
    written = [image_path.with_name(f"sumios-{d['version']}.update")]
    written[0].write_bytes(update_file(text, sig, image))
    CHANNELS.mkdir(exist_ok=True)
    for channel in ["test"] + ([] if "-" in d["version"] else ["stable"]):
        for suffix, data in ((".json", text), (".json.sig", sig)):
            path = CHANNELS / f"{channel}{suffix}"
            path.write_bytes(data)
            written.append(path)
    print("Signed with key", number, "and written:")
    print("\n".join(f"  {p}" for p in written))
    print("Add the first to the release. Devices find it once updates/ is committed.")


if __name__ == "__main__":
    main()
