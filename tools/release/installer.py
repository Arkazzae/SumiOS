"""Package the verified board image and the ROM installer into one Python zipapp."""
import argparse
from pathlib import Path
import sys
import tempfile

TOOLS = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(TOOLS))
import s3_factory
import bundle
from flash_layout import CATALOG

OUTPUT = bundle.FACTORY.with_name("sumios-s3-install.pyz")
MODULES = ("s3_install", "s3_serial", "s3_tty", "s3_flash", "s3_settings", "flash_layout")


def package():
    # Build inputs come exclusively from the verified native board build.
    # Do not embed build directories, host binaries, keys or user backups.
    files = bundle.entries(factory=True)
    checksum = bundle.digest(bundle.archive(files))
    payload = s3_factory.read(bundle.FACTORY, checksum)
    files.pop("SHA256SUMS")
    for module in MODULES:
        files[module + ".py"] = (TOOLS / f"{module}.py").read_bytes()
    for path in ("partitions.csv", CATALOG):
        files[path] = (TOOLS.parent / path).read_bytes()
    files["__main__.py"] = (
        "from s3_install import main\n"
        f"main(embedded={bundle.digest(payload)!r})\n"
    ).encode()
    files["SHA256SUMS"] = "".join(f"{bundle.digest(blob)}  {name}\n" for name, blob in files.items()).encode()
    return bundle.archive(files)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--check", action="store_true", help="compare the installer with the verified build")
    args = parser.parse_args()
    expected = package()
    if not args.check:
        with tempfile.TemporaryDirectory(dir=OUTPUT.parent) as tmp:
            path = Path(tmp) / OUTPUT.name
            path.write_bytes(expected)
            path.replace(OUTPUT)
    if OUTPUT.read_bytes() != expected:
        raise ValueError("Installer differs from the native build")
    print(f"{bundle.digest(expected)}  {OUTPUT.name}")


if __name__ == "__main__":
    main()
