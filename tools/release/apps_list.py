#!/usr/bin/env python3
"""Makes the signed list of official app packages from sumios.json.

    python tools/release/apps_list.py --sequence 7
    python tools/release/apps_list.py --sequence 7 --key ~/keys/daily.pem
    python tools/release/apps_list.py --check build/apps/sumios-apps.list
    python tools/release/apps_list.py --update updates/sumios-apps.list --key ~/keys/daily.pem
    python tools/release/apps_list.py --update updates/sumios-apps.list --since v0.1.0-alpha.7
    python tools/release/apps_list.py --published

The list names every package version in sumios.json for interface 4 or higher, and superseded ones
that devices may still have, by its kind, id, version, size and SHA-256, one line each, sorted, under a header with a number that only grows. A device launches only the
packages a list it believes names, and never takes a list with a lower number. The format is in
docs/versioning.md. The same input and number always give the same bytes.

With --key it also writes the signature, <list>.sig, as sign.py signs the update lists, and checks
it with the public key in the source before it writes anything. The passphrase comes from
SUMIOS_KEY_PASSPHRASE when it is set, or is asked for. Signing needs the Python package
`cryptography`; making and checking the list needs Python alone. A list is signed only if every
file it names is in store/. --check confirms that a list holds the packages of sumios.json, whatever
its number, and besides them only what may be superseded.

--sequence makes a list of sumios.json alone, for tests. It does not sign the one in updates/.

--update brings a signed list up to sumios.json, as the Apps list workflow does. The number is the
one before plus 1, or 1 for the first list. If the lines stay the same, it writes nothing. It
refuses to replace a list that does not parse or whose signature is wrong. From that list it keeps
the newest two versions of each app that sumios.json has no more. The first list takes them from
sumios.json at the tag that --since names. updates/withdrawn.txt names the versions to leave out.
Without --key it writes nothing: it exits with 3 if there is something to sign and with 0 if not.

--published checks the list in updates/, with its signature, against every list committed there
before: a number never goes down or names two lists. It also reads updates/withdrawn.txt. It does not compare the list with
sumios.json, because only `main` signs. It needs `cryptography` and the whole git history.
"""

import argparse
import functools
import getpass
import hashlib
import json
import os
import re
import subprocess
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from public_keys import SOURCE, source_keys  # noqa: E402

ROOT = Path(__file__).resolve().parents[2]
INDEX = ROOT / "sumios.json"
OUT = ROOT / "build/apps/sumios-apps.list"
PUBLISHED = "updates/sumios-apps.list"  # In the repository, where devices read it.
PREVIOUS = "updates/previous/sumios-apps.list"  # Signed public snapshot for offline upgrades.
WITHDRAWN = "updates/withdrawn.txt"  # Lines `<id> <version>`. It need not be there.
TAG = "sumios-apps"
FORMAT = 1
SIGNATURE = 1  # The format byte of the signature, as in the update lists.
MAX = 7680  # Bytes of a list. A device keeps it in a copy of two flash sectors.
KINDS = ("app", "portal")  # portal: an app's Portal extension, its "portal" in sumios.json.
API_MIN = 4  # No system that reads the list runs an app for an older interface.
SUPERSEDED = 2  # Versions of an app that stay after sumios.json has newer ones.
SIGN = 3  # What --update without a key exits with when the list needs a signature.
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


def compare(a, b):
    """As catalog_compare in components/system/src/catalog.c, which a device orders versions by."""
    def number(text):
        digits = re.match(r"[0-9]*", text)[0]
        return int(digits or 0), text[len(digits):]
    core = tuple("0123456789.")
    while a.startswith(core) or b.startswith(core):
        (x, a), (y, b) = number(a), number(b)
        if x != y:
            return -1 if x < y else 1
        a, b = a[a.startswith("."):], b[b.startswith("."):]
    if not a or not b:  # A version with a suffix comes before the same one without.
        return (not a) - (not b)
    while a and b:
        if a[0] in "0123456789" and b[0] in "0123456789":
            (x, a), (y, b) = number(a), number(b)
        else:
            x, y, a, b = a[0], b[0], a[1:], b[1:]
        if x != y:
            return -1 if x < y else 1
    return bool(a) - bool(b)


