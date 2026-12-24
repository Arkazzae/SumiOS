"""Brings Espressif's closed radio libraries and wpa_supplicant for the vendor build.

    python3 targets/s3/vendor/fetch.py OUT [--open] [--from ESP_IDF_FOLDER]
    python3 targets/s3/vendor/fetch.py --pin ESP_IDF_FOLDER

They are not in this repository. libs.json names each file, the public repository
and commit it comes from and its SHA-256. A file with another hash is never
written. --open leaves out the libraries themselves: the sources are all that the
host tests need. --from copies from an ESP-IDF checkout instead of the network and
checks the same hashes. --pin writes the hashes of a checkout into libs.json.

What came from the network is kept in .cache/vendor by its hash, which `make
clean` leaves alone. Once it is there, nothing here needs the network."""
import argparse
import hashlib
import http.client
import json
from pathlib import Path
import time
import urllib.error
import urllib.request

HERE = Path(__file__).resolve().parent
LIST = HERE / "libs.json"
CACHE = HERE.parents[2] / ".cache/vendor"


def digest(data):
    return hashlib.sha256(data).hexdigest()


def read(source, name, folder):
    if folder:
        return (folder / source["folder"] / name).read_bytes()
    url = f"https://raw.githubusercontent.com/{source['repository']}/{source['commit']}/{name}"
    for pause in (2, 8, None):
        try:
            with urllib.request.urlopen(url, timeout=60) as answer:
                return answer.read()
        except (OSError, http.client.HTTPException) as error:
            # A missing file stays missing. A busy server may answer later.
            lasting = isinstance(error, urllib.error.HTTPError) and error.code < 500 and error.code not in (408, 429)
            if lasting or not pause:
                raise SystemExit(f"Could not fetch a file of Espressif's Wi-Fi driver, which the system is built with.\n"
                                 f"{url}: {error or type(error).__name__}\nOnce the files are in {CACHE}, "
                                 "a build needs no network.")
            time.sleep(pause)


def put(path, data):
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_bytes(data)


def fetch(out, folder=None, sources=None, cache=CACHE, closed=True):
    """The number of files that were not there yet."""
    new = 0
    for source in sources or json.loads(LIST.read_text())["sources"]:
        for name, (where, want) in source["files"].items():
            if where.startswith("lib/") and not closed:
                continue
            path = out / where
            if path.is_file() and digest(path.read_bytes()) == want:
                continue
            kept = cache / want
            known = kept.is_file() and digest(kept.read_bytes()) == want
            data = kept.read_bytes() if known else read(source, name, folder)
            if digest(data) != want:
                raise SystemExit(f"{name}: SHA-256 {digest(data)}, pinned is {want}")
            if not known and not folder:
                put(kept, data)
            put(path, data)
            new += 1
    return new


def pin(folder):
    text = json.loads(LIST.read_text())
    for source in text["sources"]:
        for name, entry in source["files"].items():
            entry[1] = digest((folder / source["folder"] / name).read_bytes())
    LIST.write_text(json.dumps(text, indent=2) + "\n")


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("out", type=Path, nargs="?")
    parser.add_argument("--open", action="store_true")
    parser.add_argument("--from", dest="folder", type=Path)
    parser.add_argument("--pin", type=Path)
    args = parser.parse_args()
    if bool(args.pin) == bool(args.out):
        parser.error("either OUT or --pin")
    if args.pin:
        pin(args.pin)
    else:
        new = fetch(args.out, args.folder, closed=not args.open)
        print(f"Espressif's files: {new} new, all hashes right")


if __name__ == "__main__":
    main()
