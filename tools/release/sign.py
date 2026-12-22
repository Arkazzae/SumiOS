#!/usr/bin/env python3
"""Signs a release for devices to install, and the lists that offer it.

    python tools/release/sign.py build/release --key ~/keys/daily.pem
    python tools/release/sign.py --offer build/release --key ~/keys/daily.pem
    python tools/release/sign.py --renew --key ~/keys/daily.pem

The first takes the files of pack.py and adds the update file sumios-<version>.s3u, then
system.json, which has the size and the SHA-256 of that signed file, then SHA256SUMS over all of
them. A file is signed once: another run would make other bytes.

--offer takes the published sumios-<version>.s3u, system.json and SHA256SUMS and writes the lists
in updates/ that devices read: s3-test.json always, s3-stable.json for a version without a suffix,
each with a .sig. Devices find the version once these are committed, so publish the release first.

A device believes a list only until it expires, 180 days after signing unless --days says
otherwise, so that nobody can serve it an old one for ever. --renew signs every list in updates/
again with a new time and changes nothing else.

Before anything is written, each signature is checked with the public key in the source, and the
device's own code (tools/release/check_release.c) has to install the files. Needs the Python
package `cryptography`, make and a C compiler. GitHub signs releases and renews the lists itself,
see docs/releasing.md.
"""

import argparse
import getpass
import hashlib
import io
import json
import os
import re
import subprocess
import sys
import tempfile
import time
import zipfile
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import pack  # noqa: E402
from native import HEADER, LIMIT, VERSION, describe  # noqa: E402
from pack import NOTE_MAX, NOTES, REPOSITORY, ROOT, SUMS, TEXT_MAX  # noqa: E402
from public_keys import SOURCE, source_keys  # noqa: E402

CHANNELS = ROOT / "updates"
FORMAT = 1
# The board a list names. A device with this system reads only the lists that start with s3-, and
# one with 0.1.0-alpha.6 or older only the others, whose images have another format.
BOARDS = {True: "cardputer-adv-s3", False: "cardputer-adv"}


def ours(name):
    return name.startswith("s3-")


def address(version):
    return f"https://github.com/{REPOSITORY}/releases/download/v{version}/sumios-{version}.s3u"


def described(file, version):
    """system.json: what a device needs to decide on this version and to check its file."""
    low, high = pack.api_range()
    return (json.dumps({
        "format": FORMAT, "version": version, "board": BOARDS[True], "api_min": low,
        "api_max": high, "size": len(file), "sha256": hashlib.sha256(file).hexdigest(),
        "url": address(version), "notes": pack.notes(pack.changes(version))},
        indent=2, ensure_ascii=False) + "\n").encode()


def expiring(text, days):
    """`text` with the time it expires set to `days` from now, in UTC seconds."""
    d = json.loads(text)
    d["expires"] = int(time.time()) + days * 86400
    return (json.dumps(d, indent=2, ensure_ascii=False) + "\n").encode()


def check(text, file=None, *, native=True, expires=True):
    """Reads a description as a device does, and checks it against the update file when there is
    one. Exits on a problem."""
    if len(text) > TEXT_MAX:
        sys.exit(f"The description has {len(text)} bytes, a device reads {TEXT_MAX}")
    d = json.loads(text)
    problems = []
    if d.get("format") != FORMAT:
        problems.append(f"the format is not {FORMAT}")
    if not re.fullmatch(VERSION, str(d.get("version"))):
        problems.append("the version is not one a device reads")
    if d.get("board") != BOARDS[native]:
        problems.append(f"the board is not {BOARDS[native]}")
    if not all(isinstance(d.get(k), int) and 0 <= d[k] <= 65535 for k in ("api_min", "api_max")):
        problems.append("api_min and api_max are not whole numbers")
    elif d["api_min"] > d["api_max"]:
        problems.append("api_min is over api_max")
    url = d.get("url", "")
    if not url.startswith("https://") or len(url) > 255 or re.search(r"[\x00-\x20\x7f]", url):
        problems.append("the address is not https:// without spaces, of at most 255 bytes")
    elif native and url != address(d.get("version")):
        problems.append("the address is not that of the version's update file")
    notes = d.get("notes", [])
    if len(notes) > NOTES or not all(
            isinstance(n, str) and 0 < len(n.encode()) <= NOTE_MAX and
            not re.search(r"[\x00-\x1f\x7f]", n) for n in notes):
        problems.append(f"notes are up to {NOTES} lines of 1 to {NOTE_MAX} bytes")
    until = d.get("expires", 0)
    if expires and (not isinstance(until, int) or not time.time() < until < 2**32):
        problems.append("the time it expires is not in the future, in UTC seconds")
    if not isinstance(d.get("size"), int) or not re.fullmatch(r"[0-9a-f]{64}", str(d.get("sha256"))):
        problems.append("the size or the SHA-256 is missing")
    elif native and not HEADER < d["size"] <= HEADER + LIMIT:
        problems.append("the size does not fit a slot")
    if file is not None:
        if d.get("size") != len(file) or d.get("sha256") != hashlib.sha256(file).hexdigest():
            problems.append("the size or the SHA-256 is not that of the update file")
        elif file[32:64].rstrip(b"\0").decode(errors="replace") != d.get("version"):
            problems.append("the update file holds another version")
    if problems:
        sys.exit("The description cannot be signed: " + "; ".join(problems))
    return d


