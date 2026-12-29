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
    # The rest is reachable only in the packaged desktop.
    select("targets/s3/text", out, lambda key: not key.startswith(("card_", "boot_", "lock_", "says_")))
