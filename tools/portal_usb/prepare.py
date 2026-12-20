"""Fetch the two USB experiment archives, or check an offline installation."""
import argparse
import hashlib
import io
from pathlib import Path
import stat
import tempfile
from typing import NamedTuple
from urllib.request import urlopen
import zipfile


ROOT = Path(__file__).resolve().parents[2]
DEST = ROOT / "build/usb-deps/managed_components"
REGISTRY = "https://components-file.espressif.com/components/espressif"
MAX_ZIP = 8 * 1024 * 1024
MAX_TREE = 32 * 1024 * 1024
MARKER = ".component_hash"


class Package(NamedTuple):
    name: str
    version: str
    archive: str
    tree: str

    @property
    def directory(self):
        return f"espressif__{self.name}"

    @property
    def filename(self):
        return f"{self.directory}-v{self.version.replace('~', '_')}.zip"


PACKAGES = (
    Package("esp_tinyusb", "2.4.0",
            "db34584e55305f2248ec3a07b3f15bcc02c63cd1035338de340a635ff31e069e",
            "cfb066b239957ebfba5f7a7764e534b3000d3b400fd42d11bedb6ee5e6eaf3c9"),
    Package("tinyusb", "0.21.0~6",
            "9a7ab03518fb4ef389e4ad9715242a8ec063a201020624ea488015e27e63c51b",
            "95e10bf67a64897daadb95681c032cfbbdc77240931fc23f47709a254a3db290"),
)


def tree_hash(root):
    """Registry component hash over each sorted path and its SHA-256 in hex."""
    digest = hashlib.sha256()
    size = 0
    if root.is_symlink() or not root.is_dir():
        raise ValueError(f"Expected a component directory at {root}")
    for path in sorted(root.rglob("*"), key=lambda p: p.relative_to(root).as_posix()):
        if path.is_symlink() or not (path.is_dir() or path.is_file()):
            raise ValueError(f"Unsupported entry {path}")
        name = path.relative_to(root).as_posix()
        if path.is_dir() or name in (MARKER, "CHECKSUMS.json"):
            continue
        size += path.stat().st_size
        if size > MAX_TREE:
            raise ValueError(f"Oversized component at {root}")
        digest.update(name.encode())
        digest.update(hashlib.sha256(path.read_bytes()).hexdigest().encode())
    return digest.hexdigest()


def unpack(data, root):
    size = 0
    with zipfile.ZipFile(io.BytesIO(data)) as archive:
        for item in archive.infolist():
            name = item.filename
            size += item.file_size
            if (size > MAX_TREE or name != item.orig_filename or ":" in name or "\\" in name
                    or any(p in ("", ".", "..") for p in name.split("/"))
                    or name in (MARKER, "CHECKSUMS.json")
                    or stat.S_IFMT(item.external_attr >> 16) not in (0, stat.S_IFREG)):
                raise ValueError(f"Unsupported archive entry {name!r}")
            target = root / name
            target.parent.mkdir(parents=True, exist_ok=True)
            with target.open("xb") as out:
                out.write(archive.read(item))


def prepare(package, dest, archives=None, check=False):
    target = dest / package.directory
    if target.exists() or target.is_symlink() or check:
        if (tree_hash(target) != package.tree or
                (target / MARKER).read_bytes() != package.tree.encode()):
            raise ValueError(f"Unexpected content at {target}. Existing files left in place.")
        return
    if archives is not None:
        source = (archives / package.filename).open("rb")
    else:
        source = urlopen(f"{REGISTRY}/{package.name}/{package.version}/{package.filename}",
                         timeout=45)
    with source:
        data = source.read(MAX_ZIP + 1)
    if len(data) > MAX_ZIP or hashlib.sha256(data).hexdigest() != package.archive:
        raise ValueError(f"Invalid archive for {package.filename}")
    dest.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=dest) as stage:
        root = Path(stage) / package.directory
        root.mkdir()
        unpack(data, root)
        if tree_hash(root) != package.tree:
            raise ValueError(f"Unexpected contents of {package.filename}")
        (root / MARKER).write_bytes(package.tree.encode())
        root.rename(target)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--out", type=Path, default=DEST, help="directory for both components")
    mode = parser.add_mutually_exclusive_group()
    mode.add_argument("--archives", type=Path, help="use only the ZIP files in this directory")
    mode.add_argument("--check", action="store_true", help="verify the files in place, offline")
    args = parser.parse_args()
    for package in PACKAGES:
        try:
            prepare(package, args.out, args.archives, args.check)
        except (ValueError, OSError, zipfile.BadZipFile) as error:
            parser.error(str(error))
        print(f"Verified {package.directory} {package.version}")


if __name__ == "__main__":
    main()
