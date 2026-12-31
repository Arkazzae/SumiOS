"""The launcher's tiles without most of their pictures, for the image that installs an update in QEMU.

    python3 boot/few_tiles.py <folder>    writes launcher.c and sprites.h there

That image holds a whole system beside itself, in the room of one. It has the apps that come with the
system and the launcher's own tiles, so it goes without the pictures of all the others, 100 KB.
"""
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[3]
UI = ROOT / "components/ui/src"


def few(text, wanted):
    """sprites.h with the pictures of the wanted apps and of the system's tiles, in the same order."""
    names, pictures = text.split("static const gfx_sprite_image_t sprites[] = {\n")
    ids = re.findall(r'^    "(\S+)",$', names, re.M)
    entries = re.findall(r"^    \{\n.*?^    \},\n", pictures, re.M | re.S)
    if len(ids) != len(entries) or "".join(entries) + "};\n" != pictures or not wanted <= set(ids):
        raise ValueError("Unexpected form of sprites.h")
    kept = [(i, e) for i, e in zip(ids, entries) if i in wanted or i.startswith("@")]
    return ("static const char *const sprite_ids[] = {\n" + "".join(f'    "{i}",\n' for i, _ in kept) +
            "};\nstatic const gfx_sprite_image_t sprites[] = {\n" + "".join(e for _, e in kept) + "};\n")


if __name__ == "__main__":
    folder = Path(sys.argv[1])
    folder.mkdir(parents=True, exist_ok=True)
    wanted = set((ROOT / "apps/preinstalled.txt").read_text().split())
    (folder / "sprites.h").write_text(few((UI / "sprites.h").read_text(), wanted))
    # A quoted include looks beside its own file first, so the copy takes the sprites.h from there.
    (folder / "launcher.c").write_bytes((UI / "launcher.c").read_bytes())