def signature(key, number, text):
    """The format, the number of the key, then r and s of ECDSA P-256 over SHA-256 of `text`."""
    from cryptography.hazmat.primitives import hashes
    from cryptography.hazmat.primitives.asymmetric import ec
    from cryptography.hazmat.primitives.asymmetric.utils import decode_dss_signature
    r, s = decode_dss_signature(key.sign(text, ec.ECDSA(hashes.SHA256())))
    return bytes([FORMAT, number]) + r.to_bytes(32, "big") + s.to_bytes(32, "big")


def verify(point, text, sig):
    from cryptography.exceptions import InvalidSignature
    from cryptography.hazmat.primitives import hashes
    from cryptography.hazmat.primitives.asymmetric import ec
    from cryptography.hazmat.primitives.asymmetric.utils import encode_dss_signature
    public = ec.EllipticCurvePublicKey.from_encoded_point(ec.SECP256R1(), point)
    r, s = int.from_bytes(sig[2:34], "big"), int.from_bytes(sig[34:66], "big")
    try:
        public.verify(encode_dss_signature(r, s), text, ec.ECDSA(hashes.SHA256()))
        return True
    except InvalidSignature:
        return False


def signer(path):
    """The private key, its number in the source, and its public key. The passphrase comes from
    SUMIOS_KEY_PASSPHRASE when it is set, as on GitHub, or is asked for."""
    from cryptography.hazmat.primitives import serialization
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


def checker():
    """The device's own code as a program. It trusts only the keys in the source."""
    path = ROOT / "build/host/check_release"
    clean = {k: v for k, v in os.environ.items() if k != "SUMIOS_KEY_PASSPHRASE"}
    subprocess.run(["make", "-s", "-C", str(ROOT), "BUILD=build/host", "build/host/check_release"],
                   check=True, env=clean)
    return path


def device(program, *files):
    """Stops unless the device's own code takes these files."""
    run = subprocess.run([program, *files], capture_output=True, text=True)
    if run.returncode:
        sys.exit("The device's own code refuses the files: " + run.stderr.strip())


def the_file(folder, pattern):
    found = sorted(folder.glob(pattern))
    if len(found) != 1:
        sys.exit(f"{folder} should hold one {pattern}, it holds {len(found)}")
    return found[0]


def checked_sums(folder, names=None):
    """The files of SHA256SUMS by name, or only `names`, each with the hash it gives."""
    path = folder / SUMS
    if not path.is_file():
        sys.exit(f"{path} is missing")
    listed = {name: digest for digest, name in (line.split() for line in path.read_text().splitlines())}
    files = {}
    for name in listed if names is None else names:
        if name not in listed or Path(name).name != name:
            sys.exit(f"{SUMS} does not list {name}")
        files[name] = (folder / name).read_bytes() if (folder / name).is_file() else b""
        if hashlib.sha256(files[name]).hexdigest() != listed[name]:
            sys.exit(f"{name} is not the file that {SUMS} describes")
    return files


def system_image(files, version):
    """The system out of the files of pack.py, after the checks of the build once more."""
    import bundle
    import s3_factory
    from image import encode
    full, elf = files[f"sumios-{version}-full.bin"], files[f"sumios-{version}.elf"]
    with zipfile.ZipFile(io.BytesIO(files[f"sumios-{version}-install.pyz"])) as archive:
        if archive.read(bundle.FACTORY_IMAGE) != full:
            raise ValueError("The installer carries another image than the full one")
        manifest = json.loads(archive.read("manifest.json"))
    s3_factory.validate(full, manifest)
    if manifest["source_version"] != version:
        raise ValueError(f"The full image is {manifest['source_version']}")
    raw, apps = (full[r["offset"]:r["offset"] + r["bytes"]]
                 for r in (manifest["regions"][name] for name in ("system_a", "apps")))
    if encode(elf, cold=True) != raw:
        raise ValueError("The symbols are not from the system in the full image")
    bundle.verify_primary(elf, raw, s3_factory.packages(apps, raw, manifest))
    pack.said_version(raw, version)
    return raw


