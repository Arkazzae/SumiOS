"""The RAM plan of an image with the closed driver: tools/ram with the changes
of ram_plan.json.

    python3 targets/s3/vendor/ram_plan.py OUT    the three files for plan.py --data
"""
import json
from pathlib import Path
import shutil
import sys
import tempfile

HERE = Path(__file__).resolve().parent
RAM = HERE.parents[2] / "tools/ram"
sys.path.insert(0, str(RAM))
import plan


def merged():
    """modes.json and buffers.json as this image has them."""
    ours = json.loads((HERE / "ram_plan.json").read_text())
    modes, buffers = (json.loads((RAM / f"{n}.json").read_text()) for n in ("modes", "buffers"))
    modes["never"] += ours["never"]
    named = {b["name"]: b for b in buffers["buffers"]}
    for name, change in ours["change"].items():
        if not named.keys() & {name} or not change.keys() <= named[name].keys():
            raise ValueError(f"ram_plan.json: {name} is not in tools/ram/buffers.json, or has no such field")
        named[name].update(change)
    buffers["buffers"] += ours["add"]
    return {"modes.json": modes, "buffers.json": buffers}


def write(out):
    out.mkdir(parents=True, exist_ok=True)
    shutil.copyfile(RAM / "chip.json", out / "chip.json")
    for name, body in merged().items():
        (out / name).write_text(json.dumps(body, indent=1) + "\n")


def load():
    with tempfile.TemporaryDirectory() as folder:
        write(Path(folder))
        return plan.load(Path(folder))


if __name__ == "__main__":
    if len(sys.argv) != 2:
        sys.exit(__doc__)
    write(Path(sys.argv[1]))
