"""Select the strings used by the USB desktop."""
import sys
from pathlib import Path

root = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(root / "tools/text"))
import make

def select(folder, out, include):
    order, texts, _ = make.load(root / folder)
    chosen = {key: t for key, t in texts.items() if include(key)}
    if not chosen or any(t.args for t in chosen.values()):
        raise ValueError(f"Missing or invalid labels in {folder}")
    make.write(out / "text.h", make.header(folder, order, chosen))
    make.write(out / "text.c", make.source(folder, order, chosen))


if __name__ == "__main__":
    out = Path(sys.argv[1])
    # These labels are reachable only in the mapped package desktop.
    source = root / "targets/s3/boot/catalog/apps.inc"
    packages = {line.split("(")[1].split(",")[0] for line in source.read_text().splitlines()}
    select("targets/s3/text", out, lambda key: key not in packages and not key.startswith("card_"))