def confirm(data, file, size, sha, whole):
    """Stops if a file of sumios.json is another one, or with `whole` if it is not in store/.
    `data` is what it holds, None if it is not there."""
    if whole and not (file and re.fullmatch(r"store(/[A-Za-z0-9-][A-Za-z0-9.-]*)+", file)):
        raise ValueError(f"{file} is not in store/")
    if data is not None:
        if len(data) != size or hashlib.sha256(data).hexdigest() != sha:
            raise ValueError(f"{file} is not the file sumios.json describes")
    elif whole:
        raise ValueError(f"{file} is missing")


def packages(index, read, whole, trusted=()):
    """The entries of a parsed sumios.json. `read` gives the bytes of a file or None. The files of
    the (id, version) in `trusted` are not read."""
    if index.get("format") != 1:
        raise ValueError("sumios.json is not of format 1")
    entries = []
    for app in index["apps"]:
        for v in app["versions"]:
            if v["api"] < API_MIN:
                continue
            for kind, of in (("app", v), ("portal", v.get("portal"))):
                if not of:
                    continue
                file, size, sha = of.get("file"), of["size"], of["sha256"]
                if (app["id"], v["version"]) not in trusted:
                    confirm(read(file) if file else None, file, size, sha, whole)
                entries.append((kind, app["id"], v["version"], size, sha))
    return checked(entries)


def from_index(path=INDEX, root=ROOT, whole=False):
    """Every package version in sumios.json that the list names. A package file that is there must
    match. With `whole`, as for signing, every file must be there."""
    def read(file):
        return (root / file).read_bytes() if (root / file).is_file() else None
    return packages(json.loads(Path(path).read_text()), read, whole)


def at_tag(root, tag, trusted):
    """The entries of sumios.json at a tag, with the files in store/ there."""
    def read(file):
        try:
            return git(root, "cat-file", "blob", f"refs/tags/{tag}:{file}")
        except ValueError:
            return None
    index = read("sumios.json")
    if index is None:
        raise ValueError(f"there is no sumios.json at the tag {tag!r}")
    return packages(json.loads(index), read, True, trusted)


def by_version(entries):
    """The entries of each (id, version): an app and its window go together."""
    found = {}
    for entry in entries:
        found.setdefault(entry[1:3], []).append(entry)
    return found


def lineup(wanted, before, withdrawn=()):
    """The entries of the next list: those `wanted` for sumios.json, and of those `before` the
    newest superseded versions of each app. It gives the same again from its own result."""
    now, old, kept = by_version(wanted), by_version(before), {}
    for name, entries in old.items():
        if name not in now:
            if name not in withdrawn:
                kept.setdefault(name[0], []).append(name)
        elif entries != now[name]:
            raise ValueError(f"{' '.join(name)} is not the one that was published, and a "
                             "published version never changes")
    for names in kept.values():
        names.sort(key=functools.cmp_to_key(lambda x, y: compare(y[1], x[1])))
        del names[SUPERSEDED:]

    def entries():
        return checked(wanted + [e for names in kept.values() for n in names for e in old[n]])

    # The size counts with the longest number, so that a number with one more digit drops nothing.
    # The second ones of all apps go before the first one of any, by id, until the list fits.
    for rank in reversed(range(SUPERSEDED)):
        for ident in sorted(kept):
            if len(text_of(entries(), 0xffffffff)) <= MAX:
                return entries()
            del kept[ident][rank:]
    return entries()


def text_of(entries, sequence):
    return f"{TAG} {FORMAT} {sequence}\n" + "".join(" ".join(map(str, e)) + "\n" for e in entries)


def render(entries, sequence):
    number(str(sequence))
    data = text_of(checked(entries), sequence).encode("ascii")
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
    sig_path = signature_of(out)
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


def signature_of(path):
    return path.with_name(path.name + ".sig")


def current(path, keys):
    """The number and entries of the signed list at `path`, or 0 and None if there is none yet.
    Raises ValueError unless both files are there and right."""
    sig = signature_of(path)
    if not path.exists() and not sig.exists():
        return 0, None
    if not path.is_file() or not sig.is_file():
        raise ValueError(f"{path} and its .sig are not both there")
    data = path.read_bytes()
    sequence, entries = parse(data)
    if not verify(keys, data, sig.read_bytes()):
        raise ValueError(f"the signature of {path} is not by a key in the source")
    return sequence, entries


