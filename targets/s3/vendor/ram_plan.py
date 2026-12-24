"""The RAM plan of an image with the closed driver: tools/ram with the changes
of ram_plan.json. With Bluetooth those of ram_plan_ble.json come on top, and both
switches may be on together.

    python3 targets/s3/vendor/ram_plan.py OUT 0|1    the three files for plan.py --data, 1 with Bluetooth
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


def merged(bluetooth=False):
    """modes.json and buffers.json as this image has them."""
    modes, buffers = (json.loads((RAM / f"{n}.json").read_text()) for n in ("modes", "buffers"))
    for file in ("ram_plan.json", "ram_plan_ble.json")[:1 + bluetooth]:
        ours = json.loads((HERE / file).read_text())
        named = {b["name"]: b for b in buffers["buffers"]}
        for name, change in ours["change"].items():
            if name not in named or not change.keys() <= named[name].keys():
                raise ValueError(f"{file}: {name} is not in the plan below it, or has no such field")
            named[name].update(change)
        buffers["buffers"] += ours["add"]
    if not bluetooth:
        modes["never"].append(["ble", "wifi"])      # nothing in it sets the flag
    return {"modes.json": modes, "buffers.json": buffers}


def write(out, bluetooth=False):
    out.mkdir(parents=True, exist_ok=True)
    shutil.copyfile(RAM / "chip.json", out / "chip.json")
    for name, body in merged(bluetooth).items():
        (out / name).write_text(json.dumps(body, indent=1) + "\n")


def load(bluetooth=False):
    with tempfile.TemporaryDirectory() as folder:
        write(Path(folder), bluetooth)
        return plan.load(Path(folder))


if __name__ == "__main__":
    if len(sys.argv) != 3 or sys.argv[2] not in ("0", "1"):
        sys.exit(__doc__)
    write(Path(sys.argv[1]), sys.argv[2] == "1")
