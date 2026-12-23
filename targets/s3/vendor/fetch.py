"""Brings Espressif's closed radio libraries for the vendor build.

    python3 targets/s3/vendor/fetch.py OUT [--from ESP_IDF_FOLDER]
    python3 targets/s3/vendor/fetch.py --pin ESP_IDF_FOLDER

They are not in this repository. libs.json names each file, the public repository
and commit it comes from and its SHA-256. A file with another hash is never
written. --from copies from an ESP-IDF checkout instead of the network and checks
the same hashes. --pin writes the hashes of a checkout into libs.json."""
import hashlib
import json
from pathlib import Path
import sys
import urllib.request

HERE = Path(__file__).resolve().parent
LIST = HERE / "libs.json"


def digest(data):
    return hashlib.sha256(data).hexdigest()


def read(source, name, folder):
    if folder:
        return (folder / source["folder"] / name).read_bytes()
    url = f"https://raw.githubusercontent.com/{source['repository']}/{source['commit']}/{name}"
    with urllib.request.urlopen(url, timeout=60) as answer:
        return answer.read()


def fetch(out, folder=None, sources=None):
    """The number of files that were not there yet."""
    new = 0
    for source in sources or json.loads(LIST.read_text())["sources"]:
        for name, (where, want) in source["files"].items():
            path = out / where
            if path.is_file() and digest(path.read_bytes()) == want:
                continue
            data = read(source, name, folder)
            if digest(data) != want:
                raise SystemExit(f"{name}: SHA-256 {digest(data)}, pinned is {want}")
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_bytes(data)
            new += 1
    return new


def pin(folder):
    text = json.loads(LIST.read_text())
    for source in text["sources"]:
        for name, entry in source["files"].items():
            entry[1] = digest((folder / source["folder"] / name).read_bytes())
    LIST.write_text(json.dumps(text, indent=2) + "\n")


def main():
    args = sys.argv[1:]
    if len(args) == 2 and args[0] == "--pin":
        pin(Path(args[1]))
    elif len(args) in (1, 3) and args[1:2] in ([], ["--from"]):
        new = fetch(Path(args[0]), Path(args[2]) if len(args) == 3 else None)
        print(f"Espressif's libraries: {new} new files, all hashes right")
    else:
        sys.exit(__doc__)


if __name__ == "__main__":
    main()