def named(index):
    """Every (id, version) in the sumios.json at `index`, for older interfaces too."""
    return {(app["id"], v["version"]) for app in json.loads(Path(index).read_text())["apps"]
            for v in app["versions"]}


def withdrawals(index, root):
    """The (id, version) that updates/withdrawn.txt names, none without it."""
    path, found = root / WITHDRAWN, set()
    for line in path.read_text().splitlines() if path.exists() else []:
        words = line.partition("#")[0].split()
        if not words:
            continue
        if len(words) != 2 or not all(re.fullmatch(FIELDS[field], word)
                                      for field, word in zip(("id", "version"), words)):
            raise ValueError(f"{WITHDRAWN}: not an id and a version: {line!r}")
        found.add(tuple(words))
    both = found & named(index)
    if both:
        raise ValueError(f"{WITHDRAWN}: still in sumios.json: " +
                         ", ".join(sorted(map(" ".join, both))))
    return found


def withdrawn(index, root, before=()):
    """The same, after checking that a list named each one: `before` or one committed earlier."""
    found = withdrawals(index, root)
    unknown = found - set(by_version(before))
    if unknown:  # A withdrawn version is not in the list before for long.
        whole_history(root)
        for old in committed(root):
            try:
                unknown -= set(by_version(parse(old)[1]))
            except ValueError:
                continue
    if unknown:
        raise ValueError(f"{WITHDRAWN}: no list ever named " +
                         ", ".join(sorted(map(" ".join, unknown))))
    return found


def planned(path, index=INDEX, root=ROOT, keys=None, since=None):
    """The next list that belongs at `path`, or None if the one there is right."""
    sequence, before = current(path, source_keys() if keys is None else keys)
    wanted = from_index(index, root, whole=True)
    gone = withdrawn(index, root, before or ())
    if before is None:
        if not since:
            raise ValueError("the first list needs --since, the tag of the newest release: devices "
                             "have the versions of that sumios.json")
        whole_history(root)
        if committed(root):
            raise ValueError(f"{PUBLISHED} was removed, so this would start at 1 again")
        entries = lineup(wanted, at_tag(root, since, by_version(wanted)))
        old = sorted(set(by_version(entries)) - set(by_version(wanted)))
        print(f"The first list. Superseded versions from {since}: " +
              (", ".join(map(" ".join, old)) or "none"))
    else:
        entries = lineup(wanted, before, gone)
        if entries == before:
            return None
    return render(entries, sequence + 1)


def update(path, key, index=INDEX, root=ROOT, keys=None, since=None):
    """Signs the next list if there is one. Returns the files it wrote."""
    data = planned(Path(path), index, root, keys, since)
    return [] if data is None else write(path, data, key, keys)


def git(root, *args):
    run = subprocess.run(["git", "-C", str(root), *args], capture_output=True)
    if run.returncode:
        raise ValueError(f"git {args[0]}: {run.stderr.decode(errors='replace').strip()}")
    return run.stdout


def whole_history(root):
    if git(root, "rev-parse", "--is-shallow-repository").strip() != b"false":
        raise ValueError("this needs the whole history: git fetch --unshallow --tags")


def committed(root, name=PUBLISHED):
    """Every content that `name` had in the history of HEAD, merged branches included."""
    found = set()
    for commit in git(root, "rev-list", "--full-history", "HEAD", "--", name).decode().split():
        if git(root, "ls-tree", commit, "--", name):  # Nothing where the commit removed it.
            found.add(git(root, "cat-file", "blob", f"{commit}:{name}"))
    return found


def numbers(root, name=PUBLISHED):
    """Problems of the number of the list in the repository at `root` against those before it."""
    path = root / name
    earlier = committed(root, name)
    if not path.exists():
        return [f"{name} was removed, so the next list would start at 1 again"] if earlier else []
    data = path.read_bytes()
    sequence, _ = parse(data)
    problems = []
    for old in earlier - {data}:
        try:
            before, _ = parse(old)
        except ValueError:
            continue  # No device took it.
        if before > sequence:
            problems.append(f"the number is {sequence}, but there was a list {before} before")
        elif before == sequence:
            problems.append(f"another list had the number {sequence} before")
    return sorted(problems)


