#!/usr/bin/env python3
"""Makes the signed list of official app packages from sumios.json.

    python tools/release/apps_list.py --sequence 7
    python tools/release/apps_list.py --sequence 7 --key ~/keys/daily.pem
    python tools/release/apps_list.py --check build/apps/sumios-apps.list

The list names every package version in sumios.json by its kind, id, version, size and SHA-256,
one line each, sorted, under a header with a number that only grows. A device launches only the
packages a list it believes names, and never takes a list with a lower number. The format is in
docs/versioning.md. The same sumios.json and number always give the same bytes.

With --key it also writes the signature, <list>.sig, as sign.py signs the update lists, and checks
it with the public key in the source before it writes anything. The passphrase comes from
SUMIOS_KEY_PASSPHRASE when it is set, or is asked for. Signing needs the Python package
`cryptography`; making and checking the list needs Python alone. --check confirms that a list
holds exactly the packages of sumios.json, whatever its number.
"""

import argparse
import getpass
import hashlib
import json
import os
import re
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from public_keys import SOURCE, source_keys  # noqa: E402

ROOT = Path(__file__).resolve().parents[2]
INDEX = ROOT / "sumios.json"
OUT = ROOT / "build/apps/sumios-apps.list"
TAG = "sumios-apps"
FORMAT = 1
SIGNATURE = 1  # The format byte of the signature, as in the update lists.
MAX = 7680  # Bytes of a list. A device keeps it in a copy of two flash sectors.
KINDS = ("app", "portal")  # portal: an app's Portal extension, its "portal" in sumios.json.
FIELDS = {"id": r"[a-z0-9-]{1,15}", "version": r"[0-9A-Za-z.-]{1,15}",
          "size": r"[1-9][0-9]{0,9}", "sha256": r"[0-9a-f]{64}"}
HEADER = re.compile(rf"{TAG} {FORMAT} ({FIELDS['size']})\n")
LINE = re.compile(rf"({'|'.join(KINDS)}) ({FIELDS['id']}) ({FIELDS['version']}) "
                  rf"({FIELDS['size']}) ({FIELDS['sha256']})\n")


def number(text):
    value = int(text)
    if not 1 <= value <= 0xffffffff:
        raise ValueError(f"{text} is not from 1 to 4294967295")
    return value


def checked(entries):
    """The entries sorted, each one valid, with no kind, id and version twice and no SHA-256
    twice. A space sorts below every byte of a field, so this is also the order of the lines."""
    entries = sorted(entries, key=lambda e: e[:3])
    for kind, ident, version, size, sha in entries:
        line = f"{kind} {ident} {version} {size} {sha}\n"
        if not LINE.fullmatch(line):
            raise ValueError(f"not a valid entry: {line!r}")
        number(str(size))
    keys = [e[:3] for e in entries]
    if len(set(keys)) != len(keys):
        raise ValueError("a package version is named twice")
    if len({e[4] for e in entries}) != len(entries):
        raise ValueError("two entries have the same SHA-256")
    return entries


def from_index(path=INDEX, root=ROOT):
    """Every package version in sumios.json. A package file that is there must match."""
    index = json.loads(Path(path).read_text())
    if index.get("format") != 1:
        raise ValueError(f"{path} is not of format 1")
    entries = []
    for app in index["apps"]:
        for v in app["versions"]:
            entry = ("app", app["id"], v["version"], v["size"], v["sha256"])
            package = root / v["file"] if v.get("file") else None
            if package and package.is_file():
                data = package.read_bytes()
                if len(data) != v["size"] or hashlib.sha256(data).hexdigest() != v["sha256"]:
                    raise ValueError(f"{v['file']} is not the package sumios.json describes")
            entries.append(entry)
            window = v.get("portal")
            if window:
                extension = root / window["file"]
                if extension.is_file():
                    data = extension.read_bytes()
                    if (len(data) != window["size"] or
                            hashlib.sha256(data).hexdigest() != window["sha256"]):
                        raise ValueError(f"{window['file']} is not the extension sumios.json "
                                         "describes")
                entries.append(("portal", app["id"], v["version"], window["size"],
                                window["sha256"]))
    return checked(entries)


def render(entries, sequence):
    number(str(sequence))
    text = f"{TAG} {FORMAT} {sequence}\n" + "".join(
        f"{kind} {ident} {version} {size} {sha}\n" for kind, ident, version, size, sha in
        checked(entries))
    data = text.encode("ascii")
    if len(data) > MAX:
        raise ValueError(f"the list has {len(data)} bytes, a device keeps {MAX}")
    return data


def parse(data):
    """The number and entries of a list, read as a device reads it. Raises ValueError."""
    if len(data) > MAX:
        raise ValueError(f"the list has {len(data)} bytes, a device keeps {MAX}")
    try:
        text = data.decode("ascii")
    except UnicodeDecodeError:
        raise ValueError("the list is not ASCII") from None
    lines = text.splitlines(keepends=True)
    header = HEADER.fullmatch(lines[0]) if lines else None
    if not header:
        raise ValueError(f"the list does not start with {TAG} {FORMAT} and a number")
    entries = []
    for line in lines[1:]:
        match = LINE.fullmatch(line)
        if not match:
            raise ValueError(f"not a valid entry: {line!r}")
        kind, ident, version, size, sha = match.groups()
        entries.append((kind, ident, version, number(size), sha))
    if checked(entries) != entries:
        raise ValueError("the entries are not sorted")
    return number(header[1]), entries