def sign_release(args):
    """Adds the .s3u, system.json and the final SHA256SUMS to the files of pack.py."""
    folder, version = args.folder, pack.current_version()
    if not pack.changes(version):
        sys.exit(f"CHANGELOG.md has no `## {version} (date)` with changes")
    update = f"sumios-{version}.s3u"
    if list(folder.glob("*.s3u")) or (folder / "system.json").exists():
        sys.exit(f"{folder} is signed already. Run pack.py again to start over.")
    files = checked_sums(folder)
    wanted = {f"sumios-{version}{end}" for end in ("-full.bin", "-install.pyz", ".elf", "-licences.txt")}
    if set(files) != wanted:
        sys.exit(f"{SUMS} does not list exactly the files of pack.py for {version}")
    try:
        raw = system_image(files, version)
    except (KeyError, ValueError, zipfile.BadZipFile) as error:
        sys.exit(f"The files of pack.py cannot be signed: {error}")
    program = checker()
    key, number, point = signer(args.key)
    head = describe(raw, version, number)
    # First the header inside the file, then the description of the finished file.
    files[update] = head + signed(key, number, point, head)[2:] + raw
    files["system.json"] = described(files[update], version)
    check(files["system.json"], files[update], expires=False)
    with tempfile.TemporaryDirectory() as work:
        (Path(work) / update).write_bytes(files[update])
        device(program, Path(work) / update)
    for name in (update, "system.json"):
        with (folder / name).open("xb") as out:
            out.write(files[name])
    (folder / SUMS).write_text(pack.sums(files))
    checked_sums(folder)
    print(files["system.json"].decode(), end="")
    print(f"\n{update}: signed with key {number}. Next: publish the files, then sign.py --offer.")


def write_lists(key, texts, program, update=None):
    """Signs the lists by path, has the device's code check them, then writes them."""
    done = {}
    for path, text in texts.items():
        done[path] = signed(*key, text)
        if not ours(path.name):
            continue
        with tempfile.TemporaryDirectory() as work:
            copy = Path(work) / path.name
            copy.write_bytes(text)
            copy.with_name(copy.name + ".sig").write_bytes(done[path])
            device(program, *([update] if update else []), copy)
    for path, sig in done.items():
        path.parent.mkdir(exist_ok=True)
        path.write_bytes(texts[path])
        path.with_name(path.name + ".sig").write_bytes(sig)
        until = time.strftime("%Y-%m-%d", time.gmtime(json.loads(texts[path])["expires"]))
        print(f"  {path}, with .sig, until {until}")
    print("Commit them for devices to see them.")


def offer(args):
    """Writes the lists that offer the published files."""
    update = the_file(args.folder, "sumios-*.s3u")
    files = checked_sums(args.folder, [update.name, "system.json"])
    text = expiring(files["system.json"], args.days)
    d = check(text, files[update.name])
    if update.name != f"sumios-{d['version']}.s3u":
        sys.exit(f"{update.name} is not the name of {d['version']}")
    print(text.decode(), end="")
    program = checker()
    names = ["s3-test.json"] + ([] if "-" in d["version"] else ["s3-stable.json"])
    write_lists(signer(args.key), {args.lists / name: text for name in names}, program, update)


def renew(args):
    """Signs every list in updates/ again with a new time, and nothing else changed."""
    lists = sorted(args.lists.glob("*.json"))
    if not lists:
        sys.exit(f"There is no list in {args.lists}.")
    texts = {}
    for path in lists:
        texts[path] = expiring(path.read_bytes(), args.days)
        d = check(texts[path], native=ours(path.name))
        print(f"{path.name}: {d['version']}")
    program = checker() if any(ours(path.name) for path in lists) else None
    write_lists(signer(args.key), texts, program)


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("folder", nargs="?", type=Path, help="the files of the release")
    parser.add_argument("--key", required=True, type=Path, help="the private key, from keys.py")
    parser.add_argument("--days", type=int, default=180, help="until the lists expire")
    parser.add_argument("--lists", type=Path, default=CHANNELS, help="where the lists are, updates/")
    parser.add_argument("--offer", action="store_true", help="offer the published files to devices")
    parser.add_argument("--renew", action="store_true", help="sign the lists in updates/ again")
    args = parser.parse_args(argv)
    if not 1 <= args.days <= 3650:
        sys.exit("--days is from 1 to 3650.")
    if args.renew == bool(args.folder) or args.renew and args.offer:
        sys.exit("Give the folder of a release, or --renew.")
    if args.folder and not args.folder.is_dir():
        sys.exit(f"{args.folder} is not a folder.")
    (renew if args.renew else offer if args.offer else sign_release)(args)


if __name__ == "__main__":
    main()