def published(root=ROOT, keys=None):
    """Checks the list in the repository at `root`. Returns its number, 0 without a list."""
    if keys is None:
        keys = source_keys()
    sequence, _ = current(root / PUBLISHED, keys)
    previous, _ = current(root / PREVIOUS, keys)
    whole_history(root)
    if previous and (previous > sequence or (root / PREVIOUS).read_bytes() not in committed(root)):
        raise ValueError(f"{PREVIOUS} must be a previously published public list")
    problems = numbers(root)
    if problems:
        raise ValueError("; ".join(problems))
    withdrawn(root / INDEX.name, root)
    return sequence


def check(path, index=INDEX, root=ROOT):
    """Problems of the list at `path` against sumios.json, none when it matches. Superseded
    versions are right as long as there are not too many and none is withdrawn."""
    wanted = from_index(index, root)
    try:
        _, entries = parse(Path(path).read_bytes())
        gone = withdrawals(index, root)
    except (OSError, ValueError) as error:
        return [str(error)]
    missing = [e for e in wanted if e not in entries]
    names, versions = by_version(wanted), {}
    problems = [f"missing: {' '.join(map(str, e))}" for e in missing]
    for name, lines in by_version(entries).items():
        if name in names or lines[0][0] != "app":
            problems += [f"not in sumios.json: {' '.join(map(str, e))}" for e in lines
                         if e not in wanted]
        elif name in gone:
            problems.append(f"withdrawn: {' '.join(name)}")
        else:
            versions.setdefault(name[0], []).append(name[1])
    return problems + [f"more than {SUPERSEDED} superseded: {ident} {' '.join(found)}"
                       for ident, found in versions.items() if len(found) > SUPERSEDED]


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--index", type=Path, default=INDEX, help="the store index")
    parser.add_argument("--sequence", type=int, help="the number of the new list")
    parser.add_argument("--out", type=Path, default=OUT, help="where the list goes")
    parser.add_argument("--key", type=Path, help="the private key, from keys.py")
    parser.add_argument("--check", type=Path, metavar="LIST", help="compare a list with the index")
    parser.add_argument("--update", type=Path, metavar="LIST",
                        help="sign LIST again with the next number if its lines change")
    parser.add_argument("--since", metavar="TAG",
                        help="the release whose versions the first list keeps, for --update")
    parser.add_argument("--published", action="store_true",
                        help=f"check {PUBLISHED} and its number against the git history")
    args = parser.parse_args(argv)
    root = args.index.resolve().parent
    try:
        if args.check:
            problems = check(args.check, args.index, root)
            for problem in problems:
                print(f"{args.check}: {problem}", file=sys.stderr)
            if problems:
                return 1
            count = len(from_index(args.index, root))
            more = len(parse(args.check.read_bytes())[1]) - count
            print(f"{args.check} names the {count} packages of {args.index.name}" +
                  (f" and {more} superseded." if more else "."))
            return 0
        if args.published:
            sequence = published(root)
            print(f"{PUBLISHED} is list {sequence}." if sequence else "No list is published yet.")
            return 0
        if args.update:
            if args.sequence is not None:
                parser.error("--update finds the number itself")
            if args.key is None:
                data = planned(args.update, args.index, root, since=args.since)
                print(f"{args.update} needs " + ("no new list." if data is None else
                                                 f"list {parse(data)[0]}."))
                return 0 if data is None else SIGN
            paths = update(args.update, args.key, args.index, root, since=args.since)
            for path in paths:
                print(path)
            if not paths:
                print(f"{args.update} is right already.")
            return 0
        if args.sequence is None:
            parser.error("give --sequence, --update, --check or --published")
        if args.key and args.out.resolve() == root / PUBLISHED:
            raise ValueError("--sequence forgets superseded versions, use --update")
        data = render(from_index(args.index, root, whole=args.key is not None), args.sequence)
        for path in write(args.out, data, args.key):
            print(path)
    except ValueError as error:
        print(f"apps_list.py: {error}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