def signer(path, keys):
    """The private key and its number among `keys`."""
    from cryptography.hazmat.primitives import serialization
    pem = Path(path).expanduser().read_bytes()
    try:
        key = serialization.load_pem_private_key(pem, None)
    except TypeError:
        passphrase = os.environ.get("SUMIOS_KEY_PASSPHRASE")
        if passphrase is None:
            passphrase = getpass.getpass("Passphrase of the key: ")
        key = serialization.load_pem_private_key(pem, passphrase.encode())
    point = key.public_key().public_bytes(serialization.Encoding.X962,
                                          serialization.PublicFormat.UncompressedPoint)
    if point not in keys:
        raise ValueError(f"this key is not in {SOURCE.relative_to(ROOT)}, so devices would "
                         "refuse it")
    return key, keys.index(point)


def sign(key, slot, data):
    """The format, the number of the key, then r and s of ECDSA P-256 over SHA-256 of `data`."""
    from cryptography.hazmat.primitives import hashes
    from cryptography.hazmat.primitives.asymmetric import ec
    from cryptography.hazmat.primitives.asymmetric.utils import decode_dss_signature
    r, s = decode_dss_signature(key.sign(data, ec.ECDSA(hashes.SHA256())))
    return bytes([SIGNATURE, slot]) + r.to_bytes(32, "big") + s.to_bytes(32, "big")


def verify(keys, data, sig):
    """Whether `sig` is a signature of `data` by one of `keys`, as a device checks it."""
    from cryptography.exceptions import InvalidSignature
    from cryptography.hazmat.primitives import hashes
    from cryptography.hazmat.primitives.asymmetric import ec
    from cryptography.hazmat.primitives.asymmetric.utils import encode_dss_signature
    if len(sig) != 66 or sig[0] != SIGNATURE or sig[1] >= len(keys) or not keys[sig[1]]:
        return False
    public = ec.EllipticCurvePublicKey.from_encoded_point(ec.SECP256R1(), keys[sig[1]])
    r, s = int.from_bytes(sig[2:34], "big"), int.from_bytes(sig[34:66], "big")
    try:
        public.verify(encode_dss_signature(r, s), data, ec.ECDSA(hashes.SHA256()))
        return True
    except InvalidSignature:
        return False


def write(out, data, key=None, keys=None):
    """Writes the list, and its signature with a key. Refuses to go back to a lower number,
    or to give the same number to other bytes."""
    out = Path(out)
    sequence, _ = parse(data)
    if out.exists():
        try:
            previous, _ = parse(out.read_bytes())
        except ValueError:
            previous = None
        if previous is not None and (previous > sequence or
                                     (previous == sequence and out.read_bytes() != data)):
            raise ValueError(f"{out} has number {previous}; use a higher one than that")
    sig_path = out.with_name(out.name + ".sig")
    sig = None
    if key is not None:
        keys = source_keys() if keys is None else keys
        private, slot = signer(key, keys)
        sig = sign(private, slot, data)
        if not verify(keys, data, sig):
            raise ValueError("the signature does not check out with the key in the source")
    out.parent.mkdir(parents=True, exist_ok=True)
    out.write_bytes(data)
    if sig is not None:
        sig_path.write_bytes(sig)
        return [out, sig_path]
    if sig_path.exists():
        sig_path.unlink()  # It signed other bytes or another number.
    return [out]


def check(path, index=INDEX, root=ROOT):
    """Problems of the list at `path` against sumios.json, none when it matches."""
    try:
        _, entries = parse(Path(path).read_bytes())
    except (OSError, ValueError) as error:
        return [str(error)]
    wanted = from_index(index, root)
    missing = [e for e in wanted if e not in entries]
    extra = [e for e in entries if e not in wanted]
    return ([f"missing: {' '.join(map(str, e))}" for e in missing] +
            [f"not in sumios.json: {' '.join(map(str, e))}" for e in extra])


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--index", type=Path, default=INDEX, help="the store index")
    parser.add_argument("--sequence", type=int, help="the number of the new list")
    parser.add_argument("--out", type=Path, default=OUT, help="where the list goes")
    parser.add_argument("--key", type=Path, help="the private key, from keys.py")
    parser.add_argument("--check", type=Path, metavar="LIST", help="compare a list with the index")
    args = parser.parse_args(argv)
    root = args.index.resolve().parent
    try:
        if args.check:
            problems = check(args.check, args.index, root)
            for problem in problems:
                print(f"{args.check}: {problem}", file=sys.stderr)
            if problems:
                return 1
            print(f"{args.check} names the {len(from_index(args.index, root))} packages of "
                  f"{args.index.name}.")
            return 0
        if args.sequence is None:
            parser.error("give --sequence, or --check")
        data = render(from_index(args.index, root), args.sequence)
        for path in write(args.out, data, args.key):
            print(path)
    except ValueError as error:
        print(f"apps_list.py: {error}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
