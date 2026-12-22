"""Boot disposable disks with an old settings volume and its native conversion."""
import os
from pathlib import Path
import shutil
import sys
import tempfile

from test_s3_settings import SAMPLE, settings

sys.path.insert(0, str(settings.ROOT / "targets/s3/boot"))
from disk import LAYOUT, OUT, compose, programs
from emulator.run import boot, catalog, first_picture, packages


def main():
    qemu = shutil.which(os.environ.get("QEMU_XTENSA", "qemu-system-xtensa"))
    if not qemu:
        sys.exit("Set QEMU_XTENSA to qemu-system-xtensa with the esp32s3 machine")
    folder = OUT.parent / "cardputer/with-apps"
    loader, images = programs(folder)
    images["apps"] = (folder / "apps.bin").read_bytes()
    with tempfile.TemporaryDirectory(prefix="sumi-migrate-") as work:
        root = Path(work)
        source, target = root / "legacy.bin", root / "native.bin"
        source.write_bytes(SAMPLE)
        settings.migrate(source, target, ["level"], Path(sys.argv[1]).resolve())
        if source.read_bytes() != SAMPLE:
            raise RuntimeError("Backup changed")
        # Neither has a home record, so both open the first setup. The first one
        # covers it with a warning, which no host picture has.
        for volume, status, picture in (
                (source, "@store-disabled", ["@first", "@display-cpu", "F"]),
                (target, "@store-ready", first_picture("start-apps-pl"))):
            images["settings"] = volume.read_bytes()
            raw = compose(LAYOUT, loader, images)
            disk = root / f"{volume.stem}.raw"
            disk.write_bytes(raw)
            boot(os.path.abspath(qemu), root, disk.name,
                 ["S3:primary", "@ready", status, *catalog(packages()),
                  *picture, "@interactive", "@timer-ok"],
                 persist=True)
            if disk.read_bytes() != raw:
                raise RuntimeError("Startup changed the settings or another flash region")


if __name__ == "__main__":
    main()
